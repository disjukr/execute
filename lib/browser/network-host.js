// The address record is a Windows sockaddr_in or sockaddr_in6 padded to 28
// bytes. Keep it independent of guest pointer width, and never pass guest
// memory or a user-supplied host name to a numeric dial operation.
const ADDRESS = 28, CHUNK = 65536, HIGH_WATER = 1024 * 1024, MAX_PACKETS = 1024;
const CONNECTING = 1, WRITABLE = 2, READABLE = 4, EOF = 8;
const DOWN = 10050, WOULD_BLOCK = 10035, RESET = 10054, NOT_SOCKET = 10038;
const MESSAGE_SIZE = 10040, NOT_FOUND = 11001, TRY_AGAIN = 11002;

function encodeAddress({ip, port = 0}) {
  if (!Number.isInteger(port) || port < 0 || port > 65535 || typeof ip !== 'string') return;
  const bytes = new Uint8Array(ADDRESS);
  const view = new DataView(bytes.buffer);
  view.setUint16(2, port);
  if (ip.includes(':')) {
    const match = /^([\da-f:.]+)(?:%([0-9]+))?$/i.exec(ip);
    if (!match || Number(match[2]) > 0xffffffff) return;
    // Let the platform parser validate IPv6, including embedded IPv4.
    let literal;
    try { literal = new URL('http://[' + match[1] + ']/').hostname.slice(1, -1); }
    catch { return; }
    const [left, right] = literal.split('::');
    const first = left ? left.split(':') : [];
    const last = right ? right.split(':') : [];
    bytes[0] = 23;
    first.forEach((part, i) => view.setUint16(8 + i * 2, parseInt(part, 16)));
    last.forEach((part, i) => view.setUint16(24 + (i - last.length) * 2, parseInt(part, 16)));
    view.setUint32(24, Number(match[2] ?? 0), true);
  } else {
    const parts = ip.split('.');
    if (parts.length !== 4 || parts.some(s => !/^\d{1,3}$/.test(s) || Number(s) > 255)) return;
    bytes[0] = 2;
    bytes.set(parts.map(Number), 4);
  }
  return bytes;
}

function decodeAddress(bytes, family) {
  if (bytes?.length !== ADDRESS || bytes[1] || bytes[0] !== family) return;
  const view = new DataView(bytes.buffer, bytes.byteOffset, ADDRESS);
  const port = view.getUint16(2);
  if (!port) return;
  if (family === 2) return {ip: bytes.subarray(4, 8).join('.'), port};
  if (family !== 23) return;
  const parts = Array.from({length: 8}, (_, i) => view.getUint16(8 + 2 * i).toString(16));
  const scope = view.getUint32(24, true);
  return {ip: parts.join(':') + (scope ? '%' + scope : ''), port};
}

function networkError(error, fallback) {
  switch (error?.code) {
    case 'ENETDOWN': case 'unsupported': case 'unavailable': return DOWN;
    case 'EACCES': case 'unauthorized': return 10013;
    case 'ECONNREFUSED': return 10061;
    case 'ETIMEDOUT': case 'timeout': case 'timedOut': return 10060;
    case 'ENETUNREACH': return 10051;
    case 'EHOSTUNREACH': return 10065;
    case 'EMSGSIZE': return MESSAGE_SIZE;
    case 'busy': case 'EAI_AGAIN': return fallback === NOT_FOUND ? TRY_AGAIN : 10055;
    default: return fallback;
  }
}

// One producer (the desktop) publishes readiness, byte count and error for
// each socket. All guest threads can wait on the same generation word. A
// second sequence counter prevents mixing fields from different updates.
function publish(s) {
  if (s.detached) return;
  const {state, slot, serial} = s;
  const offset = 1 + 5 * slot;
  let flags = s.connecting ? CONNECTING : 0;
  if (s.queue.length) flags |= READABLE;
  if (s.eof) flags |= EOF;
  if (!s.connecting && !s.error && !s.sendClosed && s.pending < HIGH_WATER && s.writes < MAX_PACKETS)
    flags |= WRITABLE;
  Atomics.add(state, offset, 1);
  Atomics.store(state, offset + 1, serial);
  Atomics.store(state, offset + 2, flags);
  Atomics.store(state, offset + 3, s.buffered);
  Atomics.store(state, offset + 4, s.error);
  Atomics.add(state, offset, 1);
  Atomics.add(state, 0, 1);
  Atomics.notify(state, 0);
}

