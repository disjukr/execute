// SPDX-License-Identifier: GPL-2.0-or-later
// Optional TCP transport for web browsing and pinned HTTPS tests. Windows Chrome
// performs the TLS handshake, certificate verification and HTTP parsing.
import {randomUUID} from "node:crypto";
import {lookup} from "node:dns/promises";
import {BlockList, createConnection, isIP} from "node:net";

// Restrict the demo to public IPv4. Also exclude the IANA special-use
// assignments, including the documentation ranges used by the virtual LAN.
const excluded = new BlockList();
for (const subnet of [
  "0.0.0.0/8","10.0.0.0/8","100.64.0.0/10","127.0.0.0/8","169.254.0.0/16","172.16.0.0/12",
  "192.0.0.0/24","192.0.2.0/24","192.31.196.0/24","192.52.193.0/24","192.88.99.0/24",
  "192.168.0.0/16","192.175.48.0/24","198.18.0.0/15","198.51.100.0/24","203.0.113.0/24",
  "224.0.0.0/4","240.0.0.0/4",
]) {
  const [address, bits] = subnet.split("/");
  excluded.addSubnet(address, Number(bits));
}

export async function resolveSite(url, resolve = lookup) {
  const {protocol,hostname,port,username,password} = new URL(url);
  if (protocol !== "https:" || port || username || password || !hostname.includes(".") ||
      hostname.length > 253 || hostname.split(".").some(s => !/^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/.test(s)) ||
      isIP(hostname) ||
      /(?:^|\.)(?:localhost|local|internal|test|invalid)$/.test(hostname))
    throw Error("--site expects an HTTPS URL with a public hostname on port 443");
  const {address} = await resolve(hostname,{family:4});
  if (isIP(address)!==4 || excluded.check(address)) throw Error("Site resolved to a non-public address");
  return {hostname,address};
}

export async function resolveSites(url, extra=[], resolve=lookup) {
  if (extra.length && !url) throw Error("--allow-host requires --site");
  if (!url) return [];
  if (extra.length > 8 || extra.some(name => !/^[a-z0-9.-]+$/i.test(name)))
    throw Error("Specify at most eight additional DNS names with --allow-host");
  const urls = [url, ...extra.map(name => "https://" + name.toLowerCase())];
  const candidates = new Map();
  for (const candidate of urls) {
    const name = new URL(candidate).hostname;
    if (!candidates.has(name)) candidates.set(name,candidate);
  }
  // Resolve independent hosts together. Keep the index assigned to each
  // distinct destination stable even if DNS replies arrive out of order.
  return Promise.all([...candidates.values()].map(candidate=>resolveSite(candidate,resolve)));
}

// Some public video URLs are assigned a different edge server on every
// visit. Limit discovery to the media naming scheme, and pin each answer
// once using exactly the same address checks as a command-line host.
const videoEdge = /^r{1,2}[0-9]{1,2}---sn-[a-z0-9-]{3,40}[a-z0-9]\.(?:googlevideo\.com|c\.youtube\.com)$/;
const readBatchSize = 16;
const abandonedSocketMs = 60000;

// A long-lived HTTP response per socket exhausts the browser's HTTP/1.1
// pool before the guest can write to its peers. Select from just the TCP
// connections with waiting consumers and return one bounded chunk. The
// next pull goes to the tail of the queue, so a busy stream cannot starve
// other peers and a stopped reader naturally applies TCP backpressure.
function receive(res,sockets,header) {
  const ids = header?.split(",") ?? [];
  if (!ids.length || ids.length > readBatchSize || new Set(ids).size !== ids.length ||
      ids.some(id => !/^[0-9a-f-]{36}$/.test(id))) return res.writeHead(400).end();
  let timer;
  const waiting = [];
  function cleanup() {
    clearTimeout(timer);
    for (const [tcp,notify] of waiting) {
      tcp.off("readable",notify);
      tcp.off("end",notify);
      tcp.off("close",notify);
    }
    res.off("close",cleanup);
  }
  function send(id,code,chunk) {
    cleanup();
    if (res.destroyed || res.writableEnded) return;
    res.writeHead(code,{"X-Connection":id,"Content-Type":"application/octet-stream",
      "Cache-Control":"no-store","X-Content-Type-Options":"nosniff","Cross-Origin-Resource-Policy":"same-origin"}).end(chunk);
  }
  for (const id of ids) {
    const entry = sockets.get(id);
    if (!entry) return send(id,410);
    const {tcp,counts} = entry;
    // An outstanding pull still owns the connection. The remote peer may
    // have nothing to send for a long time while a video plays from cache.
    // Refresh the abandoned-tab timer even on a poll with no payload.
    tcp.setTimeout(abandonedSocketMs);
    function ready() {
      if (res.destroyed || res.writableEnded) return true;
      if (tcp.destroyed || tcp.readableEnded) {
        send(id,tcp.errored ? 502 : 410);
        return true;
      }
      // A final read on an empty readable is what delivers its end event.
      const chunk = tcp.read(Math.min(tcp.readableLength,65536) || undefined);
      if (!chunk) return false;
      counts.received+=chunk.length;
      send(id,200,chunk);
      return true;
    }
    if (ready()) return;
    waiting.push([tcp,ready]);
    tcp.on("readable",ready);
    tcp.once("end",ready);
    tcp.once("close",ready);
  }
  res.once("close",cleanup);
  // Pick up newly added readers even when all existing peers are idle.
  timer = setTimeout(() => send("",204),100);
}