function close(s) {
  if (s.closed) return;
  s.closed = true;
  s.resume?.();
  s.controller.abort();
  s.socket?.close();
}

// A normal closesocket can run immediately after send. Let accepted writes
// finish before closing, but do not let the old stream update a reused slot.
// Process teardown always cancels outstanding work, including draining sockets.
function retire(p, s, reset) {
  if (reset || s.closed || s.connecting || (s.udp && !s.writes)) return close(s);
  s.detached = true;
  p.draining.add(s);
  const finish = () => {
    clearTimeout(timer);
    p.draining.delete(s);
    close(s);
  };
  const timer = setTimeout(finish, 10000);
  s.tail.then(() => !s.closed && !s.udp && !s.sendClosed && s.writer.close()).then(finish, finish);
}

function fail(s, error) {
  if (s.closed) return;
  s.error = networkError(error, s.connecting ? 10061 : RESET);
  s.connecting = false;
  publish(s);
  close(s);
}

async function open(network, s, peer) {
  const signal = s.controller.signal;
  const socket = s.udp ? await network.openUdp(s.family === 2 ? 4 : 6, signal)
                       : await network.connectTcp(peer, signal);
  if (s.closed) return socket.close();
  s.socket = socket;
  s.connecting = false;
  if (!s.udp) {
    s.writer = socket.writable.getWriter();
    s.writer.closed.catch(error => fail(s, error));
  }
  const reader = socket.readable.getReader();
  publish(s);
  try {
    while (!s.closed && !s.detached) {
      if (s.buffered >= HIGH_WATER || s.queue.length >= MAX_PACKETS) {
        await new Promise(resolve => { s.resume = resolve; });
        s.resume = undefined;
        if (s.closed) return;
      }
      const {value, done} = await reader.read();
      if (s.closed || s.detached) return;
      if (done) {
        if (s.udp) throw Error('UDP socket closed');
        s.eof = true;
        publish(s);
        return;
      }
      const bytes = s.udp ? value.bytes : value;
      const address = s.udp ? encodeAddress(value.from) : s.address;
      if (!address || address[0] !== s.family || !(bytes instanceof Uint8Array)) continue;
      if (s.udp && s.peer && !s.peer.every((b, i) => b === address[i])) continue;
      if ((!s.udp && !bytes.length) || (s.udp && bytes.length > 65535)) continue;
      s.queue.push({bytes, address, offset: 0});
      s.buffered += bytes.length;
      publish(s);
    }
  } finally {
    reader.releaseLock();
  }
}

function receive(s, {buffer, length, peek}) {
  if (!s.queue.length) return {status: s.error || (s.eof ? 0 : WOULD_BLOCK)};
  const out = new Uint8Array(buffer);
  out.set(s.queue[0].address);
  let copied = 0, consumed = 0, status = 0;
  for (const item of s.queue) {
    const n = Math.min(length - copied, item.bytes.length - item.offset);
    out.set(item.bytes.subarray(item.offset, item.offset + n), ADDRESS + copied);
    copied += n;
    if (s.udp && n < item.bytes.length) status = MESSAGE_SIZE;
    if (!peek) {
      s.buffered -= s.udp ? item.bytes.length : n;
      item.offset += n;
      if (s.udp || item.offset === item.bytes.length) consumed++;
    }
    if (s.udp || copied === length) break;
  }
  if (!peek) {
    s.queue.splice(0, consumed);
    s.resume?.();
    publish(s);
  }
  return {status, values: [copied]};
}

function send(s, {bytes, address}) {
  if (s.error) return {status: s.error};
  if (s.sendClosed) return {status: 10058};
  if (s.connecting || s.writes >= MAX_PACKETS || s.pending >= HIGH_WATER) return {status: WOULD_BLOCK};
  const peer = s.udp && decodeAddress(address, s.family);
  if (s.udp && !peer) return {status: 10039};
  if (s.udp && bytes.length > (s.socket.maxPayload ?? 65535)) return {status: MESSAGE_SIZE};
  if (s.udp && bytes.length > HIGH_WATER - s.pending) return {status: WOULD_BLOCK};
  if (!s.udp) bytes = bytes.subarray(0, HIGH_WATER - s.pending);
  s.pending += bytes.length;
  s.writes++;
  publish(s);
  // Queue before replying so that a subsequent SD_SEND is ordered behind all
  // accepted writes. A nonblocking guest never waits for the network roundtrip.
  s.tail = s.tail.then(async () => {
    if (s.closed) return;
    if (s.udp) await s.socket.send(peer, bytes);
    else await s.writer.write(bytes);
    if (s.closed) return;
    s.pending -= bytes.length;
    s.writes--;
    publish(s);
  }).catch(error => fail(s, error));
  return {status: 0, values: [bytes.length]};
}

async function resolve(network, signal, {host, family, buffer}) {
  if (!host || host.length > 255 || ![0, 2, 23].includes(family)) return {status: NOT_FOUND};
  const out = new Uint8Array(buffer);
  let count = 0;
  try {
    const addresses = await network.resolve(host, {family: family === 2 ? 4 : family === 23 ? 6 : undefined, signal});
    if (signal.aborted) return {status: DOWN};
    for (const ip of addresses) {
      const bytes = encodeAddress({ip});
      if (!bytes || (family && bytes[0] !== family)) continue;
      out.set(bytes, count * ADDRESS);
      if (++count === 64) break;
    }
  } catch (error) {
    const code = networkError(error, NOT_FOUND);
    return {status: code === 10060 ? TRY_AGAIN : code};
  }
  return {status: count ? 0 : NOT_FOUND, values: [count]};
}

export function createGuestNetwork(network, signal) {
  const processes = new Map();
  let stopped = false;
  function release(pid) {
    if (pid === undefined) {
      stopped = true;
      for (const id of processes.keys()) release(id);
      signal?.removeEventListener('abort', abort);
      return;
    }
    const p = processes.get(pid);
    if (!p) return;
    processes.delete(pid);
    p.controller.abort();
    for (const s of p.sockets.values()) close(s);
    for (const s of p.draining) close(s);
  }
  const abort = () => release();
  signal?.addEventListener('abort', abort, {once: true});
  async function request(pid, state, q) {
    if (stopped || signal?.aborted) return {status: DOWN};
    let p = processes.get(pid);
    if (!p) {
      p = {sockets: new Map(), draining: new Set(), controller: new AbortController()};
      processes.set(pid, p);
    }
    const {action, slot, serial, family} = q;
    if (action === 'resolve') return resolve(network, p.controller.signal, q);
    if (action === 'adapters') return readAdapters(network, p.controller.signal, q.buffer, q.includeLoopback);
    if (!Number.isInteger(slot) || slot < 0 || slot >= 256 || !serial) return {status: NOT_SOCKET};
    const s = p.sockets.get(slot);
    if (action === 'connect' || action === 'udp') {
      const udp = action === 'udp';
      const peer = !udp && decodeAddress(q.address, family);
      if (![2, 23].includes(family) || (!udp && !peer)) return {status: 10022};
      if (s) return {status: 10037};
      if (p.draining.size >= 256) return {status: 10055};
      const socket = {state, slot, serial, family, udp, address: q.address, controller: new AbortController(),
        queue: [], buffered: 0, writes: 0, pending: 0, tail: Promise.resolve(), error: 0, connecting: true};
      p.sockets.set(slot, socket);
      publish(socket);
      open(network, socket, peer).catch(error => fail(socket, error));
      return {status: 0};
    }
    if (!s || s.serial !== serial) return {status: NOT_SOCKET};
    switch (action) {
      case 'close':
        p.sockets.delete(slot);
        retire(p, s, q.reset);
        return {status: 0};
      case 'shutdown':
        if (s.error) return {status: s.error};
        if (s.connecting) return {status: 10057};
        if (!s.sendClosed && !s.udp) {
          s.sendClosed = true;
          s.tail = s.tail.then(() => !s.closed && s.writer.close()).catch(error => fail(s, error));
          publish(s);
        }
        return {status: 0};
      case 'peer':
        if (!s.udp || !decodeAddress(q.address, s.family)) return {status: 10022};
        s.peer = q.address;
        return {status: 0};
      case 'send':
        if (!(q.bytes instanceof Uint8Array) || q.bytes.length > CHUNK) return {status: MESSAGE_SIZE};
        return send(s, q);
      case 'receive':
        if (q.length > CHUNK || q.length < 0) return {status: MESSAGE_SIZE};
        return receive(s, q);
      default:
        return {status: 10022};
    }
  }
  return {request, release};
}