export function siteTransport(initial, dial = createConnection, {youtubeMedia=false, publicWeb=false, resolve=lookup} = {}) {
  if (publicWeb && (initial.length || youtubeMedia))
    throw Error("Public browsing cannot be mixed with pinned hosts");
  if (youtubeMedia && initial[0]?.hostname !== "www.youtube.com")
    throw Error("--youtube-media requires --site https://www.youtube.com/...");
  const sites = initial.slice();
  const sockets = new Map();
  const counters = ({hostname}) => ({hostname,connections:0,received:0,sent:0,refused:0,idleTimeouts:0,errors:0});
  const stats = sites.map(counters);
  const lookups = new Map();
  function siteIndex(name) {
    const known = sites.findIndex(site => site.hostname === name);
    if (known >= 0) return Promise.resolve(known);
    if (lookups.has(name)) return lookups.get(name);
    // Bound unsuccessful lookups as well as successful ones.
    if (youtubeMedia && lookups.size >= 24) return Promise.reject(Error("Media host limit"));
    const pending = resolveSite("https://" + name,resolve).then(site => {
      stats.push(counters(site));
      return sites.push(site)-1;
    });
    lookups.set(name,pending);
    if (publicWeb) pending.catch(() => lookups.delete(name));
    return pending;
  }
  function handle(req,res,path) {
    const fail = code => res.writeHead(code).end();
    if (path === "tests/peer/read" && req.method === "POST")
      return receive(res,sockets,req.headers["x-connections"]);
    const prefix = publicWeb ? "tests/peer/resolve/" : "tests/peer/media/";
    if ((publicWeb || youtubeMedia) && req.method === "POST" && path.startsWith(prefix)) {
      const name = path.slice(prefix.length);
      if (publicWeb ? !/^[a-z0-9.-]+$/.test(name) : !videoEdge.test(name)) return fail(404);
      return siteIndex(name).then(index => {
        const reply = publicWeb ? {index,address:sites[index].address} : index;
        res.writeHead(200,{"Content-Type":"application/json","Cache-Control":"no-store"}).end(JSON.stringify(reply));
      }, () => fail(404));
    }
    // Only an index into the pinned set can select a TCP destination.
    const match = /^tests\/peer\/(0|[1-9]\d*)\/(http\/)?([a-f0-9-]*)$/.exec(path);
    const site = match && sites[Number(match[1])];
    if (!site || (match[2] && !publicWeb)) return fail(404);
    const port = match[2] ? 80 : 443;
    const token = match[3];
    if (req.method === "POST" && !token) {
      const counts = stats[Number(match[1])];
      const id = randomUUID();
      const tcp = dial({host:site.address, port, family:4, allowHalfOpen:true, noDelay:true});
      sockets.set(id,{tcp,site,port,counts});
      tcp.setTimeout(abandonedSocketMs, () => {
        if (!tcp.destroyed) counts.idleTimeouts++;
        tcp.destroy();
      });
      tcp.on("error", error => {
        if (error.code==="ECONNREFUSED") counts.refused++;
        counts.errors++;
        tcp.destroy();
      });
      tcp.once("close", () => {
        sockets.delete(id);
        if (!res.headersSent) fail(502);
      });
      res.on("close", () => { if (!res.writableEnded) tcp.destroy(); });
      tcp.once("connect", () => {
        counts.connections++;
        res.writeHead(200,{"X-Connection":id,"Cache-Control":"no-store"}).end();
      });
      return;
    }
    const entry = sockets.get(token);
    if (!entry || entry.site !== site || entry.port !== port || entry.tcp.destroyed) return fail(404);
    const {tcp} = entry;
    if (req.method === "DELETE") {
      tcp.destroy();
      return res.writeHead(204).end();
    }
    if (req.method !== "POST" || tcp.writableEnded) return fail(405);
    const n = Number(req.headers["content-length"]);
    if (!Number.isInteger(n) || n < 0 || n > 65536) return fail(413);
    const chunks = [];
    req.on("error", () => tcp.destroy());
    req.on("data",chunk => chunks.push(chunk));
    req.on("end", () => {
      const sent = error => {
        if (!error) stats[Number(match[1])].sent+=n;
        res.writeHead(error ? 502 : 204).end();
      };
      if (!n) tcp.end(sent);
      else tcp.write(Buffer.concat(chunks),sent);
    });
  }
  // A checkpoint must not change as subsequent media chunks arrive.
  function mediaSnapshot() {
    return stats.filter(s=>videoEdge.test(s.hostname)).map(s=>({...s}));
  }
  return {handle,stats,mediaSnapshot,close() { for (const {tcp} of sockets.values()) tcp.destroy(); }};
}