// Pointer-free records for iphlpapi.c. Keep addresses in network display
// form, and leave all linked-list pointers and ANSI conversion to the PE.
async function readAdapters(network, signal, buffer, includeLoopback) {
  if (!network.getAdaptersInfo) return {status:232}; // ERROR_NO_DATA
  if (!(buffer instanceof SharedArrayBuffer) || buffer.byteLength!==256*1024) return {status:87};
  let adapters;
  try {
    adapters=await network.getAdaptersInfo(signal);
  } catch {
    return {status:signal.aborted ? 995 : 31};
  }
  if (signal.aborted) return {status:995};
  const invalid={status:13};
  if (!Array.isArray(adapters) || adapters.length>256) return invalid;
  new Uint8Array(buffer).fill(0);
  const view=new DataView(buffer);
  const uint=n=>Number.isInteger(n) && n>=0 && n<=0xffffffff;
  function text(offset,value,capacity) {
    if (typeof value!=="string" || value.length>=capacity || value.includes("\0")) return false;
    for (let i=0;i<value.length;i++) view.setUint16(offset+2*i,value.charCodeAt(i),true);
    return true;
  }
  function ip(offset,value) {
    if (typeof value!=="string" || value.length>15 || encodeAddress({ip:value})?.[0]!==2) return false;
    for (let i=0;i<value.length;i++) view.setUint8(offset+i,value.charCodeAt(i));
    return true;
  }
  let count=0,offset=4;
  for (const item of adapters) {
    if (!uint(item?.index) || !uint(item.type)) return invalid;
    if (item.type===24 && !includeLoopback) continue; // GetAdaptersInfo excludes software loopback.
    const {addresses,physicalAddress,operStatus=4}=item;
    if (!uint(operStatus) || operStatus<1 || operStatus>7) return invalid;
    if (!Array.isArray(addresses) || !(physicalAddress instanceof Uint8Array) ||
        physicalAddress.length>8 || offset+848+32*addresses.length>buffer.byteLength) return invalid;
    view.setUint32(offset,item.index,true);
    view.setUint32(offset+4,item.type,true);
    view.setUint32(offset+8,physicalAddress.length,true);
    view.setUint32(offset+12,item.dhcpEnabled ? 1 : 0,true);
    view.setUint32(offset+16,addresses.length,true);
    new Uint8Array(buffer,offset+20,8).set(physicalAddress);
    if (!text(offset+28,item.name,260) || !text(offset+548,item.description,132) ||
        !ip(offset+812,item.gateway ?? "0.0.0.0") ||
        (item.dhcpServer!==undefined && !ip(offset+828,item.dhcpServer))) return invalid;
    view.setUint32(offset+844,operStatus,true);
    offset+=848;
    for (const pair of addresses) {
      if (!ip(offset,pair?.ip) || !ip(offset+16,pair.mask)) return invalid;
      offset+=32;
    }
    count++;
  }
  if (!count) return {status:232};
  view.setUint32(0,count,true);
  return {status:0,values:[offset]};
}
