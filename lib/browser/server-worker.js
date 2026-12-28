// The Wasm server owns Windows handles, IDs, wait queues and object lifetime.
// This worker owns only host endpoints, file bytes and pending transport replies.

// The Wine thread and its ID outlive any one host worker. Its guest registers,
// TEB and stacks live in shared process memory. JIT notifications address
// subscriptions from one particular instance only.
function createThreadWorker(previous) {
  const worker=new Worker('process-worker.js');
  worker.jitNotifications=new Int32Array(new SharedArrayBuffer(4));
  worker.suspended=previous?.suspended ?? new Int32Array(new SharedArrayBuffer(4));
  worker.userTime=previous?.userTime ?? new BigUint64Array(new SharedArrayBuffer(16));
  worker.creditedTime=previous?.creditedTime;
  return worker;
}

function releaseThreadWorker(caller,worker,restart) {
  worker.onmessage=worker.onerror=null;
  worker.terminate();
  // The reply may have arrived between the last Atomics.wait and delivery
  // of releaseWorker. The server owns the mailbox until the next request.
  function wake() {
    if (caller.restart!==wake) return;
    caller.restart=undefined;
    restart(caller.mailbox[1]>>>0);
  }
  caller.restart=wake;
  if (Atomics.load(caller.mailbox,0)) wake();
}

// A SEC_IMAGE section may survive both its file handle and a subsequent
// write to that file. Keep an immutable copy in the broker. Compare all
// bytes before sharing a snapshot, even for the same path and size.
// Endpoints own the references so process exit drops unfinished captures.
function beginImageCapture(endpoints,size) {
  for (const peer of endpoints.values()) {
    for (const entry of peer.openLibraries.values()) {
      if (entry.captured===size && entry.size===size)
        return {image:entry.image,owned:false,captured:0,size,refs:1};
    }
  }
  return {image:null,owned:false,captured:0,size,refs:1};
}
function imagePartMatches(image,part,offset) {
  let pos=0;
  if (!((part.byteOffset | offset)&3)) {
    const words=Math.floor(part.byteLength/4);
    const a=new Uint32Array(image.buffer,offset,words);
    const b=new Uint32Array(part.buffer,part.byteOffset,words);
    for (let i=0;i<words;++i) if (a[i]!==b[i]) return false;
    pos=words*4;
  }
  for (;pos<part.length;++pos) if (image[offset+pos]!==part[pos]) return false;
  return true;
}
function appendImagePart(entry,part) {
  const offset=entry.captured;
  if (!entry.owned && (!entry.image || !imagePartMatches(entry.image,part,offset))) {
    const bytes=new Uint8Array(entry.size);
    if (offset) bytes.set(entry.image.subarray(0,offset));
    entry.image=bytes;
    entry.owned=true;
  }
  if (entry.owned) entry.image.set(part,offset);
  entry.captured+=part.length;
}

// LOAD_LIBRARY_SEARCH_SYSTEM32 prefixes API set hosts and their imports.
// Use the same guest providers as for the corresponding bare DLL names.
// ICU and ATL are fallback providers for bare imports. An explicit System32
// path keeps selecting the requested file unless the host provides DLL search.
const systemDllDirectory = 'c:\\windows\\system32\\';
const systemDllNames = new Set([
  ...amd64Libraries, "d3d12.dll",
  ...amd64DeferredLibraries.filter(name => name !== "icu.dll" && name !== "atl.dll"),
]);
// Restricted searches omit the cwd and do not ask an unrestricted host
// resolver to supply candidates. A DLL's load directory precedes the app
// directory for its imports. The legacy altered path replaces the app dir.
function* searchDirectories(flags,alteredPath,appDirectory,added,legacy,current,i386) {
  const alternate=alteredPath?.slice(0,alteredPath.lastIndexOf('\\')+1);
  if (flags&0x1000) flags|=0xe00; // DEFAULT_DIRS = APPLICATION | USER | SYSTEM32.
  if ((flags&0x100) && alternate) yield alternate;
  if (!flags) yield alternate || appDirectory;
  else if (flags&0x200) yield appDirectory;
  if (flags&0x400) yield* [...added.values()].reverse();
  if (legacy && (!flags || (flags&0x400))) yield windowsPath(legacy,current);
  if (!flags || (flags&0x800)) yield i386 ? 'C:\\windows\\syswow64' : 'C:\\windows\\system32';
  if (!flags && legacy===undefined) yield current;
}

// Resolve a canonical DOS path at the file boundary. The current directory
// and GetSystemDirectory still expose the logical name to a WOW64 caller.
function wow64FilePath(path,disabled=false) {
  if (!/^c:\\windows\\/i.test(path)) return path;
  // Sysnative names the native directory even while redirection is off.
  if (/^c:\\windows\\sysnative(?:\\|$)/i.test(path))
    return path.replace(/^c:\\windows\\sysnative/i,'C:\\Windows\\System32');
  if (disabled) return path;
  if (/^c:\\windows\\regedit\.exe$/i.test(path)) return 'C:\\Windows\\SysWOW64\\regedit.exe';
  if (/^c:\\windows\\system32\\(?:catroot2?|driverstore|drivers\\etc|logfiles|spool)(?:\\|$)/i.test(path))
    return path;
  return path.replace(/^(c:\\windows\\(?:lastgood\\)?)system32(?=\\|$)/i,'$1SysWOW64');
}

function libraryKey(name, i386, systemDllPaths) {
  const lower = name.toLowerCase();
  // After redirection only the SysWOW64 root hosts PE32 providers.
  // filesystemFirst, subdirectories and private paths retain their order.
  if (i386) return lower.replace(/^c:[\\/]windows[\\/]syswow64[\\/]([^\\/]+\.dll)$/, '$1');
  if (!lower.startsWith(systemDllDirectory)) return lower;
  const key = lower.slice(systemDllDirectory.length);
  return systemDllPaths || systemDllNames.has(key) ? key : lower;
}

// Only replace surface conversions in the tested 32-bit Microsoft
// redistributables. A private implementation with the same API name
// may have different rounding, colour handling or side effects.
const d3dxSurfaceDigests=new Map([
  ['d3dx9_24.dll','94ec67763f67932dd4273ef5cc12889a5cef090ffea3ee78a80c7b530272b1b5'],
  ['d3dx9_25.dll','4c54df27ce84d21b2924e64ff79b13e7876ce85d8e0c9c1d0abd8da73888187a'],
  ['d3dx9_26.dll','8ea96fe01c3c86a36fcb3795ae03eb12034003e335ef475571efaeda17c5bc78'],
  ['d3dx9_27.dll','a70d571cd675c97c9eeb4a234dba1d667ffb54ec3bb14defb36b3e2f605ae257'],
  ['d3dx9_28.dll','f3e391b5f1c1f9637cabf2b812b6f5d65e4776c89d779f506f6b643cc563176d'],
  ['d3dx9_29.dll','c5e21c18f8c79bc517da59e3192c39ea73bdcaf85867628187f6b3cca07dd21f'],
  ['d3dx9_30.dll','5edeed79f2359527a55b8189cfa8b9b121cd608d44eead905a0f3436938ad532'],
  ['d3dx9_31.dll','e2065619fe6eb0034833b1dc0369deb4a6edc3110e38a1132eeafcf430c578a5'],
]);
function invalidWorkspacePart(part) {
  return /[:*?"<>|\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i.test(part);
}
function scopedWorkspacePath(raw) {
  const path=windowsPath(raw);
  // No traversal, DOS namespaced paths, wildcards or alternate streams.
  if (path.toLowerCase()!==raw.toLowerCase() ||
      path.slice(3).split('\\').some(invalidWorkspacePart))
    throw Error('Invalid guest path');
  return path;
}
// Extended drive names reach the filesystem without Win32's DOS path
// cleanup. Only pass unambiguous drive paths across the provider boundary.
// A name outside the provider's namespace must not alias a different file.
class FilePathError extends Error {
  constructor(code) { super('Invalid guest filename');this.code=code; }
}
function fileOperationPath(raw,current) {
  const extended=raw.startsWith('\\\\?\\');
  if (extended) {
    raw=raw.slice(4);
    if (raw.length===4 && raw.endsWith('\\')) throw new FilePathError(123);
    if (!/^[a-z]:\\/i.test(raw)) throw new FilePathError(123);
  }
  const directoryOnly=raw.length>3 && raw.endsWith('\\');
  if (directoryOnly) raw=raw.slice(0,-1);
  if (extended && raw.length>3) {
    const parts=raw.slice(3).split('\\');
    for (let i=0;i<parts.length;++i) {
      const part=parts[i], last=i===parts.length-1;
      if (!part || part==='..' || /[/:*?"<>|\x00-\x1f]/.test(part)) throw new FilePathError(123);
      if (part==='.' && last) throw new FilePathError(123);
      if (invalidWorkspacePart(part)) throw new FilePathError(last ? 2 : 3);
    }
  }
  if (!extended && current!==undefined) {
    // Preserve . and .. components for windowsPath to resolve.
    raw=raw.replace(/([^ .\\/])[ .]+$/,'$1');
  }
  const path=extended || current===undefined ? scopedWorkspacePath(raw) : windowsPath(raw,current);
  return {path,directoryOnly};
}
function imageSubsystem(bytes) {
  if (bytes.byteLength<64) return 0;
  const pe=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const nt=pe.getUint32(60,true);
  // Subsystem is at the same offset in PE32 and PE32+ optional headers.
  if (nt+94>bytes.byteLength || pe.getUint32(nt,true)!==0x4550 || pe.getUint16(nt+20,true)<70) return 0;
  return pe.getUint16(nt+24+68,true);
}
function isGraphicsProbeAmd64(bytes) { return isGraphicsPe(bytes,false); }
function isGraphicsPe(bytes,allowI386) {
  if (bytes.byteLength<64) return false;
  const pe=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const nt=pe.getUint32(60,true);
  return pe.getUint16(0,true)===0x5a4d && nt<=bytes.byteLength-26 && pe.getUint32(nt,true)===0x4550 &&
    ((pe.getUint16(nt+4,true)===0x8664 && pe.getUint16(nt+24,true)===0x20b) ||
     (allowI386 && pe.getUint16(nt+4,true)===0x14c && pe.getUint16(nt+24,true)===0x10b));
}
// A worker makes at most one synchronous request at a time. Keep each
// packet size in a private, exactly sized buffer so that validation and
// rendering never access the worker's mutable memory.
function createDrawReader(slot) {
  const header=new Uint32Array(slot,0,3);
  let shortDraw,longDraw;
  return busy=>{
    if (busy) return;
    const resource=header[0],hwnd=header[1],length=header[2];
    if (length!==1808 && length!==1904) return;
    const bytes=length===1808 ? (shortDraw??=new Uint8Array(1808)) : (longDraw??=new Uint8Array(1904));
    bytes.set(new Uint8Array(slot,12,length));
    return {command:23,resource,hwnd,width:0,height:0,color:0,bytes};
  };
}

// Consume consecutive synchronous submissions from one draw slot
// without returning to the task queue for every draw. Only the server
// worker can park, and only until the producer changes operation, the
// slot times out, or the burst budget expires. Each draw still returns
// its own status before the guest can reuse that slot.
function createDrawBurst(wait=Atomics.wait,clock=()=>performance.now()) {
  // Word 1 is set by the submitting thread once it mixes spatial
  // updates with drawing. Other devices never park the broker.
  const word=new Int32Array(new SharedArrayBuffer(8));
  async function run(dispatch) {
    if (!Atomics.load(word,1)) return dispatch();
    const end=clock()+2;
    for (let left=8;left>0;--left) {
      if (left===1 || clock()>=end) return dispatch();
      // Arm before publishing the reply to the current draw.
      Atomics.store(word,0,1);
      await dispatch();
      const time=end-clock();
      if (time>0 && Atomics.load(word,0)===1)
        wait(word,0,1,Math.min(time,0.25));
      // A publication between timeout and disarm is still ours. A later
      // publication misses the claim and uses the ordinary message queue.
      if (Atomics.exchange(word,0,0)!==2) return;
    }
  }
  return {word,run};
}

// Files opened without a host filesystem are read-only byte snapshots.
// The process may have several readers. Take back the live offset before
// another read, seek or close so a previous grant can never be used again.
function takeSnapshotCursor(file) {
  if (!file?.readCursor) return;
  file.offset=Number(Atomics.exchange(file.readCursor,0,-1n));
  file.readCursor=undefined;
}

function readSnapshot(file,q,start,length) {
  if (q.section) {
    q.section.set(file.bytes.subarray(start,start+length));
    return 1;
  }
  if (!(q.inline instanceof SharedArrayBuffer) || length>q.inline.byteLength) return 0;
  new Uint8Array(q.inline,0,length).set(file.bytes.subarray(start,start+length));
  const ahead=q.readAhead;
  if (ahead && !file.asynchronous && q.offset===undefined && length && q.count<=4096 &&
      ahead.cursor instanceof BigInt64Array && ahead.cursor.length===3 &&
      ahead.cursor.buffer instanceof SharedArrayBuffer &&
      ahead.bytes instanceof Uint8Array && ahead.bytes.buffer instanceof SharedArrayBuffer &&
      ahead.bytes.length>=65536 && ahead.bytes.length<=1048576) {
    const base=Math.min(start,Math.max(0,file.bytes.length-ahead.bytes.length));
    const bytes=file.bytes.subarray(base,base+ahead.bytes.length);
    ahead.bytes.set(bytes);
    ahead.cursor[1]=BigInt(base);
    ahead.cursor[2]=BigInt(base+bytes.length);
    file.readCursor=ahead.cursor;
    Atomics.store(ahead.cursor,0,BigInt(start+length));
  }
  return 2;
}

function createTimeoutPoller(server,uptime) {
  let timer,wakeAt;
  function wakeServer() {
    timer=undefined;
    pollTimeouts();
  }
  function pollTimeouts() {
    const ticks = BigInt(Math.floor(uptime()*10000));
    const delay = server.pollTimeouts(BigInt(Date.now())*10000n + 116444736000000000n,ticks);
    // The kernel checks both clocks on every request. An already scheduled
    // browser wakeup can check a later deadline too. Avoid cancelling and
    // starting the same timer hundreds of times during one frame.
    if (delay<0) {
      if (timer!==undefined) clearTimeout(timer);
      timer=undefined;
      return;
    }
    const next=performance.now()+delay;
    if (timer!==undefined) {
      if (wakeAt<=next) return;
      clearTimeout(timer);
    }
    wakeAt=next;
    timer=setTimeout(wakeServer,delay);
  }
  return pollTimeouts;
}

// A D3D11 Draw has no synchronous result. After broker validation its
// private packet can be submitted while the guest builds the next one.
// The host's DXGI queue executes packets in order. Serialize admission
// across guest threads and keep at most six transfers awaiting replies.
function createDrawQueue(onFailure) {
  const pending=new Set();
  let tail=Promise.resolve(),failed=false;
  return {
    submit(send) {
      return tail=tail.then(async()=>{
        if (pending.size===6) await pending.values().next().value;
        if (failed) return false;
        function complete(status) {
          pending.delete(reply);
          // Match draw_primitives. Device loss is reported through the
          // owning device's status word, other errors stop the guest.
          if (!failed && status!==0 && status!==0xc0000008) {
            failed=true;
            onFailure(Number.isInteger(status) ? status : 0xc0000001);
          }
        }
        const reply=Promise.resolve().then(send).then(complete,()=>complete(0xc0000001));
        pending.add(reply);
        return true;
      });
    },
    drain() {
      return tail=tail.then(async()=>{
        await Promise.all(pending);
        return !failed;
      });
    },
  };
}

async function serve(data) {
  // Keep import failures on the same root/drained path as other startup errors.
  importScripts('process-services.js','pe.js');
  const tracePool = data.tracePulmu ? event => postMessage({pid:0,...event}) : undefined;
  const compilers = WebAssembly.Module.customSections(data.module, "execute.pulmu");
  if (compilers.length !== 1) throw Error("Expected one Pulmu compiler");
  const cpuBytes = new Uint8Array(compilers[0]);
  const cpuCompiler = new WebAssembly.Module(cpuBytes);
  const executions = WebAssembly.Module.customSections(cpuCompiler, "pulmu.execution");
  if (executions.length !== 1) throw Error("Expected one Pulmu execution module");
  const cpuExecution = new WebAssembly.Module(executions[0]);
  const compilePage = createPulmuCompiler(() => {
    const worker = new Worker("pulmu-compiler-worker.js");
    worker.postMessage({kind:"pulmuInit",module:cpuCompiler,ready:!!data.tracePulmu});
    return worker;
  }, {measure:data.tracePulmu, reportReady:data.tracePulmu, guestLoad:pulmuGuestLoad(() => endpoints.values()), onJob:tracePool});
  const notifyCpu = createPulmuNotifications();
  const baseline = createPulmuBaselineBroker(compilePage,notifyCpu);
  const pulmuPacks = createPulmuPacks(pulmuManifest,undefined,tracePool);
  const aot = createPulmuAot(pulmuManifest,pulmuPacks);
  function pageProfile(image) {
    return isI386(image) ? "i386/"+image.length+"/"+pulmuPageKey(image.subarray(0,4096),false,0n).key : pulmuImageKey(image);
  }
  const pages = createPulmuPageRegistry({
    aot, notify:notifyCpu,
    version: pulmuPageKey(cpuBytes,true,0n).key,
    // Loop jobs use the baseline broker. Disable page-wide jobs and
    // profile-driven startup promotion when isolating that policy.
    compile: data.tier2 === false || data.tier2 === "loop" || data.tier2 === "paths" ? undefined : compilePage,
  });
  const dwmFrameAttributes = {
    [GUI_DWM_CAPTION_COLOR]: 'caption',
    [GUI_DWM_TEXT_COLOR]: 'text',
    [GUI_DWM_BORDER_COLOR]: 'border',
    [GUI_DWM_CORNER_PREFERENCE]: 'corners',
    [GUI_DWM_DARK_MODE]: 'dark',
    [GUI_DWM_NONCLIENT_RTL]: 'rtl',
    [GUI_DWM_DISALLOW_PEEK]: 'no-peek',
    [GUI_DWM_EXCLUDED_FROM_PEEK]: 'no-peek-fade',
    [GUI_DWM_DISABLE_TRANSITIONS]: 'no-transitions',
  };
  // The group already shares one uptime across threads and child processes.
  // A successful presentation starts a new interval, never a failed draw.
  const frameClock=data.d3d9Runtime && data.d3d9FrameBudgetMs ? createFrameClock(data.d3d9FrameBudgetMs) : undefined;
  const presenting=frameClock && new Map();
  const autoPacing=data.d3d9FrameBudgetMs==="auto";
  let idleTimer;
  const uptime=frameClock ? ()=>frameClockTime(frameClock,performance.now()) : ()=>performance.now();
  function paceFrame(active) {
    const rate=updateFrameClock(frameClock,performance.now(),active);
    if (autoPacing) {
      clearTimeout(idleTimer);
      if (active) idleTimer=setTimeout(()=>paceFrame(false),frameClock.sequence[1]);
    }
    if (rate!==undefined) postMessage({kind:'streamRate',rate});
  }
  function stopPresenting(pid,tid,hwnd) {
    const device=presenting?.get(pid);
    if (!device || (tid!==undefined && device.tid!==tid) || (hwnd!==undefined && device.hwnd!==hwnd)) return;
    presenting.delete(pid);
    if (!presenting.size) paceFrame(false);
  }
  let dxgiAdapterKind;
  const endpoints = new Map(), pending = new Map(), files = new Map();
  const loopback=createLoopback();
  // Wine recycles both process and thread IDs. File grants and watch
  // requests can outlive their issuer while a provider awaits I/O. Give
  // every launch a distinct owner so an old request stays revoked even
  // when a later process has the same PID.
  let nextFileOwner=0;
  // Any process can write a section observed by a peer's next IPC.
  const nativeSectionActivity=new Int32Array(new SharedArrayBuffer(4));
  const leases=createSectionLeases(caller=>
    endpoints.get(caller.owner.pid)===caller.owner && caller.owner.workers.has(caller.tid) &&
    server.liveThread(caller.owner.pid,caller.tid),respond);
  const pendingStatus = 0x103;
  const objectTimings=data.tracePulmu ? createObjectTimings() : undefined;
  const rootDir = 'C:\\';
  const rootPath = windowsPath(data.path,rootDir);
  const libraries = Object.create(null);
  const filesystemFirst = new Set(data.filesystemFirst);
  const systemDllPaths = !!(data.packageData || data.hostDllSearch);
  const deferredAssets = new Map([...amd64DeferredLibraries, "d3d11/d3d12.dll"].map(name => [name, null]));
  for (const [name, bytes] of Object.entries(data.files)) {
    // DLL selection is separate from ordinary filesystem reads.
    if (!/[\\/]/.test(name) && (/\.(?:dll|drv)$/i.test(name) || name==='wow64host.exe')) libraries[name.toLowerCase()]=bytes;
    else files.set(windowsPath(name,rootDir).toLowerCase(),bytes);
  }
  // A native root does not need WoW64 until it starts its first PE32 child.
  // Share one in-flight load and only publish a complete set of runtime images.
  let wow64Loading;
  async function loadWow64Libraries() {
    const pending=wow64Libraries.filter(name => !libraries[name]);
    const loaded=await Promise.all(pending.map(async name=>{
      const response=await fetch(name);
      if (!response.ok) throw Error('Could not load '+name+' (HTTP '+response.status+')');
      const source=await response.arrayBuffer();
      const bytes=new Uint8Array(new SharedArrayBuffer(source.byteLength));
      bytes.set(new Uint8Array(source));
      return [name,bytes];
    }));
    for (const [name,bytes] of loaded) libraries[name]=bytes;
  }
  let nextRead = 0;
  const reads = new Map();
  function requestHost(message,transfer=[]) {
    return new Promise((resolve, reject) => {
      const id = ++nextRead;
      reads.set(id, { resolve, reject });
      postMessage({ ...message, id },transfer);
    });
  }
  let renderer9;
  async function renderD3D9(q) {
    if (!renderer9) {
      const {createD3D9Broker}=await import('./d3d9-broker.js');
      renderer9 ??= createD3D9Broker(requestHost);
    }
    if (!endpoints.get(q.pid)?.workers.has(q.tid)) return 0xc0000008;
    return renderer9.transfer(q);
  }
  function readFile(path) {
    const cached = files.get(path.toLowerCase());
    if (cached) return Promise.resolve(cached);
    return requestHost({ kind: 'readGuestFile', path });
  }
  // Standalone process groups can still start without a launch prefetch.
  const serverModule = data.serverModule ??
    await WebAssembly.compile(await (await fetch('process-server.wasm')).arrayBuffer());
  const keyGeneration = new Int32Array(new SharedArrayBuffer(4));
  const instance = await WebAssembly.instantiate(serverModule, {transport: {
    keysChanged() { Atomics.add(keyGeneration,0,1); },
    wake(tid,status) {
      const continuation = pending.get(tid);
      if (continuation) {
        pending.delete(tid);
        objectTimings?.wake(continuation);
        queueMicrotask(() => continuation(status));
      }
    }
  }});
  const server = instance.exports;
  // A window procedure can only be swapped by its owner. Destroying a
  // window or terminating a thread can also retire descendant HWNDs, so
  // invalidate cached lookups across all workers before those operations.
  const windowGeneration = new Int32Array(new SharedArrayBuffer(4));
  function values(count = 4) { return Array.from(new Uint32Array(server.memory.buffer, server.result(), count)); }
  function retainThreadTime(tid,worker) {
    if (worker.timeFinal) return;
    const time=Atomics.load(worker.userTime,0);
    const cycles=Atomics.load(worker.userTime,1);
    server.accountThreadTime(tid,Number(time&0xffffffffn),Number(time>>32n),
      Number(cycles&0xffffffffn),Number(cycles>>32n));
    worker.creditedTime=[time,cycles];
  }
  const gestureTargets=new Map(), gesturePackets=new Map();
  let gestureSequence=0,gestureInstance=0;
  const forgetWindowGestures=hwnd=>{
    gestureTargets.delete(hwnd);
    for (const [handle,packet] of gesturePackets) if (packet.hwnd===hwnd) gesturePackets.delete(handle);
  };
  // A queued message carries an ID, never a pointer or the preedit text.
  // Only the focused window's UI thread may take its own pending update.
  const textServices=new Map();
  let nextEdit=0;
  function queueEdit(event) {
    if (!textServices.size || !server.compositionTarget(event.tid,event.hwnd)) return false;
    const [hwnd,tid]=values();
    const service=textServices.get(tid);
    if (!service || !ownsLiveWindow(service.pid,tid,hwnd)) return false;
    const {text,composing,caret}=event;
    if (text.length>GUEST_TSF_LIMIT || service.pending.size>=256 ||
        service.units+text.length>GUEST_TSF_LIMIT*2) return false;
    const id=nextEdit=(nextEdit+1)>>>0 || 1;
    if (!server.compositionInput(tid,hwnd,id,text.length)) return false;
    service.pending.set(id,{hwnd,text,composing,caret,source:event.hwnd,thread:event.tid});
    service.units+=text.length;
    return true;
  }

  const oleDropTargets=new Map();
  let oleDropSequence=0;
  function ownsLiveWindow(pid,tid,hwnd) {
    if (!server.liveThread(pid,tid) || !server.windowCommand(tid,hwnd,GUI_QUERY_WINDOW_THREAD,0)) return false;
    const [status,ownTid,ownPid]=values();
    return !status && ownTid===tid && ownPid===pid && !server.windowCommand(tid,hwnd,GUI_IS_WINDOW_IN_DESTROY,0);
  }
  function publishScrollbar(tid,hwnd,bar) {
    if (server.getScrollState(tid,hwnd,bar)) return;
    const [low,high,page,pos,visible,disabled]=values(6);
    postMessage({kind:'scrollbarState',hwnd,bar,low:low|0,high:high|0,
      page,pos:pos|0,visible:!!visible,disabled});
  }
  const watchModule=data.directoryWatchPort ? await import('./shell-watch-broker.js') : null;
  const watchTransport=watchModule?.createDirectoryWatchClient(data.directoryWatchPort);
  const watchClient=watchTransport && {
    watchDirectory(pid,path,options) {
      const owner=endpoints.get(pid)?.fileOwner;
      if (!owner) return Promise.reject(new Error('Directory watch owner exited'));
      return watchTransport.watchDirectory(owner,path,options);
    },
  };
  const directoryChanges=watchModule?.directoryChangeBroker(watchClient,(pid,handle,signaled)=>{
    if (server.setDirectoryWatchEvent(pid,handle,signaled ? 1 : 0)) return false;
    if (signaled) pollTimeouts();
    return true;
  });
  const shellWatches=watchModule?.shellWatchBroker(data.directoryWatchPort,{
      alive({pid,tid,hwnd}) {
        if (!server.liveThread(pid,tid) ||
            !server.windowCommand(tid,hwnd,GUI_QUERY_WINDOW_THREAD,0)) return false;
        const [status,ownTid,ownPid]=values();
        return !status && ownTid===tid && ownPid===pid && !server.windowCommand(tid,hwnd,GUI_IS_WINDOW_IN_DESTROY,0);
      },
      post({pid,tid,hwnd},message,cookie) {
        return !!server.postWindowMessage(tid,hwnd,message,cookie,pid);
      },
    },watchClient);
  function shellWatchDequeued(pid,tid,record) {
    if (!shellWatches) return;
    const [message,hwnd,cookie,sender]=record;
    if (hwnd && cookie>=0x80000000 && sender===pid)
      shellWatches.dequeue({pid,tid,hwnd},message,cookie);
  }
  function respond(endpoint, status, values = []) {
    const m = endpoint.mailbox;
    m.fill(0, 2, 6);
    m.set(values, 2);
    m[1] = status;
    Atomics.store(m, 0, 1);
    Atomics.notify(m, 0);
    endpoint.restart?.();
  }
  const ioEvents={
    retainPort(tid,handle) {return server.retainIoPort(tid,handle);},
    releasePort(port) {server.releaseIoPort(port);},
    post(port,key,address,status,bytes) {
      server.completePipeIo(port,key,address,Number(status),BigInt(bytes));
      pollTimeouts();
    },
    acquire(pid,tid,handle) {
      if (server.retainRegistryEvent(tid,handle)) return 0;
      const retained=values()[0];
      server.setDirectoryWatchEvent(pid,retained,0);
      return retained;
    },
    release(pid,handle,signal) {
      server.completeRegistryEvent(pid,handle,signal);
      pollTimeouts();
    },
  };
  const pipes=createGuestPipes(respond,ioEvents);
  const diskCompletions=createDiskCompletions(ioEvents);
  const directoryReads=watchModule?.directoryReadBroker(watchClient,{
    acquire:ioEvents.acquire, release:ioEvents.release, post:diskCompletions.pending,
  });
  const consoles=createConsoleDriver(respond);
  const notifications=new Map(), popups=new Map();
  const trayKey=(pid,hwnd,id)=>[pid,hwnd,id].join('/');
  function clearShell(pid,hwnd) {
    shellWatches?.release(pid,undefined,hwnd);
    for(const [key,icon] of notifications) if(icon.pid===pid && (hwnd===undefined || icon.hwnd===hwnd)) {
      notifications.delete(key);
      postMessage({kind:'trayRemove',key});
    }
    for(const [tid,popup] of popups) if(popup.pid===pid && (hwnd===undefined || popup.hwnd===hwnd)) {
      popups.delete(tid);
      respond(popup.caller,0,[0]);
      postMessage({kind:'popupClosed',tid});
    }
  }
  let cursor=[0,0],cursorClip;
  // Guest desktop coordinates only. Never move or lock the host pointer.
  function desktopCursorBounds() {
    const size=BigInt.asUintN(64,Atomics.load(data.screenSize,0));
    return [0,0,Number(size&0xffffffffn),Number(size>>32n)];
  }
  function confineCursor(x,y,bounds) {
    const [left,top,right,bottom]=bounds;
    return [Math.max(left,Math.min(x,right-1)),Math.max(top,Math.min(y,bottom-1))];
  }
  function confinePointerEvent(event) {
    if (!cursorClip || !server.windowCommand(event.tid,event.hwnd,GUI_READ_WINDOW_GEOMETRY,WINDOW_GEOMETRY_CLIENT_ORIGIN)) return;
    const [x,y]=values(2).map(v=>v|0);
    const [cx,cy]=confineCursor(x+event.x,y+event.y,cursorClip.rect);
    event.x=cx-x;
    event.y=cy-y;
  }
  // A process receives only hardware input accepted by its Wine window.
  // Keep a bounded, sequence-addressed history while buffered DirectInput
  // devices are acquired. Each device has its own read position, independent
  // of PeekMessage and of other devices on the same input queue.
  function directInput(tid) {
    for (const endpoint of endpoints.values())
      if (endpoint.directInput && endpoint.workers.has(tid)) return endpoint.directInput;
  }
  // Keep a multiple of the ring capacity while reserving 0 and UINT_MAX
  // for subscription and release.
  const nextInputSequence=sequence=>sequence===0xfffffc00 ? 1 : sequence+1;
  function pushInput(stream,object,value) {
    const sequence=nextInputSequence(stream.sequence);
    stream.records[sequence%1024]=[sequence,object,value,Math.floor(uptime())];
    stream.sequence=sequence;
    Atomics.store(stream.latest,0,sequence);
  }
  function directPointer(tid,point,down) {
    const stream=directInput(tid);
    if (!stream) return;
    for (let axis=0;axis<2;++axis)
      if (point[axis]!==stream.position[axis]) pushInput(stream,axis,point[axis]);
    stream.position=point;
    if (down!==undefined) pushInput(stream,3,down ? 128 : 0);
  }
  const clickFocus=createClickFocus(event=>{
    const endpoint=event.pid ? endpoints.get(event.pid) : null;
    if (endpoint?.editTextKey?.(event)) return true;
    if (!server.keyboardInput(event.vk,event.scan,event.flags,event.hwnd,event.tid,event.textCharacter ?? 0))
      return false;
    directKeyboard(event);
    return true;
  });
  function directKeyboard(event) {
    const stream=directInput(event.tid);
    if (!stream) return;
    const scan=event.scan|((event.flags&1)<<8);
    const code=0x1000000|(event.vk<<16)|scan;
    const down=!(event.flags&2);
    if (down && stream.pressed.has(code)) return;
    if (down) stream.pressed.add(code);
    else stream.pressed.delete(code);
    pushInput(stream,code,down ? 128 : 0);
  }
  function inputRecord(endpoint,after) {
    if (!after) {
      const stream=endpoint.directInput??={sequence:1,users:0,records:[],pressed:new Set(),position:cursor,
        latest:endpoint.inputSequence};
      Atomics.store(stream.latest,0,stream.sequence);
      stream.users++;
      return [stream.sequence,cursor[0],cursor[1]];
    }
    const stream=endpoint.directInput;
    if (!stream) return [];
    if (after===0xffffffff) {
      if (!--stream.users) {
        Atomics.store(stream.latest,0,0);
        delete endpoint.directInput;
      }
      return [];
    }
    if (after===stream.sequence) return [after];
    const next=nextInputSequence(after);
    const record=stream.records[next%1024];
    // A reader that missed the entire ring gets an overflow indication
    // and a fresh cursor origin instead of stale or cross-device events.
    return record?.[0]===next ? record : [stream.sequence,0xffffffff,cursor[0],cursor[1]];
  }

  const systemMenus=new Map();
  function menuCommandEnabled(items,id) {
    return items.some(item=>!(item.flags&0x803) &&
      (item.children.length ? menuCommandEnabled(item.children,id) : item.id===id));
  }
  const cursorShapes=new Map([
    [0,'none'],[32512,'default'],[32513,'text'],[32514,'wait'],[32515,'crosshair'],
    [32642,'nwse-resize'],[32643,'nesw-resize'],[32644,'ew-resize'],[32645,'ns-resize'],
    [32646,'move'],[32648,'not-allowed'],[32649,'pointer'],[32650,'progress'],[32651,'help'],
  ]);
  const activeCursors=new Map(), cursorShowCounts=new Map(), windowCursorDefaults=new Map();
  const cursorOwners=new Map();
  let nextCursor=0x10000;
  function releaseCursor(id) {
    cursorShapes.delete(id);
    cursorOwners.delete(id);
    for (const [hwnd,record] of windowCursorDefaults)
      if (record.shape===id) windowCursorDefaults.delete(hwnd);
    postMessage({kind:'cursorImage',id});
  }
  function setCursorShape(tid,shape) {
    activeCursors.set(tid,shape);
    postMessage({kind:'cursorShape',tid,cursor:cursorShowCounts.get(tid)<0 ? 'none' : cursorShapes.get(shape)});
  }
  let pointerWindow;
  const mouseTracks=new Map();
  const trackHover=1, trackLeave=2, trackNonClient=16, trackQuery=0x40000000, trackCancel=0x80000000;
  const mouseHover=0x02a1, mouseLeave=0x02a3, ncMouseLeave=0x02a2;
  // Wine win32u/sysparams defaults for the compact desktop mouse profile.
  const defaultHoverTime=400, hoverRadius=2;
  function cancelMouseTrack(tid) {
    clearTimeout(mouseTracks.get(tid)?.timer);
    mouseTracks.delete(tid);
  }
  function leavePointerWindow(tid,hwnd) {
    if (pointerWindow?.tid!==tid || pointerWindow.hwnd!==hwnd) return;
    pointerWindow=undefined;
    const track=mouseTracks.get(tid);
    if (track?.hwnd!==hwnd) return;
    cancelMouseTrack(tid);
    if (track.flags&trackLeave)
      server.postMouseTracking(tid,hwnd,track.flags&trackNonClient ? ncMouseLeave : mouseLeave,0,0,0);
  }
  function restartMouseHover(tid,track,pointer) {
    clearTimeout(track.timer);
    track.x=pointer.x;
    track.y=pointer.y;
    track.timer=setTimeout(()=>{
      if (mouseTracks.get(tid)!==track || pointerWindow?.tid!==tid || pointerWindow.hwnd!==track.hwnd) return;
      const {x,y,keys}=pointerWindow;
      server.postMouseTracking(tid,track.hwnd,mouseHover,keys,x,y);
      track.flags&=~trackHover;
      if (!track.flags) cancelMouseTrack(tid);
    },track.time);
  }
  const pollTimeouts=createTimeoutPoller(server,uptime);
  function wait(endpoint, status, complete) {
    if (status === pendingStatus) pending.set(endpoint.tid,complete);
    else complete(status);
    pollTimeouts();
  }
  const objectRequest=createObjectRequest(server,pollTimeouts,wait,respond,pendingStatus,objectTimings);
  function drainJobExits() {
    for (let record; (record=server.takeJobExit());) {
      const target=endpoints.get(Number(record&0xffffffffn));
      if (target) finish(target,Number(record>>32n)>>>0,undefined,true);
    }
  }
  function finish(endpoint, code, error, jobExit=false) {
    if (endpoints.get(endpoint.pid) !== endpoint) return;
    pollTimeouts();
    stopPresenting(endpoint.pid);
    renderer9?.release(endpoint.pid);
    clearShell(endpoint.pid);
    consoles.release(endpoint.pid);
    endpoint.sectionTable?.release();
    endpoint.videoCodecs?.close();
    leases.release(endpoint);
    pipes.release(endpoint.pid);
    directoryReads?.release(endpoint.pid);
    diskCompletions.release(endpoint.pid);
    directoryChanges?.release(endpoint.pid);
    for (const [hwnd,target] of oleDropTargets) if (target.pid===endpoint.pid) {
      oleDropTargets.delete(hwnd);
      postMessage({kind:'oleDropTarget',hwnd,enabled:false});
    }
    for (const [hwnd,menu] of systemMenus) if (menu.pid===endpoint.pid) systemMenus.delete(hwnd);
    for (const [hwnd,target] of gestureTargets) if (target.pid===endpoint.pid) forgetWindowGestures(hwnd);
    for (const [handle,packet] of gesturePackets) if (packet.pid===endpoint.pid) gesturePackets.delete(handle);
    if (cursorClip?.pid===endpoint.pid) cursorClip=undefined;
    loopback.release(endpoint);
    endpoints.delete(endpoint.pid);
    postMessage({kind:'processClosed',pid:endpoint.pid,fileOwner:endpoint.fileOwner,
      code:code>>>0,...(error ? {error} : {})});
    if (data.hostPrinter) postMessage({kind:'guestPrintExit',pid:endpoint.pid});
    for (const [tid,worker] of endpoint.workers) {
      if (worker.memoryRequest) respond(worker.memoryRequest.caller,0xc000010a);
      if (!jobExit) retainThreadTime(tid,worker);
      pages.close(worker);
      baseline.close(worker);
      worker.terminate();
      pending.delete(tid);
      cancelMouseTrack(tid);
      if (pointerWindow?.tid===tid) pointerWindow=undefined;
      activeCursors.delete(tid);
      cursorShowCounts.delete(tid);
      textServices.delete(tid);
    }
    for (const [hwnd,record] of windowCursorDefaults) if (record.pid===endpoint.pid) windowCursorDefaults.delete(hwnd);
    for (const [id,owner] of cursorOwners) if (owner===endpoint.pid) releaseCursor(id);
    Atomics.add(windowGeneration,0,1);
    if (!jobExit) server.finishProcess(endpoint.pid, code);
    if (endpoint.root) postMessage({kind:'root', code:code >>> 0, error});
    if (!endpoints.size) postMessage({kind:'drained'});
    else if (!jobExit) drainJobExits();
  }
  function setWindowCaption(tid,hwnd,title) {
    const scratch=new Uint16Array(server.memory.buffer,server.windowCaptionBuffer(),title.length);
    for (let i=0;i<title.length;i++) scratch[i]=title.charCodeAt(i);
    return server.setWindowCaption(tid,hwnd,title.length);
  }
  function writeClassName(name) {
    if (typeof name!=='string') return 0;
    if (!name.length || name.length>255) return -1;
    const buffer=new Uint16Array(server.memory.buffer,server.classNameBuffer(),name.length);
    for (let i=0;i<name.length;i++) buffer[i]=name.charCodeAt(i);
    return name.length;
  }
  onmessage=({data:event})=>{
    if (event.kind==='guestFile') {
      const read=reads.get(event.id);
      reads.delete(event.id);
      if(event.error) read?.reject(Error(event.error));
      else read?.resolve(event.reply ?? event.bytes);
      return;
    }
    pollTimeouts();
    if (event.kind==='displayChanged') {
      // Ignore stale pane sizes if a newer mode has already been published.
      if (Atomics.load(data.screenSize,1)===event.generation) cursorClip=undefined;
      if (Atomics.load(data.screenSize,1)===event.generation)
        server.displayChanged(event.width,event.height);
      return;
    }
    if (event.kind==='trayInput') {
      cursor=[event.x,event.y];
      const icon=notifications.get(event.key);
      if(icon?.callback) {
        const modern=icon.version>=4;
        const message=event.context ? (modern ? 0x7b : 0x205) : (modern ? 0x400 : 0x202);
        server.postWindowMessage(icon.tid,icon.hwnd,icon.callback,
          modern ? (event.y<<16)|(event.x&65535) : icon.id, modern ? (icon.id<<16)|message : message);
      }
    }
    if (event.kind==='popupResult') {
      const popup=popups.get(event.tid);
      if(popup) {
        popups.delete(event.tid);
        if(event.id && !(popup.flags&(0x100|0x80))) {
          const menu=systemMenus.get(popup.hwnd);
          if (!popup.system || (menu?.handle===popup.handle && menuCommandEnabled(menu.items,event.id)))
            server.windowCommand(event.tid,popup.hwnd,popup.system ? GUI_SYSTEM_COMMAND : GUI_MENU_COMMAND,event.id);
        }
        respond(popup.caller,0,[popup.flags&0x100 ? event.id : Number(!!event.id)]);
      }
    }
    if (event.kind==='systemMenuCommand') {
      const menu=systemMenus.get(event.hwnd);
      if (menu?.tid===event.tid && menuCommandEnabled(menu.items,event.id))
        server.windowCommand(event.tid,event.hwnd,GUI_SYSTEM_COMMAND,event.id);
      return;
    }
    if (event.kind==='activate' || event.kind==='deactivate' || (event.kind==='pointer' && event.down))
      clickFocus.cancel();
    if(event.kind==='activate') server.windowCommand(event.tid,event.hwnd,GUI_HOST_ACTIVATE,0);
    if(event.kind==='deactivate') server.windowCommand(event.tid,event.hwnd,GUI_HOST_DEACTIVATE,0);
    if (event.kind==='upDownFixtureClick') {
      const endpoint=endpoints.get(event.pid);
      if (endpoint?.root && endpoint.tid===event.tid && endpoint.upDownClick?.(event))
        cursor=values().slice(0,2);
      return;
    }
    if (event.kind==='childPositionFixtureClick') {
      const endpoint=endpoints.get(event.pid);
      if (endpoint?.root && endpoint.tid===event.tid && endpoint.childPositionClick?.(event))
        cursor=values().slice(0,2);
      return;
    }
    if (event.kind==='oleTextDrop') {
      const {pid,tid,hwnd,text,x,y,keys}=event;
      const target=oleDropTargets.get(hwnd);
      if (target?.pid!==pid || target.tid!==tid || target.pending || !ownsLiveWindow(pid,tid,hwnd) ||
          typeof text!=='string' || text.length>=GUEST_OLE_TEXT_DROP_LIMIT || text.includes('\0') ||
          !Number.isInteger(x) || !Number.isInteger(y) || !Number.isInteger(keys)) return;
      oleDropSequence=(oleDropSequence+1)>>>0 || 1;
      if (server.postWindowMessage(tid,hwnd,GUEST_OLE_TEXT_DROP_MESSAGE,oleDropSequence,pid))
        target.pending={id:oleDropSequence,text,x,y,keys:keys&44};
      return;
    }
    if (event.kind==='scrollbarHit') {
      if (ownsLiveWindow(event.pid,event.tid,event.hwnd))
        server.scrollbarHit(event.tid,event.hwnd,event.bar,event.action);
      return;
    }
    if (cursorClip && (event.kind==='pointerMotion' || event.kind==='pointerWheel' || event.kind==='pointer'))
      confinePointerEvent(event);
    if (event.kind==='pointerWheel') {
      const {pid,tid,hwnd,x,y,axis,delta}=event;
      if (!ownsLiveWindow(pid,tid,hwnd) || x!==(x|0) || y!==(y|0) ||
          !server.pointerWheel(tid,hwnd,x,y,axis,delta)) return;
      cursor=values().slice(0,2);
      return;
    }
    if (event.kind==='pointerMotion') {
      const {pid,tid,hwnd,x,y,keys,inside}=event;
      if (!inside) { leavePointerWindow(tid,hwnd); return; }
      const same=pointerWindow?.tid===tid && pointerWindow.hwnd===hwnd;
      if (same && pointerWindow.x===x && pointerWindow.y===y && pointerWindow.keys===keys) return;
      if (!ownsLiveWindow(pid,tid,hwnd) || !server.pointerMotion(tid,hwnd,x,y)) return;
      cursor=values().slice(0,2);
      directPointer(tid,cursor);
      if (!same && pointerWindow) leavePointerWindow(pointerWindow.tid,pointerWindow.hwnd);
      pointerWindow={tid,hwnd,x,y,keys};
      if (!same && windowCursorDefaults.has(hwnd)) setCursorShape(tid,windowCursorDefaults.get(hwnd).shape);
      const track=mouseTracks.get(tid);
      if (track?.hwnd===hwnd && (track.flags&trackHover) &&
          (Math.abs(x-track.x)>hoverRadius || Math.abs(y-track.y)>hoverRadius))
        restartMouseHover(tid,track,pointerWindow);
      return;
    }
    if (event.kind==='touchPan') {
      const {pid,tid,hwnd,x,y,phase}=event, target=gestureTargets.get(hwnd);
      if (target?.pid!==pid || target.tid!==tid || target.disabled || !ownsLiveWindow(pid,tid,hwnd) ||
          x!==(x|0) || y!==(y|0) || ![0,1,2].includes(phase) ||
          (phase===0 ? target.instance : !target.instance) ||
          !server.windowCommand(tid,hwnd,GUI_READ_WINDOW_GEOMETRY,WINDOW_GEOMETRY_CLIENT_ORIGIN)) return;
      const [left,top]=values(2);
      const location=(((top|0)+y)&0xffff)<<16 | (((left|0)+x)&0xffff);
      if (phase===0) {
        if (target.pending>252) return;
        gestureInstance=(gestureInstance+1)>>>0 || 1;
        target.instance=gestureInstance;
      }
      if (phase===1 && target.pending>=254) return;
      const events=phase===0 ? [[1,1],[4,1]] : phase===2 ? [[4,4],[2,4]] : [[4,0]];
      for (const [id,flags] of events) {
        if (target.pending>=256 || gestureSequence===0xffffffff) break;
        const handle=++gestureSequence;
        if (server.postWindowMessage(tid,hwnd,0x0119,0,handle)) {
          gesturePackets.set(handle,{pid,tid,hwnd,info:[flags,id,hwnd,location,target.instance,handle]});
          target.pending++;
        }
      }
      if (phase===2) target.instance=0;
      return;
    }
    if (event.kind==='pointer' && server.pointerInput(event.tid,event.hwnd,event.x,event.y,event.down,event.button ?? 0)) {
      cursor=values().slice(0,2);
      directPointer(event.tid,cursor,event.down);
      if (event.down && !event.button) clickFocus.clicked(event.tid,event.hwnd);
    }
    if (event.kind==='keyboard' && event.hwnd && event.tid) clickFocus.key(event);
    if (event.kind==='textInput' && event.hwnd && event.tid) {
      if (typeof event.text!=="string" || /[\x00-\x1f\x7f-\x9f\ud800-\udfff\ufffe\uffff]/u.test(event.text)) return;
      if (queueEdit(event) || event.composing) return;
      for (const ch of event.text)
        if (!server.committedTextInput(event.tid,event.hwnd,ch.codePointAt(0))) break;
    }
    if (event.kind==='menu') server.windowCommand(event.tid,event.hwnd,GUI_MENU_COMMAND,event.id);
    if (event.kind==='resize') server.windowCommand(event.tid,event.hwnd,event.maximized ? GUI_REQUEST_MAXIMIZE : GUI_REQUEST_RESIZE,(event.height<<16)|event.width);
    if (event.kind==='close') server.windowCommand(event.tid,event.hwnd,GUI_CLOSE,0);
  };
  // Legacy test providers have one resource table. The D3D11 runtime
  // instead binds a private table to each process that opens a device.
  let fixtureGraphicsOwner;
  async function spawn(parent, path, command, cwd, primaryIdentity=false, childLaunch) {
    if (parent?.owner.noChildProcesses) return respond(parent,0xc0000022);
    const file = await readFile(path);
    if (parent && !server.liveThread(parent.owner.pid,parent.tid)) return;
    if (!file) {
      if (parent) return respond(parent,0xc0000034);
      throw Error('Missing root executable: '+path);
    }
    const wow64=isI386(file);
    if (!parent) void pages.prepare(file,pageProfile(file));
    if (wow64 && parent && !libraries['wow64host.exe']) {
      try {
        await (wow64Loading ??= loadWow64Libraries().finally(()=>{ wow64Loading=undefined; }));
      } catch (error) {
        console.error('Could not start 32-bit child',error);
        if (server.liveThread(parent.owner.pid,parent.tid)) respond(parent,0xc0000135);
        return;
      }
      if (!server.liveThread(parent.owner.pid,parent.tid)) return;
    }
    // A packaged launcher can start another instance of its own image to
    // host a session. Only the registered executable has this identity.
    const packageData = (!parent || (primaryIdentity && parent.owner.packaged)) &&
      data.packageData?.executablePath.toLowerCase() === path.toLowerCase()
      ? data.packageData : undefined;
    const testGraphicsTransfer = data.testGraphicsTransfer===true &&
      (data.runtimeD3D11===true || !parent || !!packageData) && isGraphicsProbeAmd64(file);
    const runtimeD3D11 = testGraphicsTransfer && data.runtimeD3D11===true;
    let graphicsAttached=false;
    const d3d11Status=runtimeD3D11 && data.d3d11Status instanceof Uint32Array &&
      data.d3d11Status.length===1 && data.d3d11Status.buffer instanceof SharedArrayBuffer ?
      (parent ? new Uint32Array(new SharedArrayBuffer(4)) : data.d3d11Status) : undefined;
    if (d3d11Status) Atomics.store(d3d11Status,0,0xc0000008);
    const testGraphicsSnapshots = testGraphicsTransfer && data.testGraphicsSnapshots===true;
    const testD3D11ReadbackFixture = testGraphicsTransfer && data.testD3D11ReadbackFixture===true;
    const testDxgiHwndFixture = testGraphicsTransfer && data.testDxgiHwndFixture===true;
    // A live D3D9 binding scopes names to a single process, thread and
    // window. Check the format and row padding before reading guest memory.
    function validFixedUpdate(name,kind,offset,length) {
      const buffer=fixtureD3D9Target?.buffers?.get(name);
      return !!buffer && buffer.kind===kind && Number.isInteger(length) && length>0 &&
        Number.isInteger(offset) && offset>=0 && offset<=buffer.size-length &&
        ((offset|length)&(kind===2 ? 1 : 3))===0;
    }
    function validXyzDraw(count,depth,length) {
      return Number.isInteger(count) && count>0 && count<=1365 && length===192+48*count &&
        (depth===0 || depth===1 || depth===3);
    }
    const runtimeVulkan = data.runtimeVulkan===true && isGraphicsProbeAmd64(file);
    const vulkanReplies = runtimeVulkan ? new Map() : null;
    const runtimeD3D9 = data.d3d9Runtime===true && isGraphicsPe(file,true);
    const testD3D9Fixture = runtimeD3D9 || testGraphicsTransfer && data.testD3D9Fixture===true;
    const testD3D9Index32Fixture = runtimeD3D9 || testD3D9Fixture && data.testD3D9Index32Fixture===true;
    const testD3D9IndexStripFixture = runtimeD3D9 || testD3D9Fixture && data.testD3D9IndexStripFixture===true;
    const testD3D9ScissorFixture = runtimeD3D9 || testD3D9Fixture && data.testD3D9ScissorFixture===true;
    const testD3D9ColorWriteFixture = runtimeD3D9 || testD3D9Fixture && data.testD3D9ColorWriteFixture===true;
    const testD3D9ViewportFixture = runtimeD3D9 || testD3D9Fixture && data.testD3D9ViewportFixture===true;
    // The owning provider must attest these optional modes before a payload copy.
    let fixtureD3D9Index32Status=0xc00000bb, fixtureD3D9IndexStripStatus=0xc00000bb, fixtureD3D9ScissorStatus=0xc00000bb;
    let fixtureD3D9ViewportStatus=0xc00000bb;
    let fixtureD3D9Target=null, fixtureD3D9Busy=false, fixtureLastVertexToken=0x3fffffff, fixtureLastIndexToken=0x5fffffff;
    const fixtureD3D9Vertices=new Map(), fixtureD3D9Indices=new Map();
    const validVertexToken=value=>Number.isInteger(value) && value>=0x40000000 && value<0x60000000;
    const validIndexToken=value=>Number.isInteger(value) && value>=0x60000000 && value<=0x7fffffff;
    const checksBufferUpload=(buffers,previous,size)=>!previous ? buffers.size<8 : buffers.get(previous)===size;
    const checksIndexUpload=(previous,size,indexWidth)=>{
      if (!previous) return fixtureD3D9Indices.size<8;
      const record=fixtureD3D9Indices.get(previous);
      return record?.size===size && record.indexWidth===indexWidth;
    };
    const hasIndexedPair=(v,i)=>fixtureD3D9Vertices.has(v) && fixtureD3D9Indices.has(i);
    const matchesD3D9Target=(resource,hwnd,tid)=>fixtureD3D9Target?.resource===resource &&
      fixtureD3D9Target.hwnd===hwnd && fixtureD3D9Target.tid===tid;
    const testWineGdiMemory = data.testWineGdiMemory===true && !parent && isGraphicsProbeAmd64(file);
    const testVisibleChildWindows = data.testVisibleChildWindows===true && !parent && isGraphicsProbeAmd64(file);
    const testOwnerModal = data.testOwnerModal===true && !parent && isGraphicsProbeAmd64(file);
    const testDwmCaptionHit = data.testDwmCaptionHit===true && !parent && isGraphicsProbeAmd64(file);
    const upDownSha=testVisibleChildWindows && typeof data.testUpDownFixtureSha==='string' &&
      /^[0-9a-f]{64}$/.test(data.testUpDownFixtureSha) ? data.testUpDownFixtureSha : null;
    let upDownAtom=0;
    const upDownChildren=new Map();
    const editSha=testVisibleChildWindows && typeof data.testEditUser32FixtureSha==='string' &&
      /^[0-9a-f]{64}$/.test(data.testEditUser32FixtureSha) ? data.testEditUser32FixtureSha : null;
    let editAtom=0,modelessDialogAtom=0;
    const modelessDialogSha=testVisibleChildWindows && typeof data.testModelessDialogFixtureSha==='string' &&
      /^[0-9a-f]{64}$/.test(data.testModelessDialogFixtureSha) ? data.testModelessDialogFixtureSha : null;
    const testChildPositionFixture=!!editSha && data.testChildPositionFixture===true;
    const childPositions=testChildPositionFixture ? new Map() : null;
    function childPositionClick({hwnd,epoch,dx,dy,ux,uy}) {
      const child=childPositions?.get(hwnd);
      if (!child?.edit || child.epoch!==epoch || !server.liveThread(pid,endpoint.tid) ||
          ![dx,dy,ux,uy].every(n=>Number.isInteger(n) && n>=0 && n<4096)) return false;
      return !!server.childPositionFixtureClick(endpoint.tid,hwnd,editAtom,dx,dy,ux,uy);
    }
    const editKeys=new Map();
    function editTextKey(event) {
      if (!editSha || !editAtom || !endpoint.root || event.tid!==endpoint.tid ||
          !server.liveThread(pid,event.tid) || !Number.isInteger(event.vk) || event.vk<1 || event.vk>255 ||
          !Number.isInteger(event.scan) || event.scan<1 || event.scan>255 || (event.flags & ~3)) return false;
      const physical=(event.vk<<8)|event.scan,active=editKeys.get(physical);
      if (active) {
        if (event.flags&2) {
          editKeys.delete(physical);
          if (active.source===event.hwnd)
            server.editTextPacket(event.tid,event.hwnd,editAtom,active.value,1,active.target);
        }
        return true;
      }
      const value=event.editCharacter;
      if (event.flags&2 || !Number.isInteger(value) || value<0x20 || value>0xfffd ||
          (value>=0x7f && value<=0x9f) || (value>=0xd800 && value<=0xdfff) || editKeys.size>=16)
        return false;
      const target=server.editTextPacket(event.tid,event.hwnd,editAtom,value,0,0);
      if (!target) return false;
      editKeys.set(physical,{value,target,source:event.hwnd});
      return true;
    }


    const fixtureRenderTargets = testGraphicsTransfer ? new Set() : null;
    // Only this process's broker publishes a live render target. Keep the
    // slot out of guest memory and revoke it before releasing the resource.
    const drawTarget = runtimeD3D11 ? new Int32Array(new SharedArrayBuffer(4)) : undefined;
    let drawQueue;
    const sampledTextures = runtimeD3D11 ? new Map() : null;
    const volumes = runtimeD3D11 ? new Map() : null;
    const depthTargets = runtimeD3D11 ? new Map() : null;
    const fixtureReadbackTextures = testD3D11ReadbackFixture ? new Map() : null;
    const dxgiWindows=new Map(), pendingDxgiWindows=new Map();
    const directory = cwd ?? path.slice(0,path.lastIndexOf('\\')+1);
    const openFiles = new Map();
    // File and section handles use tags 01 and 10. Console handles belong
    // to the process, including all its worker threads.
    const consoleOutputs = new Map();
    let nextConsole = 0x40000003;
    function openConsole(channel,access) {
      if (nextConsole>=0x50000000) return 0;
      const handle=nextConsole;
      nextConsole+=4;
      consoleOutputs.set(handle,{channel,access});
      return handle;
    }
    const openLibraries = new Map();
    const dllDirectories = new Map();
    let nextDirectoryCookie = 1, defaultSearchFlags = 0;
    const appDirectory = path.slice(0,path.lastIndexOf('\\')+1);
    async function resolveLibrary({ name, importerPath, i386, deferSystem, cwd, searchFlags, alteredPath, warpInfo },disabled) {
      const flags=searchFlags || defaultSearchFlags;
      const current=cwd === undefined ? directory : windowsPath(cwd);
      const legacyDllDirectory=endpoint.dllDirectory;
      const explicit = /[\\/:]/.test(name);
      if (i386 && explicit) name=wow64FilePath(windowsPath(name,current),disabled);
      const system = systemDllDirectory;
      // A helper launched by a packaged executable uses the same System32
      // providers. It does not acquire the package's activation identity.
      const providers = !i386 && systemDllPaths;
      const key = libraryKey(name, i386, systemDllPaths);
      // System WinTrust delay-loads private Crypt32 entry points. Resolve
      // its paired guest DLL directly, without searching the application
      // directory or changing the provider for ordinary Crypt32 imports.
      if (providers && key==='crypt32.dll' && importerPath?.toLowerCase()===system+'wintrust.dll') {
        const image=await readFile(system+key);
        if (image) return { path: system+key, image };
      }
      let bundled = libraries[(i386 ? 'i386-' : '') + key];
      const deferredKey=runtimeD3D11 && key==='d3d12.dll' ? 'd3d11/d3d12.dll' : key;
      if (!bundled && !i386 && !/[\\/:]/.test(key) && deferredAssets.has(deferredKey)) {
        let asset=deferredAssets.get(deferredKey);
        if (!asset) {
          asset=fetch(deferredKey)
            .then(async response => response.ok ? new Uint8Array(await response.arrayBuffer()) : undefined)
            .catch(() => undefined);
          deferredAssets.set(deferredKey,asset);
        }
        bundled=await asset;
      }
      if (bundled && !filesystemFirst.has(key)) return { path: providers ? system + key : name, image: bundled, bundled:true };
      async function* candidates() {
        if (explicit) {
          yield windowsPath(name, current);
          return;
        }
        if (!flags && data.hostDllSearch) {
          const request = { name, executablePath: path, importerPath };
          const paths = await requestHost({ kind: 'dllCandidates', request });
          for (const candidate of paths) yield windowsPath(candidate);
        }
        for (const dir of searchDirectories(flags,alteredPath,appDirectory,dllDirectories,legacyDllDirectory,current,i386 && !disabled))
          yield windowsPath(name,dir);
      }
      const visited = new Set();
      // The same system path can also be returned by the host or be the cwd.
      if (i386 && deferSystem && !explicit && !filesystemFirst.has(key))
        visited.add((disabled ? system : 'c:\\windows\\syswow64\\')+key);
      for await (const raw of candidates()) {
        const candidate=i386 && !explicit ? wow64FilePath(raw,disabled) : raw;
        const key = candidate.toLowerCase();
        if (visited.has(key)) continue;
        visited.add(key);
        const image = await readFile(candidate);
        if (!image) continue;
        if (warpInfo) {
          const version=await systemWarpVersion(system,key,image,readFile);
          if (version) new BigUint64Array(warpInfo)[0]=version;
        }
        return { path: candidate, image };
      }
      if (bundled) return { path: name, image: bundled, bundled:true };
    }
    let nextHandle = 0x40000001;
    // Wine's token allocator starts at 1000. A desktop broker owns one
    // namespace shared by every guest thread and child process.
    let previousLuid = 1000n;
    pollTimeouts();
    if (path.length>32767) {
      if (parent) return respond(parent,0xc0000106);
      throw Error('Guest executable path exceeds the process image limit');
    }
    const processName=new Uint16Array(server.memory.buffer,server.processImageNameBuffer(),path.length);
    for (let i=0;i<path.length;i++) processName[i]=path.charCodeAt(i);
    const inherit=!!(parent && childLaunch?.inherit);
    const handles=inherit ? childLaunch.handles : [];
    if (handles.length) {
      const address=server.inheritBuffer(handles.length)>>>0;
      if (!address) return respond(parent,0xc0000017);
      // Growing the server's staging area can detach the previous memory buffer.
      new Uint32Array(server.memory.buffer,address,handles.length).set(handles);
    }
    const status = server.create(parent?.tid ?? 0,wow64 ? 0x014c : 0x8664,path.length*2,
      inherit,handles.length,!!childLaunch?.breakaway,childLaunch?.job ?? 0,imageSubsystem(file));
    if (status) {
      if (parent) respond(parent, status);
      else throw Error('Could not allocate root process');
      return;
    }
    const [ph, th, pid, tid, info] = values(5);
    if (parent) {
      const pty=pipes.inherit(parent.owner.pid,pid,childLaunch,consoles);
      if (pty && consoles.connect(pty,pid,tid,path,cwd)) {
        // The pseudo-console attribute supplies standard handles, even
        // with bInheritHandles=FALSE. Each can be closed independently.
        childLaunch.std=[1,2,2].map(channel=>openConsole(channel,0xc0000000));
      }
    }
    const endpoint = {pid, tid, openLibraries, fileOwner:++nextFileOwner, root:!parent, packaged:!!packageData, workers:new Map(),
      noChildProcesses:!!childLaunch?.noChildProcesses,
      audioUpdates:runtimeD3D9 && data.openALChannels ? createOpenALUpdates(undefined,!!data.tracePulmu).words : undefined,
      networkState:new Int32Array(new SharedArrayBuffer((1+5*256)*4)),
      inputSequence:new Int32Array(new SharedArrayBuffer(4)),dllDirectory:parent?.owner.dllDirectory};
    if (upDownSha) endpoint.upDownClick=event=>{
      if (!upDownChildren.has(event.hwnd) || !server.liveThread(pid,tid) ||
          ![event.dx,event.dy,event.ux,event.uy].every(n=>Number.isInteger(n) && n>=0 && n<=4095))
        return false;
      return server.upDownFixtureClick(tid,event.hwnd,upDownAtom,event.dx,event.dy,event.ux,event.uy);
    };
    if (editSha) endpoint.editTextKey=editTextKey;
    if (testChildPositionFixture) endpoint.childPositionClick=childPositionClick;
    endpoint.sectionTable=createGuestSectionTable(nativeSectionActivity);
    endpoint.sections=endpoint.sectionTable.handles;
    endpoint.nextRemoteSection=0x50000002;
    if (inherit) {
      const allow=new Set(handles);
      childLaunch.sections=[];
      for (const [handle,section] of parent.owner.sections) {
        if (!(section.flags&1) || (allow.size && !allow.has(handle))) continue;
        endpoint.sectionTable.duplicate(handle,section,section.access,section.flags);
        childLaunch.sections.push([handle,section.flags]);
      }
    }
    endpoints.set(pid,endpoint);
    postMessage({kind:'processStarted',pid,path});
    if (parent) {
      wait(parent, server.waitStartup(parent.tid, info), waitStatus => {
        if (!server.liveThread(parent.owner.pid,parent.tid)) return;
        const status = server.collectStartup(parent.tid,info,ph,th) || waitStatus;
        respond(parent,status,status ? [] : [ph,th,pid,tid]);
      });
    }
    const images=new Map(), classAtoms=new Map(), classIcons=new Map(), classCursors=new Map();
    function launch(tid, thread) {
      let wow64Disabled=false;
      const filePath=path=>wow64 ? wow64FilePath(path,wow64Disabled) : path;
      const scopedPath=raw=>filePath(scopedWorkspacePath(raw));
      const releaseIdle=!!thread && !thread.wow64 && !data.tracePulmu;
      let worker=createThreadWorker();
      // Only the suspended primary thread can receive an initial token.
      if (parent && !thread) {
        worker.initialToken=new SharedArrayBuffer(4+4096);
        worker.startupMemory=new SharedArrayBuffer(CHILD_MEMORY_HEADER+CHILD_MEMORY_CHUNK);
        worker.creator=parent.owner;
      }
      const sectionPermit=new Int32Array(new SharedArrayBuffer(4));
      const caller = {tid,owner:endpoint,sectionPermit,mailbox:new Int32Array(new SharedArrayBuffer(24+256+4))};
      // Each worker issues at most one synchronous call at a time. This
      // slot is separate from both guest memory and the reply mailbox.
      const drawSlot=runtimeD3D9 ? new SharedArrayBuffer(12+1904) : undefined;
      const readDraw=drawSlot && createDrawReader(drawSlot);
      const drawBurst=drawSlot && createDrawBurst();
      const keys=new Uint8Array(caller.mailbox.buffer,24,256);
      const keyStamp=new Int32Array(caller.mailbox.buffer,24+256,1);
      keyStamp[0]=Atomics.load(keyGeneration,0)-1;
      function snapshotKeys() {
        const ptr=server.inputKeyState(tid);
        if (!ptr) return false;
        const source=new Uint8Array(server.memory.buffer,ptr,256);
        for (let key=0;key<256;key++) keys[key]=source[key]&0x81;
        keyStamp[0]=Atomics.load(keyGeneration,0);
        return true;
      }
      // Shared by the synchronous draw slot and regular message transfers.
      async function transfer9(q) {
        if (!testD3D9Fixture) { respond(caller,0xc00000bb); return; }
        const {command,resource,hwnd,width,height,color,bytes}=q;
        if ((command===14 && !testD3D9Index32Fixture) || (command===15 && !testD3D9IndexStripFixture) ||
            (command===16 && !testD3D9ScissorFixture) || (command===17 && !testD3D9ViewportFixture)) {
          respond(caller,0xc00000bb); return;
        }
        const uint=(value,max)=>Number.isInteger(value) && value>=0 && value<=max;
        const packedBytes=length=>bytes instanceof Uint8Array && bytes.buffer instanceof ArrayBuffer &&
          !bytes.byteOffset && bytes.byteLength===length && bytes.buffer.byteLength===length;
        if (!uint(command,runtimeD3D9 ? 27 : 17) || command<1 || !uint(resource,0x3fffffff) ||
            !uint(hwnd,0xffffffff) || !hwnd || !uint(width,0x7fffffff) || !uint(height,0x7fffffff) ||
            !uint(color,0xffffffff) || (command===1 ? !!resource : !resource)) {
          respond(caller,0xc000000d); return;
        }
        if (command<=7) {
          const limit=runtimeD3D9 ? 4096 : 128;
          if (((command===1 || command===7) ? (!width || !height || width>limit || height>limit || width*height>8388608) : !!(width||height)) ||
              (command!==2 && color && (!runtimeD3D9 || (command!==1 && command!==7) || color>22 || (color&3)===3)) ||
              (command===3 ? !packedBytes(60) : bytes!==undefined)) {
            respond(caller,0xc000000d); return;
          }
        } else if (command<=10) {
          if (command===8 ? (width<60 || width>65536 || width%4 || (height && !validVertexToken(height)) ||
                  !!color || !packedBytes(width)) :
                (!validVertexToken(width) || bytes!==undefined || (command===10 ? !!(height||color) : height%4!==0))) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===14) {
          if (!width ? (height || color || bytes!==undefined) :
                (width<12 || width>65536 || width%4 || (height && !validIndexToken(height)) || color || !packedBytes(width))) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===15) {
          if (!width ? (height || color || bytes!==undefined) :
                (!validVertexToken(width) || !validIndexToken(height) || color || !packedBytes(24))) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===16 || command===17) {
          const expected=command===16 ? 20 : 16;
          if (height || color || (!width ? bytes!==undefined : width!==expected || !packedBytes(expected))) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===18) {
          if ((width&~0xff07) || !(width&6) || height>0xffffff || bytes!==undefined) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===27) {
          if (height || color || bytes!==undefined) { respond(caller,0xc000000d); return; }
        } else if (command===26) {
          if (!width || width>4096 || !height || height>4096 || bytes!==undefined ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==width*height*4) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===21 || command===25) {
          const valid=command===21 ? validFixedUpload : validFixedUpdate;
          if (!valid(width,height,color,bytes?.length) || !packedBytes(bytes.length)) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===22) {
          if (!width || height || color || bytes!==undefined) { respond(caller,0xc000000d); return; }
        } else if (command===24) {
          const w=color&65535,h=color>>>16;
          if (bytes!==undefined || (!width ? (height && height!==75) || color :
              (height!==21 && height!==22 && height!==75) || !w || !h || w>4096 || h>4096)) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===23) {
          if (width || height || color || (!packedBytes(1808) && !packedBytes(1904))) { respond(caller,0xc000000d); return; }
        } else if (command===20) {
          if (width>1 || height>0x5ab || color || bytes!==undefined) { respond(caller,0xc000000d); return; }
        } else if (command===19) {
          if (color || !validXyzDraw(width,height,bytes?.length) || !packedBytes(192+48*width)) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===11 ? (width<6 || width>65536 || width%2 || (height && !validIndexToken(height)) ||
              !!color || !packedBytes(width)) : command===12 ? (!validVertexToken(width) || !validIndexToken(height) ||
              !!color || !packedBytes(20)) : (!validIndexToken(width) || height || color || bytes!==undefined)) {
          respond(caller,0xc000000d); return;
        }
        if (command!==1 && !matchesD3D9Target(resource,hwnd,tid)) { respond(caller,0xc0000008); return; }
        if ((command===1 && fixtureD3D9Target) || fixtureD3D9Busy) { respond(caller,0xc000000d); return; }
        if (command!==6 && command!==10 && command!==13 && !ownsLiveWindow(pid,tid,hwnd)) { respond(caller,0xc0000008); return; }
        let vertexToken,indexToken,range,scissor,viewport;
        if (command===8) {
          if (!checksBufferUpload(fixtureD3D9Vertices,height,width)) { respond(caller,0xc0000008); return; }
          if (!height && fixtureLastVertexToken>=0x5fffffff) { respond(caller,0xc0000017); return; }
          vertexToken=height || ++fixtureLastVertexToken;
        } else if (command===9 || command===10) {
          const size=fixtureD3D9Vertices.get(width);
          if (size===undefined) { respond(caller,0xc0000008); return; }
          if (command===9 && (height>size-60 || color>Math.floor((size-height-60)/20))) {
            respond(caller,0xc000000d); return;
          }
        } else if (command===11 || (command===14 && width)) {
          if (command===14 && fixtureD3D9Index32Status) { respond(caller,fixtureD3D9Index32Status); return; }
          if (!checksIndexUpload(height,width,command===14 ? 4 : 2)) { respond(caller,0xc0000008); return; }
          if (!height && fixtureLastIndexToken>=0x7fffffff) { respond(caller,0xc0000017); return; }
          indexToken=height || ++fixtureLastIndexToken;
        } else if (command===12 || (command===15 && width)) {
          if (command===15 && fixtureD3D9IndexStripStatus) { respond(caller,fixtureD3D9IndexStripStatus); return; }
          if (!hasIndexedPair(width,height)) { respond(caller,0xc0000008); return; }
          const view=new DataView(bytes.buffer);
          const offset=view.getUint32(0,true), base=view.getInt32(4,true), min=view.getUint32(8,true),
            count=view.getUint32(12,true), start=view.getUint32(16,true);
          const vbSize=fixtureD3D9Vertices.get(width), index=fixtureD3D9Indices.get(height);
          const indexLimit=index.indexWidth===2 ? 0xffff : 0xffffffff, declaredStart=base+min;
          const primitives=command===15 ? view.getUint32(20,true) : 1;
          const elements=command===15 ? primitives+2 : 3;
          if (primitives<1 || primitives>16 || offset%4 || offset>vbSize-60 || offset+base*20<0 || min>indexLimit || count<1 || count>indexLimit+1-min ||
              declaredStart<0 || declaredStart+count>Math.floor((vbSize-offset)/20) ||
              start>Math.floor((index.size-elements*index.indexWidth)/index.indexWidth)) { respond(caller,0xc000000d); return; }
          range={offset,base,min,count,start,...(command===15 ? {primitives} : {})};
        } else if (command===16 && width) {
          if (fixtureD3D9ScissorStatus) { respond(caller,fixtureD3D9ScissorStatus); return; }
          const view=new DataView(bytes.buffer), enabled=view.getUint32(0,true);
          if (enabled>1) { respond(caller,0xc000000d); return; }
          scissor={enabled:!!enabled,left:view.getInt32(4,true),top:view.getInt32(8,true),
            right:view.getInt32(12,true),bottom:view.getInt32(16,true)};
        } else if (command===17 && width) {
          if (fixtureD3D9ViewportStatus) { respond(caller,fixtureD3D9ViewportStatus); return; }
          const view=new DataView(bytes.buffer);
          const x=view.getUint32(0,true), y=view.getUint32(4,true), w=view.getUint32(8,true), h=view.getUint32(12,true);
          const target=fixtureD3D9Target.renderTexture ?? fixtureD3D9Target;
          if (!w || !h || w>target.width-x || h>target.height-y) { respond(caller,0xc000000d); return; }
          viewport={x,y,width:w,height:h};
        } else if (command===13 && !fixtureD3D9Indices.has(width)) { respond(caller,0xc0000008); return; }
        let status;
        fixtureD3D9Busy=true;
        const started=data.tracePulmu && performance.now();
        try {
          const request={kind:'graphicsTestTransfer',legacy9:true,command,resource,hwnd,pid,tid,width,height,color,
            bytes:range || scissor || viewport ? undefined : bytes,vertexToken,indexToken,range,scissor,viewport};
          if (command===26) request.buffer=q.buffer;
          status=await (runtimeD3D9 ? renderD3D9(request) :
            requestHost(request,request.bytes ? [request.bytes.buffer] : []));
        } catch { status=0xc0000001; }
        finally { fixtureD3D9Busy=false; }
        if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker) {
          if (command===1 && uint(status,0x3fffffff) && status) {
            fixtureD3D9Target={resource:status,hwnd,tid,width,height};
            fixtureD3D9ViewportStatus=0xc00000bb;
            fixtureD3D9Index32Status=fixtureD3D9IndexStripStatus=fixtureD3D9ScissorStatus=0xc00000bb;
          }
          if (command===7 && uint(status,0x3fffffff) && status>resource) {
            if (autoPacing) stopPresenting(pid,tid);
            fixtureD3D9Target={resource:status,hwnd,tid,width,height};
            fixtureD3D9ViewportStatus=0xc00000bb;
            fixtureD3D9ScissorStatus=0xc00000bb;
            fixtureD3D9Vertices.clear(); fixtureD3D9Indices.clear();
          }
          if (frameClock && runtimeD3D9 && status===0) {
            if (autoPacing && (command===23 || command===19)) {
              fixtureD3D9Target.draws=(fixtureD3D9Target.draws??0)+1;
            }
            if (command===4) {
              presenting.set(pid,fixtureD3D9Target);
              paceFrame(!autoPacing || paceBusyFrames(fixtureD3D9Target,performance.now(),frameClock));
            }
          }
          if (command===6 && status===0) {
            stopPresenting(pid,tid);
            fixtureD3D9Target=null;
            fixtureD3D9Vertices.clear(); fixtureD3D9Indices.clear();
          }
          if (command===8 && status===vertexToken) fixtureD3D9Vertices.set(vertexToken,width);
          if (command===10 && status===0) fixtureD3D9Vertices.delete(width);
          if (command===21 && !status && height<=3)
            (fixtureD3D9Target.buffers??=new Map()).set(width,{kind:height,size:bytes.length});
          if (command===22 && !status) fixtureD3D9Target.buffers?.delete(width);
          if (command===24 && height!==75 && !status && fixtureD3D9Target?.resource===resource)
            fixtureD3D9Target.renderTexture=width ? {width:color&65535,height:color>>>16} : undefined;
          if (command===14 && !width)
            fixtureD3D9Index32Status=status===0 || status===0xc0000008 ? status : 0xc00000bb;
          if (command===15 && !width)
            fixtureD3D9IndexStripStatus=status===0 || status===0xc0000008 ? status : 0xc00000bb;
          if (command===16 && !width)
            fixtureD3D9ScissorStatus=status===0 || status===0xc0000008 ? status : 0xc00000bb;
          if (command===17 && !width)
            fixtureD3D9ViewportStatus=status===0 || status===0xc0000008 ? status : 0xc00000bb;
          if ((command===11 || (command===14 && width)) && status===indexToken)
            fixtureD3D9Indices.set(indexToken,{size:width,indexWidth:command===14 ? 4 : 2});
          if (command===13 && status===0) fixtureD3D9Indices.delete(width);
          // D3D9 returns only status to the guest. The spare reply
          // word is zero if validation failed before renderer entry.
          respond(caller,Number.isInteger(status) ? status : 0xc0000001,
            data.tracePulmu ? [1+Math.round(1000*(performance.now()-started))] : undefined);
        }
      }
      function receive({data:msg,currentTarget}) {
        if (currentTarget!==worker || endpoints.get(pid) !== endpoint || endpoint.workers.get(tid) !== worker) return;
        if (typeof msg==='number' && objectOperation(msg))
          return objectRequest(caller,msg,caller.mailbox[2]>>>0,caller.mailbox[3]>>>0);
        if (msg.kind==='request' && objectOperation(msg.message.op)) {
          const {op,handle,timeout}=msg.message;
          return objectRequest(caller,op,handle,timeout);
        }
        if (msg==='d3d9Draw') {
          if (!readDraw) return respond(caller,0xc00000bb);
          return drawBurst.run(()=>{
            const draw=readDraw(fixtureD3D9Busy);
            if (!draw) return respond(caller,0xc000000d);
            if (!server.liveThread(pid,tid)) return respond(caller,0xc000004b);
            pollTimeouts();
            return transfer9(draw);
          });
        }
        return handleMessage(msg);
      }
      async function handleMessage(msg) {
        if (releaseIdle && msg.kind==='releaseWorker') {
          pages.close(worker);
          baseline.close(worker);
          releaseThreadWorker(caller,worker,status=>{
            if (endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
            try {
              worker=createThreadWorker(worker);
              start({kind:msg.waitKind,status});
            } catch (error) { finish(endpoint,0xc0000142,String(error)); }
          });
          return;
        }
        if (drawQueue) {
          // Flush before publishing pixels, touching resource lifetime,
          // or accepting a successful exit. No guest memory is pinned.
          const q=msg.message;
          if (msg.kind==='exit' || msg.kind==='threadDone' ||
              q?.op===RPC_PROCESS_TERMINATE || q?.op===RPC_THREAD_EXIT ||
              q?.op==='graphicsTestReadback' || q?.op==='graphicsTestDxgiWindow' ||
              (q?.op==='videoCodec' && (q.command===9 || q.command===10)) ||
              (q?.op==='graphicsTestTransfer' && (q.legacy9 || ![29,30,31].includes(q.command))) ||
              (q?.op==='windowRequest' && (q.command===GUI_BEGIN_WINDOW_DESTROY || q.command===GUI_RELEASE_WINDOW))) {
            if (!await drawQueue.drain() || endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
          }
        }
        if (msg.kind==='pulmuStats' && msg.hostWaits) objectTimings?.attach(caller,msg.hostWaits);
        if (msg.kind === 'pulmuStats') {
          tracePool?.({...msg,tid,pid});
          return;
        }
        if (msg.kind === 'pulmuBaseline') {
          baseline.handle(worker,msg,pages,endpoint);
          return;
        }
        if (msg.kind === 'pulmuPageImage') {
          if (msg.handle===undefined) void pages.map(endpoint,msg,file,pageProfile(file));
          else {
            const entry=openLibraries.get(msg.handle);
            if (entry?.image && entry.captured===entry.size && entry.size===entry.image.length)
              void pages.map(endpoint,msg,entry.image,pageProfile(entry.image));
          }
          return;
        }
        if (msg.kind === 'pulmuPage') {
          pages.handle(worker,msg,endpoint);
          return;
        }
        if (msg.kind === 'spawnThread') {
          if (!server.liveThread(pid,msg.thread.tid)) return;
          try { launch(msg.thread.tid,msg.thread); }
          catch (error) { finish(endpoint,0xc0000142,String(error)); }
          return;
        }
        if (msg.kind==='openALConnect') {
          if (!data.openALChannels || worker.openAL || !server.liveThread(pid,tid)) {
            msg.port.close();
            Atomics.store(msg.status,0,-2);
            Atomics.notify(msg.status,0);
            return;
          }
          worker.openAL=true;
          postMessage({kind:msg.kind,pid,tid,port:msg.port,status:msg.status,queue:endpoint.audioUpdates},[msg.port]);
          return;
        }
        if (msg.kind === 'audio') postMessage({...msg,pid},msg.bytes ? [msg.bytes.buffer] : []);
        if (msg.kind === 'menuState') postMessage({...msg,pid});
        if (msg.kind === 'dialogControl') postMessage(msg);
        if (msg.kind === 'surfaceFrame') postMessage({...msg,pid,tid},[msg.pixels.buffer]);
        if (msg.kind === 'threadDone') {
          retainThreadTime(tid,worker);
          if (worker.openAL) postMessage({kind:'openALDisconnect',pid,tid});
          shellWatches?.release(pid,tid);
          if (data.hostFilePicker) postMessage({kind:'fileDialogThreadClosed',pid,tid});
          if (data.registryProvider) postMessage({kind:'registryThreadClosed',pid,tid});
          cancelMouseTrack(tid);
          if (pointerWindow?.tid===tid) pointerWindow=undefined;
          activeCursors.delete(tid);
          cursorShowCounts.delete(tid);
          textServices.delete(tid);
          stopPresenting(pid,tid);
          if (runtimeD3D9 && fixtureD3D9Target?.tid===tid) {
            fixtureD3D9Target=null;
            fixtureD3D9Vertices.clear(); fixtureD3D9Indices.clear();
          }
          renderer9?.release(pid,tid);
          leases.release(endpoint,tid);
          pages.close(worker);
          baseline.close(worker);
          endpoint.workers.delete(tid);
        }
        if (msg.kind === 'output') postMessage(msg);
        if (msg.kind === 'exit') finish(endpoint, msg.code, msg.error);
        if (msg.kind !== 'request') return;
        const q = msg.message;
        // A peer can terminate the process while this thread is still
        // finishing a bounded CPU slice. Always release an existing lease.
        if (q.op==='sectionEnd') return leases.end(caller,q.writes);
        if (!server.liveThread(endpoint.pid,caller.tid)) { respond(caller,0xc000004b); return; }
        pollTimeouts();
        if (q.op==='sectionBegin') return leases.begin(caller);
        if (q.op===RPC_PROCESS_TERMINATE || q.op===RPC_THREAD_EXIT ||
            (q.op==='windowRequest' && (q.command===GUI_BEGIN_WINDOW_DESTROY || q.command===GUI_RELEASE_WINDOW)) ||
            (q.op==='windowProcedure' && q.action===WINDOW_PROCEDURE_SWAP))
          Atomics.add(windowGeneration,0,1);
        if (q.op==='applicationRestart') {
          if (q.action===APPLICATION_RESTART_SET) {
            if (typeof q.command!=='string' || q.command.length>APPLICATION_RESTART_COMMAND_LIMIT ||
                !Number.isInteger(q.flags) || (q.flags&~15)) return respond(caller,0x80070057);
            endpoint.restartSettings={command:q.command,flags:q.flags};
            return respond(caller,0);
          }
          if (q.action===APPLICATION_RESTART_REMOVE) {
            delete endpoint.restartSettings;
            return respond(caller,0);
          }
          if (q.action!==APPLICATION_RESTART_QUERY || !(q.buffer instanceof SharedArrayBuffer) ||
              q.buffer.byteLength!==APPLICATION_RESTART_REPLY_BYTES) return respond(caller,0x80070057);
          let target=endpoint;
          if (q.handle!==0xffffffff) {
            const status=server.call(tid,RPC_PROCESS_VM_READ_ID,q.handle,0);
            if (status) return respond(caller,(status>>>0)===0xc0000022 ? 0x80070005 : 0x80070006);
            target=endpoints.get(values()[0]);
          }
          const settings=target?.restartSettings;
          if (!settings) return respond(caller,0x80070490);
          const result=new DataView(q.buffer);
          result.setUint32(0,settings.flags,true);
          result.setUint32(4,settings.command.length+1,true);
          for (let i=0;i<settings.command.length;i++) result.setUint16(8+i*2,settings.command.charCodeAt(i),true);
          result.setUint16(8+settings.command.length*2,0,true);
          return respond(caller,0);
        }
        if (q.op==='dataProtection') {
          let status;
          try {
            if (q.memory) {
              endpoint.memoryProtection??=new GuestMemoryProtection();
              status=await endpoint.memoryProtection.protect(q);
            } else status=await protectGuestData(data.dataProtectionKey,q);
          }
          catch { status=31; }
          finally { q.input?.fill(0); q.entropy?.fill(0); }
          // Audit the operation and its outcome, never its payload or entropy.
          if (q.audit) console.info('Guest data protection',pid,q.decrypt ? 'unprotect' : 'protect',status);
          if (server.liveThread(pid,tid)) respond(caller,status);
          return;
        }
        if (q.op==='wow64FsRedirection') {
          if (!wow64) return respond(caller,1);
          const previous=wow64Disabled;
          wow64Disabled=!!q.disabled;
          return respond(caller,0,[+previous]);
        }
        if (q.op==='dllDirectory') {
          if (q.cookie) return respond(caller,dllDirectories.delete(q.cookie) ? 0 : 87);
          let absolute;
          try { absolute=windowsPath(q.path); }
          catch { return respond(caller,87); }
          if (nextDirectoryCookie>0xffffffff) return respond(caller,8);
          const cookie=nextDirectoryCookie++;
          dllDirectories.set(cookie,absolute);
          return respond(caller,0,[cookie]);
        }
        if (q.op==='setDefaultDllDirectories') {
          if (!q.flags || (q.flags&~0x1e00)) return respond(caller,87);
          defaultSearchFlags=q.flags;
          return respond(caller,0);
        }
        if (q.op==='getDllDirectory') {
          const path=endpoint.dllDirectory ?? '';
          if (q.output.length>path.length) {
            for (let i=0;i<path.length;i++) q.output[i]=path.charCodeAt(i);
            q.output[path.length]=0;
          } else if (q.output.length) q.output[0]=0;
          return respond(caller,0,[path.length+1]);
        }
        if (q.op==='setDllDirectory') {
          if (q.path!==null) {
            if (typeof q.path!=='string' || q.path.length>=32767) return respond(caller,87);
            if (q.path) {
              try { windowsPath(q.path,directory); }
              catch { return respond(caller,87); }
            }
          }
          endpoint.dllDirectory=q.path ?? undefined;
          return respond(caller,0);
        }
        if (q.op==='openAL') {
          const {command,context,object,param,option,bytes,reply}=q;
          const error=await requestHost({kind:'openAL',pid,command,context,object,param,option,bytes,reply},
            bytes ? [bytes.buffer] : []);
          return respond(caller,error);
        }
        if (q.op==='libraryCapture') {
          if (!Number.isSafeInteger(q.total) || q.total<=0 || q.total>0xffffffff ||
              !(q.part instanceof Uint8Array) || !q.part.length ||
              !Number.isSafeInteger(q.offset) || q.offset<0 || q.offset+q.part.length>q.total)
            return respond(caller,87);
          const entry=q.id ? openLibraries.get(q.id) : beginImageCapture(endpoints,q.total);
          if (entry?.captured!==q.offset || entry.size!==q.total) return respond(caller,87);
          try { appendImagePart(entry,q.part); }
          catch { return respond(caller,8); }
          let id=q.id;
          if (!id) {
            id=nextHandle;
            nextHandle+=4;
            openLibraries.set(id,entry);
          }
          respond(caller,0,[id]);
          return;
        }
        if (q.op==='libraryHeader') {
          const entry=openLibraries.get(q.handle);
          if (!entry?.size || entry.captured!==entry.size) return respond(caller,6);
          const {image}=entry;
          const pe=new DataView(image.buffer,image.byteOffset,image.byteLength);
          const opt=image.length<64 ? image.length : pe.getUint32(60,true)+24;
          const headers=opt+64<=image.length ? pe.getUint32(opt+60,true) : 0;
          return respond(caller,0,[headers]);
        }
        if(q.op === 'libraryOpen') {
          try {
            const library = await resolveLibrary(q,wow64Disabled);
            if (!library) { respond(caller, 2); return; }
            const pathBuffer = new Uint16Array(q.pathBuffer);
            // Deferred providers fetched in this worker have no shared object
            // identity in the process. Preserve their origin across copies.
            let image=library.image,imageFlags=library.bundled ? 16 : 0;
            // Explicit initial AMD64 grants cover only exact selected DLL
            // bytes. The loader separately attests the executable callback.
            const libraryName=library.path.split(/[\\/]/).at(-1).toLowerCase();
            const requested=q.name.toLowerCase();
            const expected=requested===libraryName && (libraryName==='comctl32.dll' ? upDownSha :
              libraryName==='user32.dll' ? editSha || modelessDialogSha : null);
            const d3dx=runtimeD3D9 && q.i386 && requested===libraryName &&
              !filesystemFirst.has(requested) && image.length<=3*1024*1024 &&
              globalThis.crypto?.subtle && d3dxSurfaceDigests.get(requested);
            if (d3dx || (expected && !q.i386 && image.length<=2*1024*1024 && isGraphicsProbeAmd64(image))) {
              image=image.slice();
              // Web Crypto requires non-shared input even for read-only data.
              const source=image.buffer instanceof SharedArrayBuffer ? image.slice() : image;
              const digest=new Uint8Array(await crypto.subtle.digest('SHA-256',source));
              const actual=Array.from(digest,b=>b.toString(16).padStart(2,'0')).join('');
              if (d3dx && actual===d3dx) imageFlags|=8;
              if (libraryName==='comctl32.dll' && actual===upDownSha) imageFlags|=1;
              if (libraryName==='user32.dll' && actual===editSha) imageFlags|=2;
              if (libraryName==='user32.dll' && actual===modelessDialogSha) imageFlags|=4;
            }
            if (!server.liveThread(pid,tid)) return;
            if (library.path.length >= pathBuffer.length || image.length > 0xffffffff) {
              respond(caller, 87);
              return;
            }
            for (let i = 0; i < library.path.length; ++i)
              pathBuffer[i] = library.path.charCodeAt(i);
            // The normal search and any fixture verification have completed.
            // Only the exact bundle object can reuse the worker's local image.
            if (q.bundled && libraries[q.bundled]===image) {
              respond(caller,0,[0,image.length,library.path.length,imageFlags|0x40000]);
              return;
            }
            let snapshot;
            if (q.inline instanceof SharedArrayBuffer) {
              if (image.length<=q.inline.byteLength) {
                new Uint8Array(q.inline).set(image);
                respond(caller,0,[0,image.length,library.path.length,imageFlags|0x10000]);
                return;
              }
              imageFlags|=0x20000;
              // Snapshot the entire header for the worker's validation. A PE
              // with a larger header still uses the normal full-file path.
              if (q.sections && q.inline.byteLength>=64) {
                const pe=new DataView(image.buffer,image.byteOffset,image.byteLength);
                const opt=pe.getUint32(60,true)+24;
                if (opt+112<=q.inline.byteLength && pe.getUint32(opt+60,true)<=q.inline.byteLength) {
                  if (q.paging) {
                    snapshot=beginImageCapture(endpoints,image.length);
                    appendImagePart(snapshot,image);
                    image=snapshot.image;
                    imageFlags|=0x100000;
                  }
                  new Uint8Array(q.inline).set(image.subarray(0,q.inline.byteLength));
                  imageFlags|=0x80000;
                }
              }
            }
            const handle = nextHandle;
            nextHandle += 4;
            openLibraries.set(handle,snapshot ?? {image,refs:1});
            respond(caller,0,[handle,image.length,library.path.length,imageFlags]);
          } catch (error) {
            // Report adapter and hook errors instead of silently taking a
            // different package's DLL; always release the waiting guest.
            console.error('Could not resolve DLL', q.name, error);
            respond(caller, 5);
          }
          return;
        }
        if (q.op==='libraryRead' || q.op==='libraryPage' || q.op==='libraryPin' || q.op==='libraryClose') {
          // No filesystem access, callbacks or guest waits are permitted
          // here. A mapping writer or a page-in reader may own the lease.
          const entry=openLibraries.get(q.handle);
          if (!entry) return respond(caller,6);
          const {image}=entry;
          if (q.op==='libraryPin') {
            ++entry.refs;
            respond(caller,0);
          } else if (q.op==='libraryClose') {
            if (!--entry.refs) {
              openLibraries.delete(q.handle);
              pages.unmap(endpoint,q.handle);
            }
            respond(caller, 0);
          } else {
            if (!Number.isSafeInteger(q.offset) || !Number.isSafeInteger(q.count) || q.offset<0 ||
                q.count<0 || q.offset+q.count>image.length) return respond(caller,87);
            const part = image.subarray(q.offset, q.offset + q.count);
            const target=q.target ?? new Uint8Array(q.buffer);
            if (!(target instanceof Uint8Array) || !(target.buffer instanceof SharedArrayBuffer) ||
                part.length!==q.count || target.byteLength<part.length) return respond(caller,87);
            target.set(part);
            respond(caller, 0, [part.length]);
          }
          return;
        }
        if (q.op==='directoryReadCancel') {
          const status=directoryReads?.cancel(pid,tid,q.handle,q.address,q.own) ?? 1168;
          return respond(caller,status);
        }
        if (q.op==='directoryRead') {
          if (!directoryReads || !data.hostFiles) return respond(caller,50);
          // Resolve and authorize the directory through the handle grant.
          // The process never supplies a path or a host-side watch token.
          const info=await requestHost({kind:'fileOperation',fileOwner:endpoint.fileOwner,request:{op:'fileWatchInfo',handle:q.handle}});
          if (endpoints.get(pid)!==endpoint || !server.liveThread(pid,tid)) return;
          if (info.status || !info.directory || !diskCompletions.has(pid,q.handle))
            return respond(caller,info.status || 6);
          const status=await directoryReads.read(pid,tid,q,info.directory);
          if (server.liveThread(pid,tid)) respond(caller,status);
          else directoryReads.cancel(pid,tid,q.handle,q.io.address,true);
          return;
        }
        if (q.op==='directoryChangeOpen' || q.op==='directoryChangeNext') {
          if (!directoryChanges) return respond(caller,q.op==='directoryChangeOpen' ? 50 : 6);
          if (!Number.isInteger(q.handle) || q.handle<=0 || q.handle>0xffffffff) return respond(caller,6);
          if (q.op==='directoryChangeNext') return respond(caller,directoryChanges.next(pid,q.handle));
          let path;
          try { path=filePath(fileOperationPath(q.path).path); }
          catch (error) { return respond(caller,error instanceof FilePathError ? error.code : 87); }
          const status=await directoryChanges.open(pid,q.handle,path,q.filter,q.recursive);
          if (server.liveThread(pid,tid)) respond(caller,status);
          else directoryChanges.close(pid,q.handle);
          return;
        }
        if(q.op==='shellWatchOpen' || q.op==='shellWatchReady' || q.op==='shellWatchClose' || q.op==='shellWatchRead') {
          if (!shellWatches) return respond(caller,50);
          if (q.op==='shellWatchOpen') {
            try {
              const result=shellWatches.open({pid,tid,hwnd:q.hwnd},{
                path:scopedPath(q.path),message:q.message,mask:q.mask,recursive:q.recursive});
              respond(caller,result.status,result.id ? [result.id] : []);
            } catch {respond(caller,87);}
          } else if (q.op==='shellWatchReady') {
            const status=await shellWatches.ready(pid,q.id);
            if (server.liveThread(pid,tid)) respond(caller,status);
          } else if (q.op==='shellWatchClose') {
            respond(caller,shellWatches.unsubscribe(pid,tid,q.id));
          } else if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==1056) {
            respond(caller,87);
          } else {
            const event=shellWatches.read(pid,tid,q.id);
            if (!event) return respond(caller,6);
            const view=new DataView(q.buffer);
            view.setUint32(4,event.watch,true);
            view.setUint32(8,event.event,true);
            view.setUint32(12,event.folder?1:0,true);
            for (let p=0;p<event.paths.length;++p)
              for (let i=0;i<event.paths[p].length;++i) view.setUint16(16+p*520+i*2,event.paths[p].charCodeAt(i),true);
            respond(caller,0);
          }
          return;
        }
        if(q.op==='dxgiAdapterKind') {
          dxgiAdapterKind ??= Promise.resolve().then(async () => {
            const adapter = await navigator.gpu?.requestAdapter();
            return adapter ? (adapter.info?.isFallbackAdapter ? 2 : 1) : 0;
          }).catch(() => 0);
          const kind = await dxgiAdapterKind;
          if (server.liveThread(pid,tid)) respond(caller,0,[kind]);
          return;
        }
        if(q.op==='messageBox' || q.op==='taskDialog') {
          if (q.owner && !ownsLiveWindow(pid,tid,q.owner)) return respond(caller,0);
          try {
            const task=q.op==='taskDialog' && {choices:q.choices,defaultIndex:q.defaultIndex,cancel:q.cancel,
              width:q.width,rtl:q.rtl,relative:q.relative,instruction:q.instruction,
              verification:q.verification,checked:q.checked};
            const reply=await requestHost({kind:'messageBox',pid,tid,owner:q.owner,
              title:q.title,text:q.text,type:q.type,task});
            respond(caller,reply?.result ?? 0,[reply?.checked ? 1 : 0]);
          } catch { respond(caller,0); }
          return;
        }
        if (q.op==='networkOperation') {
          const local=loopback.request(endpoint,q);
          if (local) return respond(caller,local.status,local.values);
          if (!data.networkProvider || typeof q.action!=="string" || q.action.startsWith("local"))
            return respond(caller,10050);
          try {
            const reply=await requestHost({kind:'networkOperation',pid,state:endpoint.networkState,request:q},
              q.bytes ? [q.bytes.buffer] : []);
            if (server.liveThread(pid,tid)) respond(caller,reply.status,reply.values);
          } catch {
            if (server.liveThread(pid,tid)) respond(caller,10050);
          }
          return;
        }
        if(q.op==='fileDialogPick') {
          if (!data.hostFilePicker) return respond(caller,0x80004001);
          if (q.query===true) return respond(caller,0);
          const multiple=q.picker?.mode==='open' && !!(q.picker.options&0x200);
          const action=q.dialog?.action ?? 0;
          if (!(q.output instanceof SharedArrayBuffer) || action>6 ||
              (multiple ? !q.output.growable || q.output.byteLength : q.output.byteLength!==520))
            return respond(caller,0x80070057);
          const pending=caller.pickerResult;
          delete caller.pickerResult;
          const live=action>=2 || (action===1 && pending?.live);
          const fail=status=>{
            if (live) postMessage({kind:'fileDialogAbort',pid,tid,session:q.dialog.id});
            respond(caller,status);
          };
          let result;
          try {
            if (action===1) {
              if (!pending || pending.id!==q.dialog.id || !multiple) return fail(0x80070057);
              result=pending.result;
            } else {
              const session=live ? q.dialog.id : undefined;
              const response=["default","accept","refuse","close"][action-3];
              result=await requestHost({kind:'fileDialogPick',pid,tid,session,response,request:q.picker});
            }
          } catch { if (server.liveThread(pid,tid)) fail(0x80004005); return; }
          if (!server.liveThread(pid,tid)) return;
          if (result?.kind==='cancel') return respond(caller,0x800704c7);
          try {
            // Keep an independent copy for a size retry while the provider
            // is waiting for the original decision.
            const packet=result;
            let event=0;
            if (live && result?.kind==='event') {
              const e=result.event;
              event=["typeChange","folderChanging","folderChange","selectionChange","overwrite","fileOk"].indexOf(e.type)+1;
              if (!event) return fail(0x80070057);
              if (event===6) result=e.selection;
              else if (event===4) {
                if (!Array.isArray(e.paths)) return fail(0x80070057);
                result={kind:"selected",path:e.paths[0],additionalPaths:e.paths.slice(1)};
              } else result={kind:"selected",path:e.path,filterIndex:e.filterIndex};
            }
            if (result?.kind!=='selected') return fail(0x80004005);
            const empty=event===1 || (event===4 && result.path===undefined);
            let path=empty ? "" : scopedWorkspacePath(result.path);
            const other=result.additionalPaths ?? [];
            if (!Array.isArray(other) || ((!multiple || empty) && other.length)) return fail(0x80070057);
            if (multiple) {
              if (path.endsWith('\\') && (!q.dialog || other.length)) return fail(0x80070057);
              if (other.length) {
                const prefix=path.slice(0,path.lastIndexOf('\\')+1);
                const names=[path.slice(prefix.length)];
                for (const raw of other) {
                  const file=scopedWorkspacePath(raw), offset=file.lastIndexOf('\\')+1;
                  if (offset===file.length || file.slice(0,offset).toLowerCase()!==prefix.toLowerCase())
                    return fail(0x80070057);
                  names.push(file.slice(offset));
                }
                // OPENFILENAME returns a directory and leaf names. The COM
                // dialog receives full paths for both selections and results.
                path=q.dialog ? names.map(name=>prefix+name).join('\0') :
                  (prefix.length===3 ? prefix : prefix.slice(0,-1))+'\0'+names.join('\0');
              }
              if (!q.dialog) path+='\0';
              if (2*(path.length+1)>q.output.maxByteLength) {
                if (q.dialog && action!==1) caller.pickerResult={id:q.dialog.id,result:packet,live};
                return respond(caller,0x8007007a,[path.length+1]);
              }
              q.output.grow(2*(path.length+1));
            }
            const out=new Uint16Array(q.output);
            if ((!empty && !path.length) || path.length>=out.length) return fail(0x80070057);
            const index=result.filterIndex ?? q.picker.filterIndex;
            if (!Number.isInteger(index) || index<(q.picker.filters.length ? 1 : 0) ||
                index>q.picker.filters.length) return fail(0x80070057);
            for (let i=0;i<path.length;i++) out[i]=path.charCodeAt(i);
            out[path.length]=0;
            const flags=(result.overwriteConfirmed===true ? 1 : 0)|(result.writable===true ? 2 : 0);
            respond(caller,0,[path.length,flags,index,event]);
          } catch { fail(0x80070057); }
          return;
        }
        if(q.op==='guestPrint') {
          if (!data.hostPrinter) return respond(caller,1801);
          try {
            const reply=await requestHost({kind:'guestPrint',pid,request:q},q.bytes ? [q.bytes.buffer] : []);
            if (server.liveThread(pid,tid)) {
              if (!reply.status && reply.profile && q.buffer instanceof SharedArrayBuffer && q.buffer.byteLength===104)
                new Uint8Array(q.buffer).set(reply.profile);
              respond(caller,reply.status);
            }
          } catch {
            if (server.liveThread(pid,tid)) respond(caller,29);
          }
          return;
        }
        if(q.op==='fileAttributes') {
          let attributes;
          try {
            // A trailing separator is significant: the target must be a directory.
            const {path:name,directoryOnly}=fileOperationPath(q.path);
            const path=filePath(name);
            if (data.hostStat) {
              attributes=await requestHost({kind:'guestStat',path,attributes:true,buffer:q.buffer});
            } else {
              const key=path.toLowerCase(), prefix=key.endsWith('\\') ? key : key+'\\';
              if ([...files.keys()].some(name=>name.startsWith(prefix))) attributes=0x10;
              else {
                const file=await readFile(path);
                attributes=file ? 0x80 : 0x80070002;
                if (file && q.buffer) new DataView(q.buffer).setBigUint64(24,BigInt(file.byteLength),true);
              }
            }
            if (directoryOnly && !(attributes & 0x80000000) && !(attributes & 0x10)) attributes=0x8007010b; // ERROR_DIRECTORY
          } catch (error) { attributes=error instanceof FilePathError ? 0x80070000|error.code : 0x80070005; }
          if (server.liveThread(pid,tid)) respond(caller,attributes);
          return;
        }
        if(q.op==='guestStat') {
          if (q.driveType) {
            let driveType=0; // DRIVE_UNKNOWN; only opt-in workspace classification may change it.
            if (data.hostStat && typeof q.path==='string' && /^[A-Z]:\\$/.test(q.path)) {
              try {
                const result=await requestHost({kind:'guestStat',path:q.path,driveType:true});
                if (Number.isInteger(result) && result>=0 && result<=6) driveType=result;
              } catch {}
            }
            if (server.liveThread(pid,tid)) respond(caller,driveType);
            return;
          }
          if (!data.hostStat) { respond(caller,0x80004001);return; } // E_NOTIMPL
          let path;
          try { path=scopedPath(q.path); }
          catch { respond(caller,0x80070057);return; } // E_INVALIDARG
          let result=0x80070005,attributes=0; // E_ACCESSDENIED
          try {
            const kind=await requestHost({kind:'guestStat',path,...(q.buffer ?
              {attributes:true,shellItem:true,buffer:q.buffer} : q.securityZone ?
              {securityZone:true} : q.temporary ? {temporary:true} : {})});
            if (q.buffer) {
              if (Number.isInteger(kind)) {
                attributes=kind;
                result=kind&0x80000000 ? kind : kind&0x10 ? 0 : 1;
              }
            } else if (q.securityZone) {
              if (Number.isInteger(kind) && kind>=0 && kind<=4) result=kind;
            } else if (q.temporary) result=kind===true ? 1 : 0;
            else if (kind==='directory') result=0;
            else if (q.classify && kind==='file') result=1; // Internal file/directory classifier.
            else if (q.classify && kind==='missing') result=0x80070002; // ERROR_FILE_NOT_FOUND
            else if (kind==='missing' || kind==='file') result=0x80070003; // ERROR_PATH_NOT_FOUND
          } catch {}
          if (server.liveThread(pid,tid)) respond(caller,result,q.buffer ? [attributes] : []);
          return;
        }
        if(q.op==='shellStorageRecent') {
          if (!data.testStorageRecent || !data.hostStat) { respond(caller,0x80004001);return; }
          // This per-launch opt-in belongs only to the initial process.
          // Children share a file provider but do not inherit the sink.
          const alive=()=>endpoint.root && endpoints.get(pid)===endpoint &&
            endpoint.workers.get(tid)===worker && server.liveThread(pid,tid);
          if (!alive()) { respond(caller,0x80070005);return; }
          let path;
          const mode=q.mode;
          try {
            path=scopedPath(q.path);
            // Initial diagnostic covers real text files, not executable
            // associations, arbitrary shell objects, or unknown extensions.
            if ((mode!==2 && mode!==3) || path.length>=260 ||
                !/^[A-Z]:\\.+\.txt$/i.test(path)) throw Error('Unsupported recent file');
          } catch { respond(caller,0x80070057);return; }
          let result=0x80004005;
          try {
            const kind=await requestHost({kind:'guestStat',path});
            if (!alive()) return;
            if (kind!=='file') { respond(caller,0x80070002);return; }
            if (await requestHost({kind:'shellStorageRecent',path,mode})===true) result=0;
          } catch {}
          if (alive()) respond(caller,result);
          return;
        }
        if(q.op==='shellRecent') {
          if (!data.hostShellRecent) { respond(caller,0x80004001);return; }
          let update=null;
          if (q.path!==null) {
            try {
              const path=scopedPath(q.path);
              if (path.length<=3 || path.endsWith('\\') ||
                  (q.appId!==undefined && (typeof q.appId!=='string' || !q.appId.length ||
                    q.appId.length>128 || /[\x00-\x20]/.test(q.appId)))) throw Error('Invalid recent item');
              update=q.appId===undefined ? {path} : {path,appId:q.appId};
            } catch { respond(caller,0x80070057);return; }
          }
          let result=0x80004005;
          try {
            if (await requestHost({kind:'shellRecent',update})===true) result=0;
          } catch {}
          if (server.liveThread(pid,tid)) respond(caller,result);
          return;
        }
        if(q.op==='shellOpenUri') {
          let result=1155; // ERROR_NO_ASSOCIATION
          try {
            if (typeof q.uri==='string' && q.uri.length<=2048 && /^[a-z][a-z0-9+.-]+:$/i.test(q.uri) &&
                await requestHost({kind:'shellOpenUri',uri:q.uri})===true) result=0;
          } catch {}
          if (server.liveThread(pid,tid)) respond(caller,result);
          return;
        }
        if(q.op==='shellReveal') {
          if (!data.hostShellReveal) { respond(caller,0x80004001);return; } // E_NOTIMPL
          let request;
          try {
            const folder=scopedPath(q.folder), items=q.items.map(scopedPath);
            const prefix=(folder.endsWith('\\') ? folder : folder+'\\').toLowerCase();
            if (!items.length || items.some(path => !path.toLowerCase().startsWith(prefix) ||
                  path.length<=prefix.length || path.slice(prefix.length).includes('\\'))) {
              respond(caller,0x80070057);return; // E_INVALIDARG
            }
            request={folder,items,edit:!!q.edit && items.length===1};
          } catch { respond(caller,0x80070057);return; }
          let result=0x80004005; // E_FAIL unless the workspace accepted the reveal.
          try {
            if (await requestHost({kind:'shellReveal',request})===true) result=0;
          } catch {}
          if (server.liveThread(pid,tid)) respond(caller,result);
          return;
        }
        if (q.op==='powerRequest') {
          if (q.action===0) {
            if (typeof q.text!=='string' || q.text.length>32767)
              return respond(caller,0xc000000d);
            const text=new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),q.text.length);
            for (let i=0;i<text.length;++i) text[i]=q.text.charCodeAt(i);
            const status=server.createPowerRequest(tid,q.flags,q.resource,q.count,text.length);
            return respond(caller,status,values());
          }
          return respond(caller,server.changePowerRequest(tid,q.handle,q.type,q.action));
        }
        if (q.op==='registryNotify') {
          if (!data.registryProvider) return respond(caller,6);
          let event=0;
          if (q.asynchronous) {
            const status=server.retainRegistryEvent(tid,q.event);
            if (status) return respond(caller,status);
            event=values()[0];
          }
          let replied=false;
          try {
            const reply=await requestHost({kind:'registryOperation',pid,request:{
              op:'registryNotify',handle:q.handle,thread:tid,filter:q.filter,subtree:q.subtree}});
            if (reply.status) return respond(caller,reply.status);
            const done=requestHost({kind:'registryOperation',pid,request:{
              op:'registryNotifyWait',subscription:reply.values[0]}});
            if (event) { respond(caller,0); replied=true; }
            const result=await done;
            if (event && endpoints.get(pid)===endpoint) server.completeRegistryEvent(pid,event,result.status===0);
            else if (server.liveThread(pid,tid)) respond(caller,result.status);
            event=0;
          } catch {
            if (!replied && server.liveThread(pid,tid)) respond(caller,5);
          } finally {
            if (event && endpoints.get(pid)===endpoint) server.completeRegistryEvent(pid,event,0);
            pollTimeouts();
          }
          return;
        }
        if(data.registryProvider && ['registryOpen','registryQuery','registryWrite','registryClose',
          'registryEnumValue','registryEnumKey','registryQueryInfo','registryDelete','registryDeleteValue'].includes(q.op)) {
          try {
            const reply=await new Promise((resolve,reject)=>{
              const id=++nextRead;
              reads.set(id,{resolve,reject});
              postMessage({kind:'registryOperation',pid,id,request:q});
            });
            respond(caller,reply.status,reply.values);
          } catch {respond(caller,5);}
          return;
        }
        if (q.op==='nullOpen' || q.op==='pipeOpen' || q.op==='pipePair' || q.op==='pipeWait' || q.op==='pipeCancelSync' || (typeof q.op==='string' && typeof q.handle==='number' &&
            (q.handle&0xf0000003)===0x50000003 && (q.op.startsWith('file') || q.op.startsWith('pipe')))) {
          if (q.op==='fileWrite' || q.op==='pipeTransact' || q.op==='fileBeginRead')
            endpoint.sectionTable.synchronize();
          return pipes.request(pid,caller,q);
        }
        if (q.op==='pipeBindPort')
          return respond(caller,diskCompletions.bind(pid,tid,q.handle,q.port,q.key));
        if (q.op==='pipeCompletionModes')
          return respond(caller,diskCompletions.modes(pid,q.handle,q.flags));
        if (q.op==='diskIoSuccess') {
          diskCompletions.success(pid,q.handle,q.address,q.count);
          return respond(caller,0);
        }
        if (q.op==='fileOpen' && /^con(?:in|out)\$$/i.test(q.path)) {
          if (q.mode!==3 || (q.share & ~7)) return respond(caller,87);
          const channel=/^conin/i.test(q.path) ? 1 : 2;
          if (channel===1 && !consoles.attached(pid)) return respond(caller,6);
          const handle=openConsole(channel,q.access>>>0);
          return respond(caller,handle ? 0 : 4,[handle]);
        }
        if (q.op==='consoleAllocate' || q.op==='consoleAttach') {
          if (nextConsole>0x50000000-16) return respond(caller,4);
          if (q.op==='consoleAttach') {
            if (consoles.attached(pid)) return respond(caller,5);
            const target=q.target===0xffffffff ? parent?.owner.pid : q.target;
            if (!endpoints.has(target)) return respond(caller,87);
            const status=consoles.attach(pid,target,tid,path,cwd);
            if (status) return respond(caller,status);
          } else if (!consoles.allocate(pid)) return respond(caller,5);
          return respond(caller,0,[0,1,2,2].map(channel=>openConsole(channel,channel ? 0xc0000000 : 0)));
        }
        if (q.op==='consoleFree') {
          if (consoles.attached(pid)) {
            if (consoles.interactive(pid)) pipes.freeConsole(pid,childLaunch.console);
            consoles.detach(pid);
            consoleOutputs.clear();
          }
          return respond(caller,0);
        }
        if (q.op==='consoleAccess') {
          const rec=consoleOutputs.get(q.handle);
          const required=q.write ? 0x40000002 : 0x80000001;
          const status=!rec ? 6 : (rec.access & (required|0x10000000)) ? 0 : 5;
          const channel=(q.write ? consoles.interactive(pid) : consoles.attached(pid)) ? rec?.channel??0 : 0;
          respond(caller,!status && q.write && rec.channel===1 && !channel ? 6 : status,[channel]);
          return;
        }
        if (q.op==='consoleDevice') {
          if (!pipes.server(pid,q.handle)) return respond(caller,6);
          return consoles.device(pid,caller,q);
        }
        if (q.op==='consoleIssue') {
          const rec=consoleOutputs.get(q.handle);
          if (q.handle && !rec) return respond(caller,6);
          if (rec && !(rec.access & (q.write ? 0x50000002 : 0x90000001))) return respond(caller,5);
          return consoles.issue(pid,caller,rec?.channel??0,q);
        }
        if (q.op==='fileClose' && (q.handle & 0xe0000003)===0x40000003) {
          respond(caller,consoleOutputs.delete(q.handle) ? 0 : 6);
          return;
        }
        if (q.op==='fileCreateDirectory' || q.op==='fileDiskSpace' || q.op==='fileDelete' ||
            q.op==='fileRemoveDirectory' || q.op==='fileMove' || q.op==='fileLink' || q.op==='fileSetAttributes' ||
            q.op==='fileHardLink') {
          if (!data.hostFiles) { respond(caller,q.op==='fileCreateDirectory' || q.op==='fileDelete' ? 5 : 50); return; }
          try {
            const resolve=raw=>{
              const {path,directoryOnly}=fileOperationPath(raw);
              if (directoryOnly && !['fileCreateDirectory','fileRemoveDirectory','fileDiskSpace'].includes(q.op))
                throw new FilePathError(267);
              return filePath(path);
            };
            if (q.op==='fileMove') {
              q.source=resolve(q.source);
              q.destination=resolve(q.destination);
            } else {
              q.path=resolve(q.path);
              if (q.op==='fileHardLink') q.existing=resolve(q.existing);
            }
          }
          catch (error) { respond(caller,error instanceof FilePathError ? error.code : 123); return; }
        }
        if(data.hostFiles && ['fileOpen','fileBeginRead','fileWrite','fileClose','fileFlags','fileGetPosition','fileSetPosition','fileGetSize','fileSetEof',
          'fileCreateDirectory','fileDiskSpace','fileDelete','fileHandleStat','fileRangeLock','fileFinalPath','fileRemoveDirectory','fileQueryDirectory',
          'fileMove','fileFlush','fileLink','fileSetAttributes','fileSetTimes','fileHardLink',
          'fileMap','fileMapWrite','fileMapClose'].includes(q.op)) {
          try {
            if(q.op==='fileOpen') {
              const current=q.cwd === undefined ? directory : windowsPath(q.cwd);
              const {path,directoryOnly}=fileOperationPath(q.path,current);
              q.path=filePath(path);
              if (directoryOnly) q.directoryOnly=true;
              delete q.cwd;
              q.access ??= 0x80000000;
              q.share ??= 3;
              q.mode ??= 3;
            }
            // Keep the worker's shared memory out of the provider request.
            const section=q.section;
            const inline=q.inline;
            delete q.inline;
            delete q.section;
            const reply=await new Promise((resolve,reject)=>{
              const id=++nextRead;
              reads.set(id,{resolve,reject});
              postMessage({kind:'fileOperation',fileOwner:endpoint.fileOwner,id,request:q},q.bytes ? [q.bytes.buffer] : []);
            });
            if (!reply.status && endpoints.get(pid)===endpoint) {
              if (q.op==='fileOpen') diskCompletions.open(pid,reply.values[0],q.asynchronous);
              if (q.op==='fileClose') {
                directoryReads?.close(pid,q.handle);
                diskCompletions.close(pid,q.handle);
              }
            }
            // The low two bits of the fourth result describe how the data
            // was delivered. Bit 2 asks the worker to post a completion once
            // its copy into guest memory is finished.
            const notify=(q.op==='fileBeginRead' || q.op==='fileWrite') &&
              diskCompletions.needsPacket(pid,q.handle) ? 4 : 0;
            if(reply.bytes) {
              if(section) section.set(reply.bytes);
              else if (inline instanceof SharedArrayBuffer && reply.bytes.length<=inline.byteLength) {
                new Uint8Array(inline).set(reply.bytes);
                respond(caller,0,[0,reply.bytes.length,0,2|notify]);
                return;
              } else caller.readBytes=reply.bytes;
              respond(caller,0,q.op==='fileMap' ? reply.values : [0,reply.bytes.length,0,section ? 1 : notify]);
            } else if (notify && !reply.status && q.op==='fileWrite') {
              respond(caller,0,[reply.values[0],0,0,notify]);
            } else respond(caller,reply.status,reply.values);
          } catch (error) {respond(caller,error instanceof FilePathError ? error.code : 5);}
          return;
        }
        if (q.op==='fileMap' || q.op==='fileMapWrite' || q.op==='fileMapClose' || q.op==='fileFlush') {
          respond(caller,openFiles.has(q.handle) ? 5 : 6);
          return;
        }
        if (q.op==='fileSetTimes') { respond(caller,openFiles.has(q.handle) ? 5 : 6); return; }
        if (q.op==='fileHandleStat') {
          const file=openFiles.get(q.handle);
          if (!file) return respond(caller,6);
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==52) return respond(caller,87);
          // Read-only snapshots have an exact length but no source timestamps.
          const info=new DataView(q.buffer);
          info.setUint32(0,0x80,true);
          info.setUint32(32,Math.floor(file.bytes.length/0x100000000),true);
          info.setUint32(36,file.bytes.length,true);
          info.setUint32(40,1,true);
          takeSnapshotCursor(file);
          respond(caller,0,[0x120089,file.offset>>>0,Math.floor(file.offset/0x100000000),
            file.fileMode]);
          return;
        }
        if (q.op==='fileRangeLock') { respond(caller,50); return; }
        if (q.op==='fileFinalPath') {
          const opened=openFiles.get(q.handle);
          if (!opened) return respond(caller,6);
          const name=opened.path;
          if (!(q.buffer instanceof SharedArrayBuffer) || name.length*2>q.buffer.byteLength)
            return respond(caller,87);
          const output=new Uint16Array(q.buffer);
          for (let i=0;i<name.length;++i) output[i]=name.charCodeAt(i);
          respond(caller,0,[name.length]);
          return;
        }
        if(data.hostFiles && q.op==='fileRead') {
          new Uint8Array(q.buffer).set(caller.readBytes.subarray(q.offset,q.offset+q.count));
          if(q.offset+q.count>=caller.readBytes.length) caller.readBytes=undefined;
          respond(caller,0,[q.count]);return;
        }
        if(q.op==='fileQueryDirectory' || (q.op==='fileOpen' && q.directory)) { respond(caller,50); return; }
        if(q.op==='fileWrite' || (q.op==='fileOpen' &&
            ((q.access & 0x50000006) || (q.mode !== undefined && q.mode !== 3)))) {
          respond(caller,5);return;
        }
        if(q.op==='fileOpen' || q.op===RPC_IMAGE_EXISTS || q.op===RPC_PROCESS_CREATE) {
          try {
            const current=q.cwd === undefined ? directory : windowsPath(q.cwd);
            const file=q.op==='fileOpen' ? fileOperationPath(q.path,current) : undefined;
            const fullPath=filePath(file ? file.path : windowsPath(q.path,current));
            if(q.op===RPC_PROCESS_CREATE) await spawn(caller,fullPath,q.command,q.launch?.cwd,q.handle===1,q.launch);
            else {
              const bytes=await readFile(fullPath);
              if(q.op===RPC_IMAGE_EXISTS) respond(caller,bytes ? 0 : 0xc0000034);
              else if(!bytes) respond(caller,2);
              else if(file.directoryOnly) respond(caller,267);
              else {
                const handle=nextHandle;
                nextHandle+=4;
                openFiles.set(handle,{bytes,offset:0,path:fullPath,asynchronous:q.asynchronous,
                  fileMode:q.fileMode ?? (q.asynchronous ? 0 : 0x20)});
                diskCompletions.open(pid,handle,q.asynchronous);
                respond(caller,0,[handle,bytes.length]);
              }
            }
          } catch(error) {
            respond(caller,q.op==='fileOpen' ? (error instanceof FilePathError ? error.code : 5) : 0xc0000022);
          }
          return;
        }
        if(q.op==='fileBeginRead') {
          const f=openFiles.get(q.handle);
          if(!f) respond(caller,6);
          else {
            if (q.native && f.asynchronous) return respond(caller,50);
            takeSnapshotCursor(f);
            const start=q.offset ?? f.offset;
            if (!Number.isSafeInteger(start) || start<0 || q.count!==(q.count>>>0))
              return respond(caller,87);
            const length=Math.max(0,Math.min(q.count,f.bytes.length-start));
            const mode=readSnapshot(f,q,start,length) | (diskCompletions.needsPacket(pid,q.handle) ? 4 : 0);
            if (q.offset===undefined || (q.seek && !f.asynchronous && length)) f.offset=start+length;
            respond(caller,0,[start>>>0,length,Math.floor(start/0x100000000),mode]);
          }
          return;
        }
        if(q.op==='fileRead') {
          const f=openFiles.get(q.handle);
          if(!f) respond(caller,6);
          else {
            const chunk=f.bytes.subarray(q.offset,q.offset+q.count);
            new Uint8Array(q.buffer).set(chunk);
            respond(caller,0,[chunk.length]);
          }
          return;
        }
        if(['fileGetPosition','fileSetPosition','fileGetSize','fileSetEof'].includes(q.op)) {
          const file=openFiles.get(q.handle);
          if (q.op==='fileSetPosition' || q.op==='fileGetPosition') takeSnapshotCursor(file);
          if (!file) respond(caller,6);
          else if (q.op==='fileSetEof') respond(caller,5);
          else if (q.op==='fileGetSize') respond(caller,0,[file.bytes.length,0]);
          else if (q.op==='fileSetPosition') {
            if (!Number.isSafeInteger(q.length) || q.length<0) respond(caller,87);
            else {
              file.offset=q.length;
              respond(caller,0);
            }
          }
          else respond(caller,0,[file.offset >>> 0,Math.floor(file.offset / 0x100000000)]);
          return;
        }
        if(q.op==='fileClose') {
          takeSnapshotCursor(openFiles.get(q.handle));
          diskCompletions.close(pid,q.handle);
          respond(caller,openFiles.delete(q.handle)?0:6);return;
        }
        if (q.op==='d3d9TextureFilterLimit') {
          if (!runtimeD3D9) return respond(caller,0xc00000bb);
          let limit;
          try { limit=await renderD3D9({kind:q.op,pid,tid}); }
          catch { limit=1; }
          return respond(caller,Number.isInteger(limit) && limit>=1 && limit<=16 ? limit : 1);
        }
        if (q.op==='graphicsTestCheckTarget') {
          if (q.legacy9===true) {
            if (q.legacyCommand===14 && fixtureD3D9Index32Status) {
              respond(caller,fixtureD3D9Index32Status); return;
            }
            if (q.legacyCommand===15 && fixtureD3D9IndexStripStatus) {
              respond(caller,fixtureD3D9IndexStripStatus); return;
            }
            if (q.legacyCommand===16 && fixtureD3D9ScissorStatus) {
              respond(caller,fixtureD3D9ScissorStatus); return;
            }
            if (q.legacyCommand===17 && fixtureD3D9ViewportStatus) {
              respond(caller,fixtureD3D9ViewportStatus); return;
            }
            const admitted=q.legacyCommand===3 ||
              (runtimeD3D9 && q.legacyCommand===21 && validFixedUpload(q.width,q.height,q.color,q.length)) ||
              (runtimeD3D9 && q.legacyCommand===25 && validFixedUpdate(q.width,q.height,q.color,q.length)) ||
              (runtimeD3D9 && q.legacyCommand===23 && (q.length===1808 || q.length===1904) && !q.width && !q.height && !q.color) ||
              (runtimeD3D9 && q.legacyCommand===19 && validXyzDraw(q.width,q.height,q.length)) ||
              (q.legacyCommand===17 && q.width===16 && q.length===16 && !q.height) ||
              (q.legacyCommand===16 && q.width===20 && q.length===20 && !q.height) ||
              (q.legacyCommand===8 && checksBufferUpload(fixtureD3D9Vertices,q.height,q.length)) ||
              (q.legacyCommand===11 && checksIndexUpload(q.height,q.length,2)) ||
              (q.legacyCommand===14 && checksIndexUpload(q.height,q.length,4)) ||
              ((q.legacyCommand===12 || q.legacyCommand===15) && hasIndexedPair(q.width,q.height));
            respond(caller,!testD3D9Fixture || (q.legacyCommand===14 && !testD3D9Index32Fixture) ||
              (q.legacyCommand===15 && !testD3D9IndexStripFixture) || (q.legacyCommand===16 && !testD3D9ScissorFixture) ||
              (q.legacyCommand===17 && !testD3D9ViewportFixture) ? 0xc00000bb :
              !fixtureD3D9Busy && matchesD3D9Target(q.resource,q.hwnd,tid) && ownsLiveWindow(pid,tid,q.hwnd) &&
                admitted ? 0 : 0xc0000008);
          } else if (!testGraphicsTransfer) respond(caller,0xc00000bb);
          else {
            const target=fixtureRenderTargets.has(q.resource);
            if (q.volume!==undefined) {
              const t=volumes?.get(q.resource);
              respond(caller,q.copySource===undefined && [10,29,30,31].includes(q.command) && t?.renderTarget &&
                validVolumeTarget(t.volumeDepth,t.mipLevelCount,q.volume) ? 0 : 0xc0000008);
              return;
            }
            const valid=q.copySource===undefined ?
              target || (q.command===25 && sampledTextures?.has(q.resource)) :
              (target || (q.command===18 && fixtureReadbackTextures?.has(q.resource))) &&
                q.copySource!==q.resource && fixtureRenderTargets.has(q.copySource);
            if (drawTarget && target && q.copySource===undefined) Atomics.store(drawTarget,0,q.resource);
            respond(caller,valid ? 0 : 0xc0000008);
          }
          return;
        }
        if (q.op==='graphicsTestD3D9ColorWrite') {
          if (!testD3D9ColorWriteFixture) { respond(caller,0xc00000bb); return; }
          const {mode,resource,hwnd,mask}=q;
          if ((mode!==1 && mode!==2) || !Number.isInteger(resource) || resource<1 || resource>=0x40000000 ||
              !Number.isInteger(hwnd) || hwnd<1 || hwnd>0xffffffff ||
              !Number.isInteger(mask) || mask<0 || mask>(mode===1 ? 0 : 15)) {
            respond(caller,0xc000000d); return;
          }
          if (fixtureD3D9Busy || !matchesD3D9Target(resource,hwnd,tid) || !ownsLiveWindow(pid,tid,hwnd)) {
            respond(caller,0xc0000008); return;
          }
          let status;
          fixtureD3D9Busy=true;
          try {
            const request={kind:q.op,mode,resource,hwnd,pid,tid,mask};
            status=await (runtimeD3D9 ? renderD3D9(request) : requestHost(request));
          }
          catch { status=0xc0000001; }
          finally { fixtureD3D9Busy=false; }
          if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker)
            respond(caller,Number.isInteger(status) ? status : 0xc0000001);
          return;
        }
        if (q.op==='graphicsTestTransfer' && q.legacy9===true) return transfer9(q);
        if (q.op==='videoCodec') {
          if (!runtimeD3D11) return respond(caller,0);
          endpoint.videoCodecs??=createVideoCodecs();
          if (q.command===10) {
            const {resource}=q;
            if (!graphicsAttached || !fixtureRenderTargets.has(resource)) return respond(caller,0);
            let video,success=false;
            try {
              video=await endpoint.videoCodecs.blit(q);
              if (video && endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker &&
                  fixtureRenderTargets.has(resource)) {
                const status=await requestHost({kind:"graphicsTestTransfer",pid,command:"videoBlt",resource,video},
                  [video.frame]);
                success=status===0;
              }
            } catch { /* Device teardown or a rejected frame transfer. */ }
            finally { video?.frame.close(); }
            if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker) respond(caller,+success);
            return;
          }
          if (q.command===9) {
            const {resource,flags}=q,format=flags ? "rg8unorm" : "r8unorm";
            if ((flags!==0 && flags!==1) || !graphicsAttached || sampledTextures?.get(resource)!==format)
              return respond(caller,0);
            let success=false;
            try {
              const plane=await endpoint.videoCodecs.plane(q.handle,q.timestamp,!!flags);
              if (plane && endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker &&
                  sampledTextures.get(resource)===format) {
                const status=await requestHost({kind:"graphicsTestTransfer",pid,command:3,resource,...plane},
                  [plane.bytes.buffer]);
                success=status===0;
              }
            } catch { /* The caller can still request a staging copy. */ }
            if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker) respond(caller,+success);
            return;
          }
          const result=await endpoint.videoCodecs.request(q);
          if (endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
          return respond(caller,result?.[0] ?? 0,[result?.[1] ?? 0]);
        }
        if (q.op==='vulkan') {
          const {command,handle,sequence,hwnd,bytes,buffer}=q;
          if (!runtimeVulkan || (hwnd && (command!==2 || !ownsLiveWindow(pid,tid,hwnd))) ||
              ![1,2,3,4].includes(command) || command!==1 && (!Number.isInteger(handle) || handle<1) ||
              command===2 && (!(bytes instanceof Uint8Array) || bytes.byteLength>0xffffffff ||
                bytes.byteLength!==bytes.buffer.byteLength)) return respond(caller,0);
          if (command===3) {
            const reply=vulkanReplies.get(handle);
            if (!reply || reply.sequence!==sequence || reply.tid!==tid ||
                !(buffer instanceof SharedArrayBuffer) || buffer.byteLength!==reply.bytes.byteLength) return respond(caller,0);
            vulkanReplies.delete(handle);
            new Uint8Array(buffer).set(reply.bytes);
            return respond(caller,1);
          }
          if (command===4) vulkanReplies.delete(handle);
          if (command===2 && vulkanReplies.has(handle)) return respond(caller,0);
          let result;
          try {
            result=await requestHost({kind:'vulkan',pid,tid,hwnd,command,handle,sequence,bytes},
              bytes ? [bytes.buffer] : []);
          } catch { return respond(caller,0); }
          if (endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
          if (hwnd && !ownsLiveWindow(pid,tid,hwnd)) return respond(caller,0);
          if (command===2 && sequence) {
            if (!(result instanceof Uint8Array) || result.byteLength>0xffffffff) return respond(caller,0);
            vulkanReplies.set(handle,{tid,sequence,bytes:result});
            return respond(caller,result.byteLength);
          }
          return respond(caller,Number.isInteger(result) && result>0 && result<=0x7fffffff ? result : 0);
        }
        if (q.op==='graphicsTestReadback') {
          if (!testD3D11ReadbackFixture || !graphicsAttached) { respond(caller,0xc00000bb); return; }
          const {resource,length,buffer,mipLevel}=q;
          const edge=runtimeD3D11 ? GRAPHICS_RENDER_TARGET_MAX_EDGE : 128;
          const volume=mipLevel!==undefined;
          const expected=()=>volume ? volumeLevel(volumes?.get(resource),mipLevel)?.bytes :
            fixtureReadbackTextures.get(resource);
          if (!Number.isInteger(resource) || resource<=0 || resource>0x7fffffff ||
              !Number.isInteger(length) || length<=0 || (volume ? length>67108864 : length>edge*edge*4 || length%4) ||
              !(buffer instanceof SharedArrayBuffer) || buffer.byteLength!==length) {
            respond(caller,0xc000000d); return;
          }
          if (expected()!==length) { respond(caller,0xc0000008); return; }
          let result;
          // The host receives neither guest addresses nor this private reply buffer.
          try { result=await requestHost({kind:'graphicsTestTransfer',pid,command:20,resource,length,...(volume ? {volume:{mipLevel}} : {})}); }
          catch { result=0xc0000001; }
          if (endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
          if (expected()!==length) { respond(caller,0xc0000008); return; }
          if (result instanceof Uint8Array && result.buffer instanceof ArrayBuffer &&
              !result.byteOffset && result.byteLength===length && result.buffer.byteLength===length) {
            new Uint8Array(buffer).set(result);
            respond(caller,0);
          } else respond(caller,Number.isInteger(result) && result>0 ? result : 0xc0000001);
          return;
        }
        if (q.op==='graphicsTestDxgiWindow') {
          if (!testDxgiHwndFixture) { respond(caller,0xc00000bb); return; }
          const {command,resource,hwnd,bind,previous=0}=q;
          const replacing=command===21 && bind===2;
          if (!Number.isInteger(resource) || resource<=0 || resource>0x7fffffff ||
              !Number.isInteger(hwnd) || hwnd<=0 || hwnd>0xffffffff ||
              !Number.isInteger(bind) || bind<0 ||
              (command===21 ? bind>(runtimeD3D11 ? 2 : 1) : command!==5 || bind>(runtimeD3D11 ? 4 : 0)) ||
              (replacing ? !fixtureRenderTargets.has(previous) || previous===resource : previous!==0)) {
            respond(caller,0xc000000d); return;
          }
          const creating=command===21 && bind===1, revoking=command===21 && bind===0;
          const current=dxgiWindows.get(hwnd);
          if (pendingDxgiWindows.has(hwnd) || (creating && (current || (!runtimeD3D11 &&
              (dxgiWindows.size || pendingDxgiWindows.size))))) { respond(caller,0xc000000d);return; }
          // A renderer can target an HWND on another thread or process on
          // this desktop. Resolve its owner here, never from guest input.
          // Textures must still belong to the caller's own device namespace.
          let owner=creating ? tid : current?.tid;
          let ownerPid=creating ? pid : current?.ownerPid;
          if (creating && runtimeD3D11 && server.windowCommand(tid,hwnd,GUI_QUERY_WINDOW_THREAD,0)) {
            const [status,ownTid,ownPid]=values();
            if (!status) { owner=ownTid; ownerPid=ownPid; }
          }
          const live=()=>ownsLiveWindow(ownerPid,owner,hwnd);
          if (!fixtureRenderTargets.has(resource) || (!creating &&
              (!current || current.hwnd!==hwnd || current.resource!==(replacing ? previous : resource))) ||
              (!revoking && ((!runtimeD3D11 && owner!==tid) || !live()))) {
            respond(caller,0xc0000008); return;
          }
          let status;
          pendingDxgiWindows.set(hwnd,resource);
          try {
            status=await requestHost({kind:'graphicsTestDxgiWindow',command,pid,ownerPid,tid:owner,hwnd,resource,bind,previous});
            if (!status && (creating || replacing) && (!live() ||
                endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker)) {
              await requestHost({kind:'graphicsTestDxgiWindow',command,pid,ownerPid,tid:owner,hwnd,resource,bind:0});
              dxgiWindows.delete(hwnd);
              status=0xc0000008;
            }
          } catch { status=0xc0000001; }
          pendingDxgiWindows.delete(hwnd);
          if (!status && (creating || replacing)) dxgiWindows.set(hwnd,{hwnd,resource,tid:owner,ownerPid});
          if (revoking && (!status || !live())) dxgiWindows.delete(hwnd);
          if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker)
            respond(caller,Number.isInteger(status) ? status : 0xc0000001);
          return;
        }
        if (q.op==='graphicsTestTransfer') {
          if (!testGraphicsTransfer || (!runtimeD3D11 && fixtureGraphicsOwner && fixtureGraphicsOwner!==endpoint)) {
            respond(caller,0xc00000bb); return;
          }
          // The renderer never receives guest pointers or shared guest memory.
          const {command,resource,width,height,bytesPerRow,bytes,layout,format,mipLevelCount,arrayLayerCount,subresource}=q;
          if (q.sampleCount!==undefined && (!runtimeD3D11 || (command!==9 && command!==27) || q.sampleCount!==4))
            return respond(caller,0xc000000d);
          if (command===36 && runtimeD3D11) {
            if (!Number.isInteger(resource) || resource<=0 || resource>0xffffffff ||
                ![0,2,3].includes(width) || ![1,2,3].includes(height)) return respond(caller,0xc000000d);
            let result;
            try { result=await requestHost({kind:'graphicsTestTransfer',pid,command,resource,width,height}); }
            catch { result=0xc0000001; }
            if (endpoints.get(pid)!==endpoint || endpoint.workers.get(tid)!==worker) return;
            if (height===2 && result instanceof Uint32Array && result.length===2) return respond(caller,0,result);
            return respond(caller,Number.isInteger(result) && (height!==2 || result) ? result : 0xc0000001);
          }
          const validElement=element=>element && typeof element.semantic==="string" && element.semantic.length<=32 &&
            ["index","format","slot","offset","classification","stepRate"].every(name=>
              Number.isInteger(element[name]) && element[name]>=0 && element[name]<=0xffffffff);
          const {volume}=q;
          const targetVolume=volume!==undefined && (command===10 || command===29 || command===30 || command===31);
          if (targetVolume) {
            const t=volumes?.get(resource);
            if (!t?.renderTarget || !validVolumeTarget(t.volumeDepth,t.mipLevelCount,volume))
              return respond(caller,0xc000000d);
          } else if (command===32) {
            if (!runtimeD3D11 || resource!==0 || bytesPerRow!==undefined ||
                !validVolumeFormat(volume?.format,width,height) ||
                (volume.renderTarget!==undefined && (volume.renderTarget!==true || !volumeTargetFormat(volume.format))) ||
                (volume.autoMips!==undefined && (volume.autoMips!==true || !volume.renderTarget)) ||
                !validVolume(width,height,volume.depth,volume.mipLevelCount,volume.format)) return respond(caller,0xc000000d);
          } else if (command===33) {
            if (!runtimeD3D11 || !validVolumeUpload(volumes.get(resource),volume,width,height,bytesPerRow,bytes?.byteLength))
              return respond(caller,0xc000000d);
          } else if (command===34) {
            if (!runtimeD3D11 || volume!==undefined || height!==0 || bytesPerRow!==undefined ||
                !volumeCopy(volumes.get(width),volumes.get(resource),bytes)) return respond(caller,0xc000000d);
          } else if (command===35) {
            const t=volumes?.get(resource);
            if (!t?.autoMips || !validMipRange(t.mipLevelCount,volume) || bytesPerRow!==undefined ||
                width!==0 || height!==0) return respond(caller,0xc000000d);
          } else if (volume!==undefined || (command!==4 && volumes?.has(resource))) return respond(caller,0xc000000d);
          const sampled=runtimeD3D11 && (command===2 || command===3);
          // Trust only the format recorded when the renderer accepted the allocation.
          const upload=command===3 && textureRows(sampledTextures?.get(resource),width,height);
          const bc=sampled && command===2 && textureRows(format,0,0).block;
          const maxEdge=command===9 || command===27 || sampled || (runtimeD3D11 && command===19) ? GRAPHICS_RENDER_TARGET_MAX_EDGE : 128;
          const geometryHeader=command===30 || command===31 ? 96 : command===29 ? 48 : 0;
          const maxBytes=command===33 ? 67108864 : geometryHeader ? (command===29 ? 80 : 96)+(15+16+1+2+1)*16+(command===30 ? 2 : 3)*65536 :
            runtimeD3D11 && command===12 && width ? 4194304 : sampled ? maxEdge*maxEdge*4 : command===25 ? 65536+16 : 65536;
          if ((mipLevelCount!==undefined || arrayLayerCount!==undefined) && (!sampled || command!==2 ||
              !Number.isInteger(mipLevelCount) || mipLevelCount<1 || mipLevelCount>32-Math.clz32(Math.max(width,height)) ||
              !Number.isInteger(arrayLayerCount) || arrayLayerCount<1 ||
              arrayLayerCount>GRAPHICS_TEXTURE_MAX_LAYERS)) return respond(caller,0xc000000d);
          if (subresource!==undefined && (!sampled || command!==3 || !sampledTextures?.has(resource) ||
              !Number.isInteger(subresource) || subresource<0 ||
              subresource>=GRAPHICS_TEXTURE_MAX_LAYERS*GRAPHICS_TEXTURE_MAX_MIPS)) return respond(caller,0xc000000d);
          if (command===19 && !testD3D11ReadbackFixture) { respond(caller,0xc00000bb); return; }
          if (command===7 && width===1 && !testGraphicsSnapshots) { respond(caller,0xc00000bb); return; }
          if (!Number.isInteger(command) || command<0 || (command>19 && ![22,23,24,25,26].includes(command) &&
                !(runtimeD3D11 && command>=27 && command<=35)) ||
              (command===28 && (!depthTargets.has(resource) || !Number.isInteger(width) || width<1 || width>0xff03 ||
                depthTargets.get(resource)!==format || !Number.isInteger(height) || height<0 || bytesPerRow!==undefined ||
                (format==='depth32float' ? width!==1 || height>0x3f800000 :
                  !(width&3) || (width&~0xff03) || height>(format==='depth32float-stencil8' ? 0x3f800000 : 0xffffff)))) ||
              (geometryHeader && (!Number.isInteger(resource) || !resource || width!==0 || height!==0 || bytesPerRow!==0 ||
                !bytes || bytes.byteLength<geometryHeader || bytes.byteLength%16)) ||
              (command===3 && (!Number.isInteger(width) || !Number.isInteger(height) || !Number.isInteger(bytesPerRow) ||
                width<1 || height<1 || width>maxEdge || height>maxEdge || bytesPerRow<upload.rowBytes || bytesPerRow>0xffffffff ||
                bytes?.byteLength!==(upload.rows-1)*bytesPerRow+upload.rowBytes)) ||
              (command===25 && (!(bytes?.length>=20) || width || height || bytesPerRow)) ||
              ((command===22 || command===23) && (!(bytes?.length>=32) || width || height || bytesPerRow)) ||
              (format!==undefined && (command===27 || command===28 ? format!=="depth32float" && format!=="depth32float-stencil8" :
                (command!==9 && command!==19 && !(sampled && command===2)) ||
                (bc ? ((width|height)&3) : format!=="rgba8unorm" &&
                  !(sampled && command===2 && ["rgba8unorm-srgb","bgra8unorm-srgb","r8unorm","rg8unorm"].includes(format))))) ||
              (command===7 && (width!==0 && width!==1 || height!==0 || bytesPerRow!==undefined ||
                !Number.isInteger(resource) || resource<=0 || resource>0x7fffffff)) ||
              ([2,9,19,27].includes(command) && (resource!==0 || !Number.isInteger(width) || !Number.isInteger(height) ||
                width<=0 || width>maxEdge || height<=0 || height>maxEdge || bytesPerRow!==undefined)) ||
              ((command===17 || command===18 || command===26) && (!Number.isInteger(resource) || resource<=0 || resource>0x7fffffff ||
                !Number.isInteger(width) || width<=0 || width>0x7fffffff || width===resource ||
                height!==0 || bytesPerRow!==undefined || (command===18 && bytes?.byteLength!==24) ||
                (command===26 && bytes?.byteLength!==48))) ||
              ((command===11 || command===24) && (resource || width || height || bytesPerRow)) ||
              ((command===10 || command===16) && (bytes?.byteLength!==(command===10 ? 16 : 28) || width || height || bytesPerRow)) ||
              (command===12 && (resource || !Number.isInteger(width) || width<0 || width>(runtimeD3D11 ? 2 : 0) ||
                height || bytesPerRow || !bytes?.byteLength || bytes.byteLength%(width===2 ? 2 : 4))) ||
              (command===15 && (resource || width || height || bytesPerRow || bytes?.byteLength!==12)) ||
              ((command===13 || command===14) && (resource || bytesPerRow || !bytes?.byteLength ||
                (height!==0 && height!==1) || (command===13 ? width!==1 && width!==2 :
                  width!==0 && (!runtimeD3D11 || width<2 || width>16)))) ||
              (command===14 ? (width ? !Array.isArray(layout) || layout.length!==width ||
                !layout.every(validElement) : !validElement(layout)) : layout!==undefined) ||
              ((!command || command===3 || command===10 || command===12 || command===13 || command===14 || command===15 || command===16 || command===18 || command===22 || command===23 || command===25 || command===26 || command===33 || command===34 || geometryHeader) ? (!(bytes instanceof Uint8Array) ||
                !(bytes.buffer instanceof ArrayBuffer) || bytes.byteOffset ||
                bytes.byteLength!==bytes.buffer.byteLength || bytes.byteLength>maxBytes) : bytes!==undefined)) {
            respond(caller,0xc000000d);
            return;
          }
          if (geometryHeader) {
            const words=new Uint32Array(bytes.buffer,0,geometryHeader/4);
            const streams=(words[9]>>>8)&15,pairs=(words[9]>>>12)&31;
            const stencil=(words[9]>>>17)&1,viewport=(words[9]>>>18)&1;
            const topology=(words[9]>>>19)&7,output=(words[9]>>>22)&1,instanced=(words[9]>>>27)&1;
            const vertices=words[9]>>>28;
            if (vertices && (vertices!==1 || command!==29 || !words[3] || words[3]%4 || words[3]>65536))
              return respond(caller,0xc000000d);
            const inline=command===31 ? words[3]+words[12] : vertices ? words[3] : 0;
            if (command===31 && (streams || !words[3] || words[3]%4 || !words[12] ||
                inline>65536 || words[4] || words[5] || words[13] ||
                (words[14]!==2 && words[14]!==4) || words[6]*words[14]!==words[12])) {
              respond(caller,0xc000000d); return;
            }
            if ((words[8] && !depthTargets.has(words[8])) || words[10]>65536 || words[11]>65536 ||
                (words[10]|words[11])%16 || pairs>16 || topology>4 || output>(command===29 ? 1 : 0) ||
                geometryHeader+(streams+pairs+stencil+2*viewport+2*output+instanced)*16+words[10]+words[11]+Math.ceil(inline/16)*16!==bytes.byteLength) {
              respond(caller,0xc000000d); return;
            }
          }
          if (([10,16,17,18,22,23,25,26,29,30,31].includes(command) && !targetVolume && !fixtureRenderTargets.has(resource) &&
                !((command===17 || command===18) && fixtureReadbackTextures?.has(resource)) && !(command===25 && sampledTextures?.has(resource))) ||
              ((command===17 || command===18 || command===26) && !fixtureRenderTargets.has(width) &&
                 !(command===17 && sampledTextures?.has(width)))) {
            respond(caller,0xc0000008);
            return;
          }
          if (command===4 && (Array.from(dxgiWindows.values()).some(w=>w.resource===resource) ||
              Array.from(pendingDxgiWindows.values()).includes(resource))) {
            respond(caller,0xc000000d); return;
          }
          if ([3,5,7].includes(command) && fixtureReadbackTextures?.has(resource)) {
            respond(caller,0xc000000d); return;
          }
          if (!graphicsAttached) {
            if (command!==1) return respond(caller,0xc0000008);
            if (!runtimeD3D11) fixtureGraphicsOwner=endpoint;
            graphicsAttached=true;
          }
          if (command===4) {
            if (drawTarget) Atomics.compareExchange(drawTarget,0,resource,0);
            fixtureRenderTargets.delete(resource);
            sampledTextures?.delete(resource);
            volumes?.delete(resource);
            depthTargets?.delete(resource);
            fixtureReadbackTextures?.delete(resource);
          }
          const submit=()=>requestHost({kind:'graphicsTestTransfer',pid,command,resource,width,height,bytesPerRow,bytes,layout,format,
            ...(q.sampleCount ? {sampleCount:q.sampleCount} : {}),
            ...(command===1 && d3d11Status ? {d3d11Status} : {}),
            mipLevelCount,arrayLayerCount,subresource,...(volume ? {volume} : {})},bytes ? [bytes.buffer] : []);
          let status;
          if (geometryHeader && d3d11Status) {
            drawQueue??=createDrawQueue(()=>finish(endpoint,0xe001d311));
            if (!await drawQueue.submit(submit)) return;
            status=0;
          } else {
            try { status=await submit(); }
            catch { status=0xc0000001; }
          }
          if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker) {
            if (command===2 && Number.isInteger(status) && status>0 && status<=0x7fffffff)
              sampledTextures?.set(status,format);
            if (command===32 && Number.isInteger(status) && status>0 && status<=0x7fffffff)
              volumes.set(status,{width,height,volumeDepth:volume.depth,mipLevelCount:volume.mipLevelCount,
                format:volume.format,renderTarget:volume.renderTarget,autoMips:volume.autoMips});
            if (command===9 && Number.isInteger(status) && status>0 && status<=0x7fffffff)
              fixtureRenderTargets.add(status);
            if (command===27 && Number.isInteger(status) && status>0 && status<=0x7fffffff) depthTargets.set(status,format);
            if (command===19 && Number.isInteger(status) && status>0 && status<=0x7fffffff)
              fixtureReadbackTextures.set(status,width*height*4);
            if (command===6 && status===0) {
              if (drawTarget) Atomics.store(drawTarget,0,0);
              fixtureRenderTargets.clear();
              sampledTextures?.clear();
              volumes?.clear();
              depthTargets?.clear();
              fixtureReadbackTextures?.clear();
            }
            respond(caller,Number.isInteger(status) ? status : 0xc0000001);
          }
          return;
        }
        if (q.op==='menuGeometry') {
          if (!server.windowCommand(tid,q.hwnd,GUI_QUERY_WINDOW_THREAD,0)) return respond(caller,1400);
          const [status,,ownerPid]=values();
          if (status || ownerPid!==pid) return respond(caller,1400);
          const layout=await requestHost({kind:'menuGeometry',hwnd:q.hwnd,index:q.index,width:q.width});
          return layout ? respond(caller,0,layout) : respond(caller,1401);
        }
        if (q.op==='systemMenu') {
          if (!server.windowCommand(tid,q.hwnd,GUI_QUERY_WINDOW_THREAD,0)) return respond(caller,1400);
          const [status,ownerTid,ownerPid]=values();
          if (status || ownerTid!==tid || ownerPid!==pid) return respond(caller,1400);
          if (q.action===0) {
            const handle=systemMenus.get(q.hwnd)?.handle ?? 0n;
            return respond(caller,0,[Number(handle&0xffffffffn),Number(handle>>32n)]);
          }
          if (q.action===1 && typeof q.handle==='bigint' && q.handle && Array.isArray(q.items)) {
            systemMenus.set(q.hwnd,{pid,tid,handle:q.handle,items:q.items});
            postMessage({kind:'systemMenuState',hwnd:q.hwnd,items:q.items});
          } else if (q.action===2) {
            systemMenus.delete(q.hwnd);
            postMessage({kind:'systemMenuState',hwnd:q.hwnd,items:null});
          } else return respond(caller,87);
          respond(caller,0);
        } else if (q.op==='scrollState') {
          if (!Array.isArray(q.words) || q.words.length!==7 || !q.words.every(n=>n===(n|0))) return respond(caller,87);
          const [bar,mask,min,max,page,pos,redraw]=q.words;
          if (q.action===SCROLL_STATE_SHOW || q.action===SCROLL_STATE_ENABLE) {
            const status=server.controlScrollState(tid,q.hwnd,bar,q.action,mask);
            if (status) return respond(caller,status);
            const [changed]=values(1);
            if (changed & 1) publishScrollbar(tid,q.hwnd,0);
            if (changed & 2) publishScrollbar(tid,q.hwnd,1);
            return respond(caller,0,[changed]);
          }
          if (bar!==0 && bar!==1) return respond(caller,87);
          if (q.action===SCROLL_STATE_GET) {
            const status=server.getScrollState(tid,q.hwnd,bar);
            return respond(caller,status,status ? [] : values());
          }
          if (q.action!==SCROLL_STATE_SET) return respond(caller,87);
          const status=server.setScrollState(tid,q.hwnd,bar,mask,min,max,page,pos);
          if (status) return respond(caller,status);
          const [position,visibilityChanged]=values(2);
          if (redraw || visibilityChanged) publishScrollbar(tid,q.hwnd,bar);
          respond(caller,0,[position]);
        } else if (q.op==="tsfInput") {
          if (q.action===GUEST_TSF_SET_RECT) {
            if (!q.hwnd || q.rect?.length!==4 || !q.rect.every(Number.isInteger)) return respond(caller,0);
            postMessage({kind:'imeRect',pid,tid,hwnd:q.hwnd,rect:q.rect});
            return respond(caller,1);
          }
          if (q.action===GUEST_TSF_BIND) {
            textServices.set(tid,{pid,pending:new Map(),units:0});
            return respond(caller,1);
          }
          const service=textServices.get(tid);
          if (!service || service.pid!==pid) return respond(caller,0);
          if (q.action===GUEST_TSF_UNBIND) {
            textServices.delete(tid);
            return respond(caller,1);
          }
          if (q.action===GUEST_TSF_PENDING) return respond(caller,Number(service.pending.size>0));
          const edit=service.pending.get(q.id);
          if (q.action!==GUEST_TSF_TAKE || !edit || q.hwnd!==edit.hwnd ||
              q.buffer?.byteLength!==edit.text.length*2) return respond(caller,0);
          service.pending.delete(q.id);
          service.units-=edit.text.length;
          if (!server.compositionTarget(edit.thread,edit.source)) return respond(caller,0);
          const [focus,owner]=values();
          if (focus!==q.hwnd || owner!==tid) return respond(caller,0);
          const chars=new Uint16Array(q.buffer);
          for (let i=0;i<chars.length;i++) chars[i]=edit.text.charCodeAt(i);
          const caret=Number.isInteger(edit.caret) && edit.caret>=0 && edit.caret<=chars.length ? edit.caret : chars.length;
          return respond(caller,1,[Number(!!edit.composing),caret]);
        } else if (q.op==='oleTextDrop') {
          const target=oleDropTargets.get(q.hwnd);
          if (q.action===GUEST_OLE_TEXT_DROP_REGISTER) {
            if (target || !ownsLiveWindow(pid,tid,q.hwnd)) return respond(caller,0);
            oleDropTargets.set(q.hwnd,{pid,tid});
            postMessage({kind:'oleDropTarget',hwnd:q.hwnd,enabled:true});
          } else {
            if (target?.pid!==pid || target.tid!==tid) return respond(caller,0);
            if (q.action===GUEST_OLE_TEXT_DROP_REVOKE) {
              oleDropTargets.delete(q.hwnd);
              postMessage({kind:'oleDropTarget',hwnd:q.hwnd,enabled:false});
            } else {
              const drop=target.pending;
              if (q.action!==GUEST_OLE_TEXT_DROP_TAKE || !drop || drop.id!==q.id || !ownsLiveWindow(pid,tid,q.hwnd) ||
                  q.buffer?.byteLength!==GUEST_OLE_TEXT_DROP_LIMIT*2) return respond(caller,0);
              delete target.pending;
              const chars=new Uint16Array(q.buffer);
              for (let i=0;i<drop.text.length;++i) chars[i]=drop.text.charCodeAt(i);
              return respond(caller,1,[drop.text.length,drop.x,drop.y,drop.keys]);
            }
          }
          return respond(caller,1);
        } else if (q.op==='clipboard') {
          const {action,hwnd,format,size}=q;
          if (!Number.isInteger(action) || action<GUEST_CLIPBOARD_OPEN || action>GUEST_CLIPBOARD_RENDERED)
            return respond(caller,87);
          if (action===GUEST_CLIPBOARD_SET) {
            if (!(q.bytes instanceof Uint8Array) || q.bytes.length!==size) return respond(caller,87);
            const staging=server.clipboardBuffer(size);
            if (!staging) return respond(caller,8);
            new Uint8Array(server.memory.buffer,staging,size).set(q.bytes);
          } else if (action===GUEST_CLIPBOARD_GET && (!(q.buffer instanceof SharedArrayBuffer) ||
              q.buffer.byteLength!==size || size>GUEST_CLIPBOARD_LIMIT)) return respond(caller,87);
          const status=server.clipboardCommand(tid,action,hwnd,format,size);
          const [length,seqno,source]=values();
          if (!status && action===GUEST_CLIPBOARD_GET)
            new Uint8Array(q.buffer).set(new Uint8Array(server.memory.buffer,source,length));
          respond(caller,status,[length,seqno]);
        } else if (q.op==='threadDpiContext') {
          respond(caller,0,[q.process ? server.processDpiContext(tid,q.context) : server.threadDpiContext(tid,q.context)]);
        } else if (q.op==='cursorBounds') {
          const screen=desktopCursorBounds();
          if (q.action===4) return respond(caller,0,cursorClip?.rect ?? screen);
          if (q.action===3) cursorClip=undefined;
          else if (q.action===2) {
            const [l,t,r,b]=q.coords;
            if (l>r || t>b) return respond(caller,87);
            const [x,y]=confineCursor(l,t,screen);
            cursorClip={pid,rect:[x,y,Math.min(screen[2],Math.max(x,r)),Math.min(screen[3],Math.max(y,b))]};
            cursor=confineCursor(cursor[0]|0,cursor[1]|0,cursorClip.rect);
          } else if (q.action===5) cursor=confineCursor(q.coords[0],q.coords[1],cursorClip?.rect ?? screen);
          else return respond(caller,87);
          respond(caller,0);
        } else if (q.op==='showCursor') {
          // Like Wine's NtUserShowCursor, return the adjusted display count.
          const previous=cursorShowCounts.get(tid) ?? 0;
          const next=(previous+(q.show ? 1 : -1))|0;
          cursorShowCounts.set(tid,next);
          if ((previous<0)!==(next<0)) setCursorShape(tid,activeCursors.get(tid) ?? 32512);
          respond(caller,0,[next]);
        } else if (q.op==='cursorImage') {
          // Values below 0x10000 are stock resource IDs. Send the image
          // once, then use the same small shape token as for stock cursors.
          let id;
          do {
            id=nextCursor++;
            if (nextCursor===0xffffffff) nextCursor=0x10000;
          } while (cursorShapes.has(id));
          cursorShapes.set(id,id);
          cursorOwners.set(id,pid);
          postMessage({kind:'cursorImage',id,width:q.width,height:q.height,x:q.x,y:q.y,mono:q.mono,pixels:q.pixels},
            [q.pixels.buffer]);
          respond(caller,0,[id]);
        } else if (q.op==='destroyCursor') {
          if (cursorOwners.get(q.id)!==pid || [...activeCursors.values()].includes(q.id)) return respond(caller,0,[0]);
          releaseCursor(q.id);
          for (const [atom,id] of classCursors) if (id===q.id) classCursors.delete(atom);
          respond(caller,0,[1]);
        } else if (q.op==='cursorShape') {
          const previous=activeCursors.get(tid) ?? 32512;
          if (q.shape===0xffffffff) return respond(caller,0,[previous]);
          if (!cursorShapes.has(q.shape) || (q.shape>=0x10000 && cursorOwners.get(q.shape)!==pid)) return respond(caller,87);
          setCursorShape(tid,q.shape);
          respond(caller,0,[previous]);
        } else if (q.op==='classCursor') {
          if (!q.atom || !cursorShapes.has(q.shape) ||
              (q.shape>=0x10000 && cursorOwners.get(q.shape)!==pid)) return respond(caller,87);
          if (q.shape) classCursors.set(q.atom,q.shape);
          else classCursors.delete(q.atom);
          respond(caller,0);
        } else if(q.op==='classIcon') {
          classIcons.set(q.atom,(images.get(q.small) ?? images.get(q.large))?.ico);
          respond(caller,0,[1]);
        } else if(q.op==='iconImage') {
          images.set(q.handle,{ico:q.ico,owned:q.owned});
          respond(caller,0,[1]);
        } else if(q.op==='destroyIcon') {
          const icon=images.get(q.handle);
          if (icon?.owned) images.delete(q.handle);
          respond(caller,0,[icon ? (icon.owned ? 2 : 1) : 0]);
        } else if (q.op==='compositionFrame') {
          if (!testGraphicsSnapshots || !graphicsAttached) return respond(caller,0xc00000bb);
          const ok=server.windowCommand(tid,q.handle,GUI_DCOMP_SURFACE_KEY,2);
          const [status,key]=ok ? values() : [0xc0000008,0];
          if (status) return respond(caller,status);
          let accepted=false;
          try { accepted=await requestHost({kind:'compositionFrame',pid,key,snapshot:q.snapshot,matrix:q.matrix}); }
          catch {}
          if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker)
            respond(caller,accepted ? 0 : 0xc000000d);
        } else if (q.op==='compositionCommit') {
          const shares=new Map();
          function shareKey(handle) {
            if (!shares.has(handle)) {
              const ok=server.windowCommand(tid,handle,GUI_DCOMP_GET_SHARE_KEY,0);
              const [status,key]=ok ? values() : [1,0];
              shares.set(handle,status ? 0 : key);
            }
            return shares.get(handle);
          }
          const layers=[];
          for (const layer of q.layers) {
            let target;
            if (layer.share) {
              const key=shareKey(layer.share);
              if (!key) return respond(caller,0xc0000008);
              target={share:key,visuals:[]};
            } else {
              if (!server.windowCommand(tid,layer.hwnd,GUI_DCOMP_TARGET,0)) continue;
              target={hwnd:layer.hwnd,plane:layer.plane,visuals:[]};
            }
            for (const visual of layer.visuals) {
              if (visual.blur || visual.endBlur) {
                if (!data.canvasFilters) return respond(caller,0xc00000bb);
                target.visuals.push(visual);
              } else if (visual.surfaceHandle) {
                if (!testGraphicsSnapshots || !graphicsAttached) return respond(caller,0xc00000bb);
                const ok=server.windowCommand(tid,visual.surfaceHandle,GUI_DCOMP_SURFACE_KEY,1);
                const [status,key]=ok ? values() : [0xc0000008,0];
                if (status) return respond(caller,status);
                target.visuals.push({surfaceKey:key});
              } else if (visual.snapshot) {
                if (!testGraphicsSnapshots || !graphicsAttached) return respond(caller,0xc00000bb);
                target.visuals.push(visual);
              } else if (visual.clip || visual.endClip || visual.matrix || visual.endTransform ||
                         visual.opacity!==undefined || visual.endOpacity ||
                         visual.interpolation!==undefined || visual.endInterpolation ||
                         visual.border!==undefined || visual.endBorder || visual.raster) {
                target.visuals.push(visual);
              } else if (visual.share) {
                const key=shareKey(visual.share);
                if (!key) return respond(caller,0xc0000008);
                target.visuals.push({...visual,share:key});
              } else if (server.windowCommand(tid,visual.hwnd,GUI_DCOMP_SOURCE,0))
                target.visuals.push(visual);
            }
            layers.push(target);
          }
          if (testGraphicsSnapshots) {
            let accepted=false;
            try { accepted=await requestHost({kind:'testGraphicsComposition',pid,layers}); }
            catch {}
            if (endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker)
              respond(caller,accepted ? 0 : 0xc0000008);
          } else {
            postMessage({kind:'compositionCommit',pid,layers});
            respond(caller,0);
          }
        } else if (q.op==='translateHostText') {
          respond(caller,server.translateHostText(tid,q.hwnd,q.key,q.lparam,q.time) ? 0 : 1);
        } else if (q.op==='winEvent') {
          if (q.action===GUEST_WIN_EVENT_REGISTER && q.fields?.length===7) {
            const [first,last,process,thread,flags,low,high]=q.fields;
            const status=server.registerGuestWinEvent(tid,first,last,process,thread,flags,
              BigInt(low)|BigInt(high)<<32n);
            return respond(caller,status,status ? [] : values(1));
          }
          if (q.action===GUEST_WIN_EVENT_INSTALLED)
            return respond(caller,0,[server.guestWinEventInstalled(q.event)]);
          if (q.action===GUEST_WIN_EVENT_UNREGISTER)
            return respond(caller,server.unregisterGuestWinEvent(tid,q.hwnd));
          if (q.action===GUEST_WIN_EVENT_NOTIFY && q.fields?.length===3)
            return respond(caller,server.notifyGuestWinEvent(tid,q.hwnd,...q.fields));
          return respond(caller,87);
        } else if (q.op==='replyGuestWindow') {
          respond(caller,server.replyGuestWindow(tid,q.value));
        } else if (q.op==='sendGuestWindow' || q.op==='guestWindowResult') {
          if (q.op==='sendGuestWindow') {
            const error=server.sendGuestWindow(tid,q.hwnd,q.message,q.wparam,q.lparam,q.timeout);
            if (error) return respond(caller,error);
          }
          const result=()=> {
            const status=server.guestWindowResult(tid);
            respond(caller,status,status ? [] : values(2));
          };
          // A sent message can also wake this thread. Return STATUS_PENDING
          // so USER32 can run the nested window procedure on its own stack.
          const status=server.guestWindowResult(tid);
          if (status!==pendingStatus) return respond(caller,status,status ? [] : values(2));
          wait(caller,server.waitGuestReply(tid),error=>error ? respond(caller,error) : result());
        } else if (q.op==='notifyGuestWindow') {
          respond(caller,server.notifyGuestWindow(tid,q.hwnd,q.message,q.wparam,q.lparam));
        } else if (q.op==='postGuestThreadMessage') {
          respond(caller,server.postGuestThreadMessage(tid,q.targetTid,q.message,q.wparam,q.lparam));
        } else if (q.op==='postGuestMessage') {
          respond(caller,server.postGuestMessage(tid,q.hwnd,q.message,q.wparam,q.lparam));
        } else if (q.op==='guestTimer') {
          const status=q.set ? server.setGuestTimer(tid,q.hwnd,q.id,q.rate,q.callback) : server.killGuestTimer(tid,q.hwnd,q.id);
          const result=!status && q.set ? values(2) : [];
          pollTimeouts();
          respond(caller,status,result);
        } else if (q.op==='registerRawInput') {
          respond(caller,server.registerRawInput(tid,q.mouse,q.mouseFlags,q.keyboard,q.keyboardFlags));
        } else if (q.op==='readGuestMessage') {
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==64) return respond(caller,1);
          if (q.wait && q.flags!==1) return respond(caller,1);
          const receive=()=>{
            const kind=server.peekGuestMessage(tid,q.hwnd,q.first,q.last,q.flags);
            if (kind) {
              if (kind===2 || kind===4 || kind===5) {
                new Uint32Array(q.buffer).set(values(9));
                return respond(caller,kind);
              }
              if (q.flags&1) snapshotKeys();
              const record=values(kind===7 ? 16 : 9);
              if (q.flags&1) shellWatchDequeued(pid,tid,record);
              new Uint32Array(q.buffer).set(record);
              respond(caller,kind===3 || kind===6 || kind===7 ? kind : 0);
            } else if (q.hwnd && q.hwnd!==1 && q.hwnd!==0xffffffff && !server.windowCommand(tid,q.hwnd,GUI_IS_WINDOW,0))
              respond(caller,1400); // ERROR_INVALID_WINDOW_HANDLE, never block on a stale HWND
            else if (!q.wait) respond(caller,1);
            else wait(caller,server.waitMessage(tid),status=>{
              if (status) respond(caller,status);
              else receive();
            });
          };
          receive();
        } else if(q.op==='windowRequest' && q.command===GUI_DIRECT_INPUT) {
          respond(caller,0,inputRecord(endpoint,q.arg>>>0));
        } else if(q.op==='windowRequest' && q.command===GUI_CURSOR_POSITION) {
          respond(caller,0,q.arg===1 ?
            [...cursor,activeCursors.get(tid) ?? 32512,(cursorShowCounts.get(tid) ?? 0)>=0 ? 1 : 0] :
            cursor);
        } else if (q.op==='tray') {
          const key=trayKey(pid,q.hwnd,q.id);
          let icon=notifications.get(key);
          let ok=false;
          if(q.action===0 && !icon) {
            icon={key,pid,tid,hwnd:q.hwnd,id:q.id,version:0,tip:'',callback:0};
            notifications.set(key,icon); ok=true;
          } else if(icon && [1,2,4].includes(q.action)) ok=true;
          if(ok && q.action===2) {
            notifications.delete(key);postMessage({kind:'trayRemove',key});
          } else if(ok) {
            if(q.action===4) icon.version=q.version;
            else {
              if(q.flags&1) icon.callback=q.callback;
              if(q.flags&4) icon.tip=q.tip;
              if(q.flags&2) icon.image=images.get(q.handle)?.ico;
            }
            postMessage({kind:'trayIcon',...icon});
          }
          respond(caller,0,[Number(ok)]);
        } else if(q.op==='popup') {
          const system=systemMenus.get(q.hwnd)?.handle===q.handle;
          popups.set(tid,{pid,caller,hwnd:q.hwnd,flags:q.flags,handle:q.handle,system});
          postMessage({kind:'popup',tid,items:q.items,x:q.x,y:q.y});
        } else if (q.op === 'allocateLuid') {
          const luid = ++previousLuid;
          respond(caller,0,[Number(luid & 0xffffffffn),Number(luid >> 32n)]);
        } else if (q.op==='displayObject') {
          const {name,action,handle,buffer}=q;
          if (typeof name!=='string' || name.length>GUEST_USER_ATOM_NAME_MAX ||
              !(buffer instanceof SharedArrayBuffer) || buffer.byteLength>DISPLAY_SECURITY_LIMIT)
            return respond(caller,87);
          const creating=action===DISPLAY_CREATE_STATION || action===DISPLAY_CREATE_DESKTOP;
          if (creating) {
            if (!(q.token instanceof Uint8Array) || q.token.length!==server.displayTokenSize())
              return respond(caller,87);
            new Uint8Array(server.memory.buffer,server.displayToken(),q.token.length).set(q.token);
          }
          if (creating || action===DISPLAY_SET_SECURITY) {
            const dest=new Uint16Array(server.memory.buffer,server.userAtomNameBuffer(),name.length);
            for (let i=0;i<name.length;i++) dest[i]=name.charCodeAt(i);
            if (buffer.byteLength)
              new Uint8Array(server.memory.buffer,server.displayDescriptor(),buffer.byteLength).set(new Uint8Array(buffer));
          }
          const status=server.displayObject(tid,action,handle,q.access,q.attrs,name.length,buffer.byteLength);
          if (status) return respond(caller,status);
          let count=values()[0];
          if (action===DISPLAY_QUERY_NAME || action===DISPLAY_QUERY_SECURITY) {
            const isName=action===DISPLAY_QUERY_NAME;
            if (isName) count*=2;
            if (count>buffer.byteLength) return respond(caller,122);
            const ptr=isName ? server.userAtomNameBuffer() : server.displayDescriptor();
            new Uint8Array(buffer).set(new Uint8Array(server.memory.buffer,ptr,count));
          }
          return respond(caller,0,[count]);
        } else if (q.op === 'processAtom') {
          const {name,action,local,atom}=q;
          if (typeof name!=='string' || name.length>GUEST_USER_ATOM_NAME_MAX || name.includes('\0'))
            return respond(caller,0xc000000d);
          const target=new Uint16Array(server.memory.buffer,server.userAtomNameBuffer(),name.length);
          for (let i=0;i<name.length;i++) target[i]=name.charCodeAt(i);
          const status=server.processAtom(tid,action,local,action===GUI_DELETE_ATOM ? atom : name.length);
          respond(caller,status,[values()[0]]);
        } else if (q.op === 'registerUserAtom') {
          const {name}=q;
          if (typeof name!=='string' || !name.length || name.length>GUEST_USER_ATOM_NAME_MAX || name.includes('\0'))
            return respond(caller,0xc000000d);
          const target=new Uint16Array(server.memory.buffer,server.userAtomNameBuffer(),name.length);
          for (let i=0;i<name.length;++i) target[i]=name.charCodeAt(i);
          const status=server.registerUserAtom(tid,name.length);
          respond(caller,status,[values()[0]]);
        } else if (q.op === 'getUserAtomName' || q.op === 'getWindowClassName') {
          const atom=q.op==='getUserAtomName';
          const id=atom ? q.format : q.hwnd;
          if (!Number.isInteger(id) || id<(atom ? 0xc000 : 0) || id>(atom ? 0xffff : 0xffffffff) ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength%2 ||
              q.buffer.byteLength<2 || q.buffer.byteLength>(GUEST_USER_ATOM_NAME_MAX+1)*2)
            return respond(caller,0xc000000d);
          const status=atom ? server.getUserAtomName(tid,id) : server.getWindowClassName(tid,id);
          if (status) return respond(caller,status);
          const length=Math.min(values()[0],q.buffer.byteLength/2-1);
          const target=new Uint16Array(q.buffer);
          target.set(new Uint16Array(server.memory.buffer,server.userAtomNameBuffer(),length));
          target[length]=0;
          respond(caller,0,[length]);
        } else if (q.op === 'getWindowSiblings') {
          if (![WINDOW_QUERY_CONTROL_SIBLINGS,WINDOW_QUERY_DESKTOP_WINDOWS,WINDOW_QUERY_DESCENDANT_WINDOWS].includes(q.mode) ||
              !Number.isInteger(q.hwnd) || q.hwnd<0 || q.hwnd>0xffffffff ||
              (q.mode===WINDOW_QUERY_DESKTOP_WINDOWS)!==(q.hwnd===0) ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength%4 ||
              q.buffer.byteLength>(GUEST_WINDOW_SIBLING_LIMIT-1)*4)
            return respond(caller,0xc000000d);
          const count=q.buffer.byteLength/4;
          const status=server.queryWindowSiblings(tid,q.hwnd,count,q.mode) >>> 0;
          if (status && status!==0xc0000023) return respond(caller,status);
          const [required]=values();
          if (!status)
            new Uint32Array(q.buffer).set(new Uint32Array(server.memory.buffer,server.windowSiblingsBuffer(),required-1));
          respond(caller,status,[required]);
        } else if (q.op === 'startGamepads') {
          if (!data.gamepadState) return respond(caller,0xc00000bb);
          await requestHost({kind:'startGamepads'});
          respond(caller,0);
        } else if (q.op === 'getAsyncKeyboardState') {
          if (!Number.isInteger(q.key) || q.key<0 || q.key>=256) return respond(caller,0xc000000d);
          respond(caller,0,[server.queryAsyncKey(tid,q.key)]);
        } else if (q.op === 'setKeyboardState') {
          if (!(q.bytes instanceof Uint8Array) || q.bytes.length!==256) return respond(caller,0xc000000d);
          new Uint8Array(server.memory.buffer,server.keyboardRequest(),256).set(q.bytes);
          respond(caller,server.setKeyboardSnapshot(tid));
        } else if (q.op === 'getKeyboardState') {
          if (q.key!==undefined) {
            if (!Number.isInteger(q.key) || q.key<0 || q.key>=256) return respond(caller,0xc000000d);
            respond(caller,0,[snapshotKeys() ? keys[q.key] : 0]);
          } else {
            if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==256)
              return respond(caller,0xc000000d);
            const dst=new Uint8Array(q.buffer);
            const ptr=server.readKeyboardSnapshot(tid);
            if (ptr) {
              const src=new Uint8Array(server.memory.buffer,ptr,256);
              for (let key=0;key<256;key++) dst[key]=src[key]&0x81;
            } else dst.fill(0);
            respond(caller,0);
          }
        } else if (q.op === 'attachThreadInput') {
          if (q.from!==(q.from>>>0) || q.to!==(q.to>>>0) || typeof q.attach!=='boolean')
            return respond(caller,0xc000000d);
          respond(caller,server.attachThreadInput(tid,q.from,q.to,q.attach));
        } else if (q.op === 'getGuiThreadInfo') {
          if (!Number.isInteger(q.threadId) || q.threadId<0 || q.threadId>0xffffffff ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==GUEST_GUI_THREAD_INFO_WORDS*4)
            return respond(caller,0xc000000d);
          const status=server.queryGuiThreadInfo(tid,q.threadId);
          if (!status) new Uint32Array(q.buffer).set(new Uint32Array(
            server.memory.buffer,server.guiThreadInfoBuffer(),GUEST_GUI_THREAD_INFO_WORDS));
          respond(caller,status);
        } else if (q.op === 'upDownFixtureSend') {
          if (!upDownSha || tid!==endpoint.tid || !server.liveThread(pid,tid))
            return respond(caller,0xc00000bb);
          if (![q.hwnd,q.source].every(h=>Number.isInteger(h) && h>0 && h<=0xffffffff) ||
              !Number.isInteger(q.action) || q.action<0 || q.action>UPDOWN_FIXTURE_SEND_HSCROLL ||
              typeof q.id!=='bigint' || q.id<0n || q.id>0xffffffffffffffffn)
            return respond(caller,0xc000000d);
          const child=upDownChildren.get(q.source);
          if (!child || (q.action===UPDOWN_FIXTURE_SEND_SCALAR ? child.hwnd!==q.hwnd :
                         child.parent!==q.hwnd ||
                         (q.action===UPDOWN_FIXTURE_SEND_NOTIFY && q.id!==child.id)))
            return respond(caller,0xc0000008);
          const status=server.upDownFixtureSend(tid,q.hwnd,q.source,q.action,q.id,upDownAtom);
          respond(caller,status,status ? [] : values(2));
        } else if (q.op === 'windowUserData') {
          if (!server.liveThread(pid,tid)) return respond(caller,0xc0000008);
          if (!Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
              (q.action!==0 && q.action!==1) || typeof q.candidate!=='bigint' ||
              q.candidate<0n || q.candidate>0xffffffffffffffffn || (!q.action && q.candidate))
            return respond(caller,0xc000000d);
          const status=server.windowUserData(tid,q.hwnd,q.action,q.candidate);
          if (!status && q.action) Atomics.add(windowGeneration,0,1);
          respond(caller,status,status ? [] : values(2));
        } else if (q.op === 'windowProcedure') {
          if (!server.liveThread(pid,tid)) return respond(caller,0xc0000008);
          if (!Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
              !Number.isInteger(q.action) || q.action<WINDOW_PROCEDURE_GET || q.action>WINDOW_PROCEDURE_CLASS_A ||
              typeof q.candidate!=='bigint' || q.candidate<0n || q.candidate>=(1n<<47n) ||
              Boolean(q.candidate)!==(q.action!==WINDOW_PROCEDURE_GET))
            return respond(caller,0xc000000d);
          const status=server.windowProcedure(tid,q.hwnd,q.action,q.candidate);
          respond(caller,status,status ? [] : values(2));
        } else if (q.op === 'windowProperty') {
          if (!Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
              !Number.isInteger(q.action) || q.action<0 || q.action>WINDOW_PROPERTY_REMOVE ||
              !Number.isInteger(q.atom) || q.atom<0 || q.atom>0xffff ||
              typeof q.name!=='string' || q.name.length>GUEST_USER_ATOM_NAME_MAX ||
              q.name.includes('\0') || (Boolean(q.atom)===Boolean(q.name)) ||
              typeof q.value!=='bigint' || q.value<0n || q.value>0xffffffffffffffffn ||
              (q.action!==WINDOW_PROPERTY_SET && q.value))
            return respond(caller,0xc000000d);
          const name=new Uint16Array(server.memory.buffer,server.windowPropertyNameBuffer(),q.name.length);
          for (let i=0;i<name.length;i++) name[i]=q.name.charCodeAt(i);
          const status=server.windowProperty(tid,q.hwnd,q.action,q.atom,name.length,q.value);
          respond(caller,status,status ? [] : values(2));
        } else if (q.op === 'getWindowCaption') {
          if (!Number.isInteger(q.hwnd) || q.hwnd<0 || q.hwnd>0xffffffff ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength%2 ||
              q.buffer.byteLength<2 || q.buffer.byteLength>(GUEST_WINDOW_CAPTION_MAX+1)*2)
            return respond(caller,0xc000000d);
          const status=server.getWindowCaption(tid,q.hwnd,q.buffer.byteLength/2);
          if (status) return respond(caller,status);
          const length=values()[0];
          new Uint16Array(q.buffer).set(new Uint16Array(server.memory.buffer,server.windowCaptionBuffer(),length+1));
          respond(caller,0,[length]);
        } else if (q.op === 'setWindowCaption') {
          if (!Number.isInteger(q.hwnd) || q.hwnd<0 || q.hwnd>0xffffffff ||
              typeof q.title!=='string' || q.title.length>GUEST_WINDOW_CAPTION_MAX || q.title.includes('\0'))
            return respond(caller,0xc000000d);
          const status=setWindowCaption(tid,q.hwnd,q.title);
          if (!status) postMessage({kind:'surfaceTitle',hwnd:q.hwnd,title:q.title});
          respond(caller,status);
        } else if (q.op === 'unregisterClass') {
          const status=server.unregisterClass(tid,q.atom);
          if (!status) {
            for (const [name,atom] of classAtoms) if (atom===q.atom) classAtoms.delete(name);
            classIcons.delete(q.atom);
            classCursors.delete(q.atom);
          }
          respond(caller,status);
        } else if (q.op === 'registerClass') {
          const modeless=!!modelessDialogSha && q.attestedFixture===4 && tid===endpoint.tid &&
            !q.ansi && !modelessDialogAtom && q.name.toLowerCase()==='executemodelessdialogfixture';
          const atom=server.registerClass(tid,writeClassName(q.name),q.proc,q.ansi ? 1 : 0,
            modeless ? MODELESS_DIALOG_EXTRA : 0);
          if (atom) {
            if (modeless) modelessDialogAtom=atom;
            classAtoms.set(q.name.toLowerCase(),atom);
            if (upDownSha && !upDownAtom && tid===endpoint.tid && q.attestedFixture===1 &&
                !q.ansi && q.name.toLowerCase()==='msctls_updown32') upDownAtom=atom;
            if (editSha && !editAtom && tid===endpoint.tid && q.attestedFixture===2 &&
                !q.ansi && q.name.toLowerCase()==='edit') editAtom=atom;

          }
          respond(caller,atom ? 0 : 1,[atom]);
        } else if (q.op === 'windowOpenVisibleChildFixture') {
          if (!testVisibleChildWindows || tid!==endpoint.tid || !server.liveThread(pid,tid))
            return respond(caller,0xc00000bb);
          const templateControl=q.profile===MODELESS_TEMPLATE_CONTROL;
          if (!templateControl && q.profile!==0 || templateControl && !modelessDialogAtom)
            return respond(caller,0xc00000bb);
          if (!Number.isInteger(q.parent) || q.parent<=0 || q.parent>0xffffffff ||
              typeof q.title!=='string' || q.title.length>GUEST_WINDOW_CAPTION_MAX || q.title.includes('\0') ||
              !(typeof q.name==='string' && q.name.length>0 && q.name.length<=255 && !q.name.includes('\0') ||
                Number.isInteger(q.name) && q.name>0 && q.name<=65535) ||
              typeof q.id!=='bigint' || q.id<0n || q.id>0xffffffffffffffffn ||
              ![q.x,q.y].every(v=>Number.isInteger(v) && v>=-32768 && v<=32767) ||
              ![q.width,q.height].every(v=>Number.isInteger(v) && v>=1 && v<=4096) ||
              q.exStyle!==(templateControl ? 4 : 0)) return respond(caller,0xc000000d);
          const atom=typeof q.name==='number' ? q.name : classAtoms.get(q.name.toLowerCase());
          const upDown=(q.style===0x40000040 || q.style===0x50000040) &&
            !!upDownAtom && atom===upDownAtom;
          // This style bit belongs only to the existing digest-attested Edit
          // class, selected by its actual atom and never by a caller string.
          const multilineEdit=!templateControl && (q.style===0x40000004 || q.style===0x50000004) &&
            !!editSha && !!editAtom && q.name===editAtom;
          if (templateControl) {
            if (typeof q.name!=='string' || q.name!=='ExecuteTemplatePageControl' ||
                !atom || q.style!==0x50010000 || q.id<1n || q.id>=0xffffn)
              return respond(caller,0xc000000d);
          } else if (q.style!==0x40000000 && q.style!==0x50000000 && !upDown && !multilineEdit)
            return respond(caller,0xc000000d);
          const dialog=!!modelessDialogAtom && atom===modelessDialogAtom;
          if (dialog && (q.style!==0x40000000 || q.id || typeof q.name!=='number'))
            return respond(caller,0xc000000d);
          const hwnd=server.openVisibleChildFixture(tid,q.parent,q.width,q.height,writeClassName(q.name),
            typeof q.name==='number' ? q.name : 0,q.style,q.id,q.x,q.y,upDown ? upDownAtom : 0,
            dialog ? modelessDialogAtom : 0,templateControl ? modelessDialogAtom : 0,
            multilineEdit ? editAtom : 0);
          if (!hwnd) return respond(caller,0xc0000008);
          if (setWindowCaption(tid,hwnd,q.title)) {
            server.windowCommand(tid,hwnd,GUI_RELEASE_WINDOW,0);
            return respond(caller,0xc000000d);
          }
          if (upDown) upDownChildren.set(hwnd,{hwnd,parent:q.parent,id:q.id});
          const positionEdit=!!childPositions && !!editAtom && atom===editAtom;
          if (childPositions) childPositions.set(hwnd,{parent:q.parent,epoch:0,edit:positionEdit});
          postMessage({kind:'visibleChildFixtureOpen',pid,tid,hwnd,parent:q.parent,x:q.x,y:q.y,
            width:q.width,height:q.height,style:q.style,title:q.title,upDown,positionEdit});
          respond(caller,0,[hwnd]);
        } else if (q.op === 'windowOpen') {
          if (typeof q.title!=='string' || q.title.length>GUEST_WINDOW_CAPTION_MAX || q.title.includes('\0'))
            return respond(caller,0xc000000d);
          const child=typeof q.childId==='bigint';
          const classLength=writeClassName(q.name), classAtom=typeof q.name==='number' ? q.name : 0;
          const hwnd=child ?
            server.openChildWindow(tid,q.owner,q.width,q.height,classLength,classAtom,q.style,q.exStyle,q.childId,q.x,q.y) :
            server.openWindow(tid,q.width,q.height,classLength,classAtom,q.style,q.exStyle,q.owner,q.x,q.y);
          // openChildWindow returns the display parent on success and
          // an optional Win32 error for the caller on failure.
          if (!hwnd && child) return respond(caller,1,[0,values(1)[0]]);
          const surfaceParent=child ? values(1)[0] : undefined;
          const atom=typeof q.name==='string' ? classAtoms.get(q.name.toLowerCase()) : q.name;
          if (hwnd && setWindowCaption(tid,hwnd,q.title)) {
            server.windowCommand(tid,hwnd,GUI_RELEASE_WINDOW,0);
            return respond(caller,1);
          }
          if (hwnd) {
            const shape=classCursors.get(atom);
            if (shape) windowCursorDefaults.set(hwnd,{pid,shape});
            postMessage({kind:child ? 'childSurfaceOpen' : 'surfaceOpen',pid,tid,hwnd,parent:surfaceParent,
              nonClientInput:!!packageData && child && (typeof q.name==='string'
                ? q.name.toLowerCase()==='inputnonclientpointersource'
                : !!atom && classAtoms.get('inputnonclientpointersource')===atom),
              applicationFrame:!!packageData && !child && !q.owner &&
                (typeof q.name==='string' ? q.name.toLowerCase()==='windows.ui.core.corewindow' :
                  classAtoms.get('windows.ui.core.corewindow')===atom),
              x:q.x,y:q.y,style:q.style,exStyle:q.exStyle,owner:q.owner,
              dialog:q.name==='#32770' || q.name===32770,icon:classIcons.get(atom),cursor:cursorShapes.get(shape),
              title:q.title,menu:q.menu,width:q.width,height:q.height});
          }
          respond(caller,hwnd ? 0 : 1,[hwnd]);
        } else if (q.op==='trackMouse') {
          const {hwnd,flags}=q;
          const track=mouseTracks.get(tid);
          if (flags===trackQuery) return respond(caller,0,track ? [track.flags,track.hwnd,track.time] : []);
          if (!ownsLiveWindow(pid,tid,hwnd)) return respond(caller,1400);
          if ((flags&~(trackHover|trackLeave|trackCancel|trackNonClient)) ||
              ((flags&trackNonClient) && (flags&trackHover) && !(flags&trackCancel)) ||
              (!(flags&trackCancel) && !(flags&(trackHover|trackLeave)))) return respond(caller,50);
          if (flags&trackCancel) {
            if (track?.hwnd===hwnd && !((track.flags^flags)&trackNonClient)) {
              track.flags&=~flags;
              if (!(track.flags&trackHover)) clearTimeout(track.timer);
              if (!(track.flags&(trackHover|trackLeave))) cancelMouseTrack(tid);
            }
          } else if (pointerWindow?.tid===tid && pointerWindow.hwnd===hwnd) {
            cancelMouseTrack(tid);
            const time=(flags&trackHover) && q.time && q.time!==0xffffffff ? q.time : defaultHoverTime;
            if (time>0x7fffffff) return respond(caller,87);
            const selection={hwnd,flags,time};
            mouseTracks.set(tid,selection);
            if (flags&trackHover) restartMouseHover(tid,selection,pointerWindow);
          } else if (flags&trackLeave)
            server.postMouseTracking(tid,hwnd,flags&trackNonClient ? ncMouseLeave : mouseLeave,0,0,0);
          respond(caller,0);
        } else if (q.op==='windowPosition') {
          const {position}=q;
          const frame=q.action===WINDOW_POSITION_VALIDATE_FRAME || q.action===WINDOW_POSITION_COMMIT_FRAME;
          if (!Array.isArray(position) || position.length!==(frame ? 8 : 4) || !position.every(n=>n===(n|0)) ||
              !Number.isInteger(q.action) || q.action<WINDOW_POSITION_VALIDATE ||
              q.action>WINDOW_POSITION_COMMIT_BOTTOM)
            return respond(caller,0xc000000d);
          if (!server.windowPosition(tid,q.hwnd,q.action,...position)) return respond(caller,0xc0000008);
          const [x,y,width,height]=values();
          if (q.action===WINDOW_POSITION_COMMIT)
            postMessage({kind:'surfaceResize',hwnd:q.hwnd,x:x|0,y:y|0,width,height});
          else if (q.action===WINDOW_POSITION_COMMIT_FRAME)
            postMessage({kind:'surfaceResize',hwnd:q.hwnd,x:x|0,y:y|0,width,height,
              clientCaption:position[5]<GUEST_FRAME_CAPTION,frameLeft:position[4],frameTop:position[5]});
          else if (q.action===WINDOW_POSITION_MAXIMIZE || q.action===WINDOW_POSITION_RESTORE)
            postMessage({kind:'surfaceResize',hwnd:q.hwnd,x:x|0,y:y|0,width,height,
              placementMaximized:q.action===WINDOW_POSITION_MAXIMIZE});
          else if (q.action===WINDOW_POSITION_COMMIT_SHOW_TOP || q.action===WINDOW_POSITION_COMMIT_TOP)
            postMessage({kind:'surfaceResize',pid,tid,hwnd:q.hwnd,x:x|0,y:y|0,width,height,order:'top',
              show:q.action===WINDOW_POSITION_COMMIT_SHOW_TOP});
          else if (q.action===WINDOW_POSITION_COMMIT_SHOW_BOTTOM || q.action===WINDOW_POSITION_COMMIT_BOTTOM)
            postMessage({kind:'surfaceResize',pid,tid,hwnd:q.hwnd,x:x|0,y:y|0,width,height,order:'bottom',
              show:q.action===WINDOW_POSITION_COMMIT_SHOW_BOTTOM});
          else if (q.action===WINDOW_POSITION_COMMIT_HIDE_BOTTOM) {
            postMessage({kind:'surfaceResize',pid,tid,hwnd:q.hwnd,x:x|0,y:y|0,width,height,hideBottom:true});
            leavePointerWindow(tid,q.hwnd);
          }
          respond(caller,0,[x,y,width,height]);
        } else if (q.op === 'windowPositionFixture') {
          const child=childPositions?.get(q.hwnd);
          if (!child || !editAtom || tid!==endpoint.tid || !server.liveThread(pid,tid))
            return respond(caller,0xc0000008);
          if (![CHILD_POSITION_QUERY,CHILD_POSITION_VALIDATE,CHILD_POSITION_COMMIT].includes(q.action))
            return respond(caller,0xc000000d);
          const pos=q.action===CHILD_POSITION_QUERY ? [0,0,0,0] : q.position;
          if (!Array.isArray(pos) || pos.length!==4 || !pos.every(Number.isInteger) ||
              (q.action!==CHILD_POSITION_QUERY && (pos.slice(0,2).some(n=>n<-32768 || n>32767) ||
                                                  pos.slice(2).some(n=>n<1 || n>4096))))
            return respond(caller,0xc000000d);
          if (!server.childPositionFixture(tid,q.hwnd,q.action,...pos)) return respond(caller,0xc0000008);
          const result=values();
          if (q.action===CHILD_POSITION_COMMIT) {
            const [x,y,width,height]=result;
            postMessage({kind:'visibleChildFixturePosition',pid,tid,hwnd:q.hwnd,parent:child.parent,
              x:x|0,y:y|0,width,height,epoch:++child.epoch});
          }
          respond(caller,0,result);
        } else if (q.op === 'modelessDialogExtra') {
          if (!modelessDialogAtom) return respond(caller,120);
          if (tid!==endpoint.tid || !server.liveThread(pid,tid)) return respond(caller,5);
          if (!Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
              typeof q.value!=='bigint' || q.value<0n || q.value>0xffffffffffffffffn ||
              ![MODELESS_DIALOG_READ,MODELESS_DIALOG_WRITE,MODELESS_DIALOG_INSTALL,
                MODELESS_DIALOG_CALLBACK].includes(q.action) ||
              !Number.isInteger(q.offset) || q.offset<0 || q.offset>0xffffffff || ![4,8].includes(q.size))
            return respond(caller,87);
          const status=server.modelessDialogExtra(tid,q.hwnd,modelessDialogAtom,q.action,q.offset,q.size,q.value);
          respond(caller,status,status ? [] : values(2));
        } else if (q.op === 'updateRect') {
          if (q.hwnd!==(q.hwnd>>>0) || q.options!==(q.options>>>0) ||
              !Array.isArray(q.rect) || q.rect.length!==4 || !q.rect.every(n=>n===(n|0)))
            return respond(caller,0);
          const state=server.updateRect(tid,q.hwnd,q.options,...q.rect);
          const query=(q.options&UPDATE_RECT_OPERATION_MASK)===UPDATE_RECT_QUERY;
          respond(caller,state,query && (state&UPDATE_RECT_OK) ? values() : []);
        } else if (q.op === 'windowAccent') {
          if (q.hwnd!==(q.hwnd>>>0) || (q.policy!==null && (!Array.isArray(q.policy) ||
              q.policy.length!==4 || !q.policy.every(n=>n===(n>>>0))))) return respond(caller,87);
          const status=server.windowAccent(tid,q.hwnd,q.policy ? 1 : 0,...(q.policy ?? [0,0,0,0]));
          if (!status && q.policy) postMessage({kind:'windowAccent',hwnd:q.hwnd,policy:q.policy});
          respond(caller,status,status ? [] : values());
        } else if (q.op === 'hotKey') {
          respond(caller,server.hotKey(tid,q.hwnd,q.id,q.modifiers,q.key,q.add ? 1 : 0));
        } else if (q.op === 'caret') {
          if (!Number.isInteger(q.hwnd) || q.hwnd!==(q.hwnd>>>0) ||
              !Number.isInteger(q.action) || q.action!==(q.action>>>0) ||
              !Number.isInteger(q.x) || q.x!==(q.x|0) || !Number.isInteger(q.y) || q.y!==(q.y|0))
            return respond(caller,87);
          const status=server.caret(tid,q.hwnd,q.action,q.x,q.y);
          if (!status && q.action!==CARET_GET_POSITION) {
            const [hwnd,x,y,right,bottom]=values(5);
            postMessage({kind:'caret',pid,tid,hwnd,x:x|0,y:y|0,right:right|0,bottom:bottom|0});
          }
          respond(caller,status,!status && q.action===CARET_GET_POSITION ? values(2) : []);
        } else if (q.op === 'windowRequest') {
          if (q.command===GUI_EDIT_PACKET_FIXTURE) {
            if (!editSha || !editAtom || tid!==endpoint.tid || !server.liveThread(pid,tid) ||
                !Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
                !Number.isInteger(q.arg) || q.arg<0 || q.arg>0xffffffff)
              return respond(caller,1);
            return respond(caller,server.translateEditPacket(tid,q.hwnd,q.arg,editAtom) ? 0 : 1);
          } else if (q.command===GUI_OWNER_MODAL_FIXTURE) {
            if (!testOwnerModal || tid!==endpoint.tid || !server.liveThread(pid,tid) ||
                !Number.isInteger(q.hwnd) || q.hwnd<=0 || q.hwnd>0xffffffff ||
                (q.arg!==OWNER_MODAL_ENTER && q.arg!==OWNER_MODAL_QUERY_CHILD))
              return respond(caller,1);
            const ok=server.windowCommand(tid,q.hwnd,q.command,q.arg),record=values();
            if (ok && q.arg===OWNER_MODAL_ENTER) {
              postMessage({kind:'windowStyle',tid,hwnd:record[0],style:record[1]});
              postMessage({kind:'windowStyle',tid,hwnd:q.hwnd,style:record[2]});
              postMessage({kind:'surfaceShown',hwnd:q.hwnd});
              postMessage({kind:'ownerModalFocus',pid,tid,hwnd:q.hwnd});
            }
            respond(caller,ok?0:1,record);
          } else if(q.command===GUI_PEEK_MESSAGE) {
            const ok=server.peekMessage(tid,q.arg);
            if(ok && q.arg&1) snapshotKeys();
            const record=ok?values():[];
            if (ok && (q.arg&1)) shellWatchDequeued(pid,tid,record);
            respond(caller,ok?0:1,record);
          } else if (q.command===GUI_GET_MESSAGE) {
            const receive=()=>{
              if (server.nextMessage(tid)) {
                snapshotKeys();
                const record=values();
                shellWatchDequeued(pid,tid,record);
                respond(caller,0,record);
              }
              else wait(caller,server.waitMessage(tid),status=>{
                if (status) respond(caller,status);
                else receive();
              });
            };
            receive();
          } else if (q.command===GUI_DWM_COMPOSITION_TIMING) {
            if (q.hwnd || q.arg || !server.liveThread(pid,tid)) return respond(caller,1);
            try {
              const sample=readCompositionTiming(data.compositionTiming) ??
                await requestHost({kind:'dwmCompositionTiming'});
              if (server.liveThread(pid,tid)) {
                const ok=Array.isArray(sample) && sample.length===4 && sample[0] && sample[3] &&
                  sample.every(word=>Number.isInteger(word) && word>=0 && word<=0xffff_ffff);
                respond(caller,ok?0:1,ok?sample:[]);
              }
            } catch {
              if (server.liveThread(pid,tid)) respond(caller,1);
            }
          } else if (q.command===GUI_DWM_CAPTION_HIT_FIXTURE) {
            if (!testDwmCaptionHit || !ownsLiveWindow(pid,tid,q.hwnd) ||
                !server.windowCommand(tid,q.hwnd,q.command,q.arg)) return respond(caller,1);
            const rect=values().map(word=>word|0);
            // WM_NCHITTEST uses signed 16-bit screen coordinates.
            const x=(q.arg<<16)>>16, y=q.arg>>16;
            try {
              const hit=await requestHost({kind:'dwmCaptionHitFixture',pid,tid,hwnd:q.hwnd,rect,x,y});
              if (!server.liveThread(pid,tid)) return;
              const live=ownsLiveWindow(pid,tid,q.hwnd) && server.windowCommand(tid,q.hwnd,q.command,q.arg) &&
                values().every((word,i)=>(word|0)===rect[i]);
              const ok=live && (hit===8 || hit===9 || hit===20);
              respond(caller,ok?0:1,ok?[hit]:[]);
            } catch {
              if (server.liveThread(pid,tid)) respond(caller,1);
            }
          } else if (q.command===GUI_DWM_GET_CHROME) {
            if (!server.windowCommand(tid,q.hwnd,q.command,q.arg)) return respond(caller,1);
            try {
              const [frame]=values(1);
              const metrics=await requestHost({kind:'dwmChromeMetrics',hwnd:frame,border:q.arg===DWM_CHROME_VISIBLE_BORDER});
              if (server.liveThread(pid,tid)) {
                const ok=Array.isArray(metrics) && metrics.length===4 && metrics.every(Number.isInteger);
                respond(caller,ok?0:1,ok?metrics:[]);
              }
            } catch {
              if (server.liveThread(pid,tid)) respond(caller,1);
            }
          } else if (q.command===GUI_DWM_CLOAK) {
            const ok=server.windowCommand(tid,q.hwnd,q.command,q.arg);
            if (ok && values(1)[0]) postMessage({kind:'dwmCloak',hwnd:q.hwnd,cloaked:q.arg!==0});
            respond(caller,ok?0:1);
          } else if (q.command===GUI_DWM_EXTEND_FRAME) {
            const {margins}=q;
            const ok=Array.isArray(margins) && margins.length===4 &&
              margins.every(n=>Number.isInteger(n) && n===(n|0)) && server.extendDwmFrame(tid,q.hwnd,...margins);
            if (ok) postMessage({kind:'dwmExtendFrame',hwnd:q.hwnd,margins});
            respond(caller,ok?0:1);
          } else if (q.command===GUI_SET_PARENT) {
            // A browser may adopt the rendering HWND of its GPU process.
            // SetParent changes the hierarchy, never the owning thread.
            const parentPid=q.arg && server.windowCommand(tid,q.arg,GUI_QUERY_WINDOW_THREAD,0) ? values(3)[2] : 0;
            const ok=server.windowCommand(tid,q.hwnd,q.command,q.arg), result=values();
            const [error,previous,x,y]=result;
            if (ok && !error) postMessage({kind:'childSurfaceParent',hwnd:q.hwnd,pid,tid,
              previous,parent:q.arg,parentPid,x:x|0,y:y|0});
            respond(caller,ok?0:1,result);
          } else if (q.command===GUI_WRITE_WINDOW_STYLE) {
            const ok=server.windowCommand(tid,q.hwnd,q.command,q.arg), result=values();
            const [error,previous,style]=result;
            if (ok && !error) {
              const changed=previous^style;
              const enabled=changed&0x08000000 ? !(style&0x08000000) : undefined;
              postMessage({kind:'windowStyle',pid,tid,hwnd:q.hwnd,style,enabled});
              if (changed&0x10000000) {
                if (style&0x10000000) postMessage({kind:'surfaceShown',hwnd:q.hwnd});
                else {
                  server.windowCommand(tid,q.hwnd,GUI_GET_OWNER,0);
                  postMessage({kind:'surfaceHidden',hwnd:q.hwnd,owner:values(1)[0]});
                  leavePointerWindow(tid,q.hwnd);
                }
              }
            }
            respond(caller,ok?0:1,result);
          } else {
            const ok=server.windowCommand(tid,q.hwnd,q.command,q.arg);
            if (q.command===GUI_READ_WINDOW_GEOMETRY && ok===2)
              return respond(caller,0,desktopCursorBounds());
            const dwmAttribute = dwmFrameAttributes[q.command];
            if (ok && q.command===GUI_SET_LAYERED_ALPHA && !values(1)[0])
              postMessage({kind:'windowAlpha',hwnd:q.hwnd,alpha:q.arg});
            if (ok && q.command===GUI_WRITE_WINDOW_EXSTYLE) {
              const [error,previous,style]=values(3);
              if (!error && ((previous^style)&0x80000))
                postMessage({kind:'windowAlpha',hwnd:q.hwnd,alpha:255,perPixel:!!(style&0x80000)});
              if (!error && ((previous^style)&0x00400000))
                postMessage({kind:'windowLayout',hwnd:q.hwnd,rtl:!!(style&0x00400000)});
            }
            if (ok && dwmAttribute)
              postMessage({kind:'dwmFrame',hwnd:q.hwnd,attribute:dwmAttribute,value:q.arg>>>0});
            if (ok && q.command===GUI_WINDOW_STYLE && q.arg)
              postMessage({kind:'windowStyle',tid,hwnd:q.hwnd,style:q.arg>>>0});
            if (ok && q.command===GUI_SET_ACTIVE_WINDOW && q.arg!==0xffffffff && values(3)[2])
              postMessage({kind:'guestWindowActivated',hwnd:q.hwnd,previous:values(1)[0]});
            if (ok && q.command===GUI_SET_FOREGROUND_WINDOW)
              postMessage({kind:'guestWindowActivated',hwnd:q.hwnd,previous:values(3)[2]});
            if (ok && q.command===GUI_ENABLE_WINDOW)
              postMessage({kind:'windowStyle',tid,hwnd:q.hwnd,style:values(2)[1],enabled:!!q.arg});
            if (ok && (q.command===GUI_RESIZE || q.command===GUI_RESIZE_MAXIMIZED))
              postMessage({kind:'surfaceResize',hwnd:q.hwnd,width:q.arg&65535,height:q.arg>>>16});
            if (ok && (q.command===GUI_SHOW || (q.command===GUI_SET_REDRAW && q.arg)))
              postMessage({kind:'surfaceShown',hwnd:q.hwnd});
            if (ok && (q.command===GUI_HIDE || (q.command===GUI_WINDOW_STYLE && q.arg && !(q.arg&0x10000000)))) {
              clickFocus.cancel(q.hwnd);
              server.windowCommand(tid,q.hwnd,GUI_GET_OWNER,0);
              postMessage({kind:'surfaceHidden',hwnd:q.hwnd,owner:values()[0]});
              leavePointerWindow(tid,q.hwnd);
            }
            if (ok && q.command===GUI_SET_OWNER)
              postMessage({kind:'dwmCloakOwner',hwnd:q.hwnd,owner:q.arg});
            if (ok && q.command===GUI_RELEASE_WINDOW) {
              stopPresenting(pid,tid,q.hwnd);
              oleDropTargets.delete(q.hwnd);
              systemMenus.delete(q.hwnd);
              windowCursorDefaults.delete(q.hwnd);
              if (pointerWindow?.tid===tid && pointerWindow.hwnd===q.hwnd) pointerWindow=undefined;
              if (mouseTracks.get(tid)?.hwnd===q.hwnd) cancelMouseTrack(tid);
              const [owner,style,restored]=testOwnerModal ? values() : [];
              upDownChildren.delete(q.hwnd);
              childPositions?.delete(q.hwnd);
              forgetWindowGestures(q.hwnd);
              // Wine also removes pending input addressed to the destroyed
              // HWND. Its TSF hook can no longer consume these edit IDs.
              const service=textServices.get(tid);
              if (service) for (const [id,edit] of service.pending) if (edit.hwnd===q.hwnd) {
                service.pending.delete(id);
                service.units-=edit.text.length;
              }
              clearShell(pid,q.hwnd);
              postMessage({kind:'surfaceClosed',pid,hwnd:q.hwnd});
              if (owner) postMessage({kind:'windowStyle',tid,hwnd:owner,style});
              if (restored) postMessage({kind:'ownerModalFocus',pid,tid,hwnd:restored});
            }
            const result=values();
            if (q.command===GUI_ACTIVATE) clickFocus.activated(tid,q.hwnd,ok && q.arg);
            if (ok && q.command===GUI_SET_FOREGROUND_WINDOW) clickFocus.cancel();
            if (ok && (q.command===GUI_BEGIN_WINDOW_DESTROY || q.command===GUI_RELEASE_WINDOW))
              clickFocus.cancel(q.hwnd);
            if (ok && q.command===GUI_RECORD_WINDOW_FRAME) {
              publishScrollbar(tid,q.hwnd,0);
              publishScrollbar(tid,q.hwnd,1);
            }
            respond(caller,ok ? 0 : 1,result);
          }
        } else if (q.op === 'waitableTimer') {
          if (q.action===WAITABLE_TIMER_CREATE) {
            if (typeof q.name!=='string' || q.name.length>32767 || ![0,1].includes(q.manual) || ![0,1].includes(q.inherit))
              return respond(caller,0xc000000d);
            const name=new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),q.name.length);
            for (let i=0;i<q.name.length;i++) name[i]=q.name.charCodeAt(i);
            const status=server.createWaitableTimer(tid,q.access,q.inherit,q.manual,q.name.length);
            respond(caller,status,values());
          } else if (q.action===WAITABLE_TIMER_SET || q.action===WAITABLE_TIMER_CANCEL) {
            const cancel=q.action===WAITABLE_TIMER_CANCEL;
            if (!cancel && (typeof q.expire!=='bigint' || q.expire!==BigInt.asIntN(64,q.expire) ||
                q.period!==(q.period>>>0))) return respond(caller,0xc000000d);
            const status=server.changeWaitableTimer(tid,q.handle,cancel,q.expire ?? 0n,q.period ?? 0);
            pollTimeouts();
            respond(caller,status);
          } else respond(caller,0xc000000d);
        } else if (q.op === 'nativeAlpcExchange') {
          if (q.capacity<0 || q.capacity>65535 || (q.capacity && q.output?.byteLength!==q.capacity) ||
              (q.input && (!(q.input instanceof Uint8Array) || q.input.length>65535)))
            return respond(caller,0xc000000d);
          const portBuffer=()=>new Uint8Array(server.memory.buffer,server.alpcMessageBuffer());
          if (q.input) portBuffer().subarray(0,q.input.length).set(q.input);
          const start=performance.now();
          const remaining=()=>{
            if (q.deadline>=0n) return q.deadline;
            const elapsed=BigInt(Math.trunc((performance.now()-start)*10000));
            const relative=q.deadline+elapsed;
            return relative<0n ? relative : 0n;
          };
          const waitForPort=(handle,reply) => {
            new Uint32Array(server.memory.buffer,server.multipleWaitHandles(),1)[0]=handle;
            wait(caller,server.waitMultiple(tid,1,0,0,remaining()),reply);
          };
          const deliver=(status,handle,size,contextLow=0,contextHigh=0) => {
            if (!status && q.output && size<=q.capacity)
              new Uint8Array(q.output,0,size).set(portBuffer().subarray(0,size));
            respond(caller,status,[handle,size,contextLow,contextHigh]);
          };
          if (q.operation===0) {
            if (typeof q.name!=='string' || q.name.length>32767 || !q.input)
              return respond(caller,0xc000000d);
            const name=new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),q.name.length);
            for (let i=0;i<q.name.length;i++) name[i]=q.name.charCodeAt(i);
            const status=server.connectAlpcPort(tid,q.name.length,q.attrs,q.input.length,q.maximum,Number(q.context));
            if (status) return respond(caller,status);
            const handle=values()[0];
            waitForPort(handle,wakeStatus=>{
              const result=wakeStatus || server.finishAlpcConnect(tid,handle);
              if (result) server.call(tid,RPC_OBJECT_CLOSE,handle,0);
              deliver(result,result ? 0 : handle,q.capacity ? 40 : 0);
            });
          } else if (q.operation===1) {
            if (q.input?.length!==40) return respond(caller,0xc000000d);
            const status=server.acceptAlpcPort(tid,q.handle,q.attrs,q.flags,q.context,q.maximum);
            deliver(status,status ? 0 : values()[0],0);
          } else if (q.operation===3) {
            if (q.input?.length!==40) return respond(caller,0xc000000d);
            respond(caller,server.identifyAlpcClient(tid,q.handle));
          } else if (q.operation===2) {
            if (q.input) {
              const status=server.sendAlpcMessage(tid,q.handle,q.flags,q.input.length);
              if (status) return respond(caller,status);
            }
            if (!q.attrs) return deliver(0,0,0);
            const sync=q.flags&0x20000;
            const read=(error=0)=>{
              const status=server.receiveAlpcMessage(tid,q.handle,q.capacity,sync,error);
              if (status===pendingStatus) waitForPort(q.handle,s => { if (s) return respond(caller,s); read(); });
              else {
                const [size,low,high,sequence]=values();
                deliver(status,sequence,size,low,high);
              }
            };
            if (sync) wait(caller,server.waitAlpcReply(tid,q.handle,remaining()),read);
            else read();
          } else respond(caller,0xc000000d);
        } else if (q.op === 'nativeAlpcPort') {
          let status;
          if (q.operation===0 && typeof q.name==='string' && q.name.length<=32767) {
            const name=new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),q.name.length);
            for (let i=0;i<name.length;i++) name[i]=q.name.charCodeAt(i);
            status=server.createAlpcPort(tid,q.attrs,q.flags,q.maximum,q.name.length);
          } else if (q.operation===1) status=server.disconnectAlpcPort(tid,q.handle,q.flags);
          else if (q.operation===2) status=server.queryAlpcPort(tid,q.handle);
          else status=0xc000000d;
          respond(caller,status,values());
        } else if (q.op==='queueUserApc') {
          respond(caller,server.queueUserApc(tid,q.handle,q.routine,q.a,q.b,q.c));
          pollTimeouts();
        } else if (q.op==='takeUserApc') {
          const packet=server.takeUserApc(tid);
          if (packet) new Uint8Array(q.data).set(new Uint8Array(server.memory.buffer,packet,32));
          respond(caller,packet ? 0 : 1);
        } else if (q.op === 'nativeIoCompletion') {
          if (q.operation===0 || q.operation===1) {
            const status=server.createIoObject(tid,q.operation,q.handle,q.flags,q.second);
            respond(caller,status,values());
          } else if (q.operation===2) {
            respond(caller,server.postIoCompletion(tid,q.handle,q.second,q.key,q.value,q.flags,q.info));
          } else if (q.operation===3 && q.count>0 && q.count<=64 &&
                     q.records instanceof SharedArrayBuffer && q.records.byteLength===q.count*32) {
            const deliver=(status,count) => {
              if (!status) new Uint8Array(q.records,0,count*32).set(
                new Uint8Array(server.memory.buffer,server.completionEntries(),count*32));
              respond(caller,status,[status ? 0 : count]);
            };
            const status=server.takeIoCompletion(tid,q.handle,q.count,q.flags);
            const [count,waitHandle]=values();
            if (status!==pendingStatus) deliver(status,count);
            else if (!q.timeout) deliver(0x102,0);
            else wait(caller,server.waitIoCompletion(tid,waitHandle,q.timeout,q.flags),status=>{
              deliver(status || server.takeThreadIoCompletion(tid),1);
            });
          } else if (q.operation===4) {
            const status=server.createWaitPacket(tid,q.handle,q.flags);
            respond(caller,status,values());
          } else if (q.operation===5) {
            respond(caller,server.cancelWaitPacket(tid,q.handle,q.flags));
          } else if (q.operation===6) {
            const status=server.associateWaitPacket(tid,q.handle,q.flags,q.second,q.key,q.value,Number(q.timeout),q.info);
            respond(caller,status,values());
          } else respond(caller,0xc000000d);
        } else if (q.op === 'querySyncName') {
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==65534)
            return respond(caller,0xc000000d);
          const status=server.querySyncName(tid,q.handle);
          if (status) return respond(caller,status);
          const [chars]=values(1);
          new Uint16Array(q.buffer).set(new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),chars));
          respond(caller,0,[chars]);
        } else if (q.op === 'nativeJob') {
          const length=Math.min(q.size>>>0,GUEST_JOB_CAPACITY);
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==length)
            return respond(caller,0xc000000d);
          const ptr=server.jobBuffer();
          if (q.operation===5) new Uint8Array(server.memory.buffer,ptr,length).set(new Uint8Array(q.buffer));
          const status=server.jobAction(tid,q.operation,q.handle,q.argument,q.size);
          const [bytes]=values(1);
          if (q.operation===4 && (!status || status===0x105) && bytes<=length)
            new Uint8Array(q.buffer).set(new Uint8Array(server.memory.buffer,ptr,bytes));
          if (q.operation===3 && !status) drainJobExits();
          respond(caller,status,[bytes]);
        } else if (q.op === 'nativeSyncObject') {
          if (typeof q.name!=='string' || q.name.length>32767) return respond(caller,0xc000000d);
          const name=new Uint16Array(server.memory.buffer,server.mutantNameBuffer(),q.name.length);
          for(let i=0;i<q.name.length;i++)name[i]=q.name.charCodeAt(i);
          const status=q.kind===0 ? server.createMutant(tid,q.root,q.access,q.flags,q.initial,q.name.length)
            : q.kind===1 ? server.openSemaphore(tid,q.root,q.access,q.flags,q.name.length)
            : q.kind===2 ? server.createSemaphore(tid,q.root,q.access,q.flags,q.initial,q.max,q.name.length)
            : q.kind===3 ? server.createNamedEvent(tid,q.root,q.access,q.flags,q.initial,q.max,q.name.length)
            : q.kind===4 ? server.openEvent(tid,q.root,q.access,q.flags,q.name.length)
            : q.kind===5 ? server.openMutant(tid,q.root,q.access,q.flags,q.name.length)
            : q.kind===7 || q.kind===8 ? server.jobObject(tid,q.kind===8,q.root,q.access,q.flags,q.name.length)
            : 0xc000000d;
          respond(caller,status,values());
        } else if (q.op === 'nativeWaitMultiple') {
          const objects=q.objects;
          if (!Array.isArray(objects) || !objects.length || objects.length>64) return respond(caller,0xc00000ef);
          new Uint32Array(server.memory.buffer,server.multipleWaitHandles(),objects.length).set(objects);
          wait(caller,server.waitMultiple(tid,objects.length,q.all,q.alertable,q.timeout),s => respond(caller,s));
        } else if (q.op === 'waitPair') {
          wait(caller,server.waitPair(tid,q.changed,q.object,q.timeout),s => respond(caller,s));
        } else if (q.op === 'windowGesture') {
          const {handle,action,flags,buffer}=q;
          if (!Number.isInteger(handle) || handle<=0 || handle>0xffffffff) return respond(caller,6);
          if (action===GESTURE_CONFIGURE) {
            if ((flags&~6) || !ownsLiveWindow(pid,tid,handle)) return respond(caller,1400);
            const previous=gestureTargets.get(handle);
            if (flags && !previous) gestureTargets.set(handle,{pid,tid,instance:0,pending:0});
            else if (!flags && previous) previous.instance=0;
            if (previous || flags) postMessage({kind:'gestureConfig',hwnd:handle,flags});
            if (!flags && previous) {
              previous.disabled=true;
              if (!previous.pending) gestureTargets.delete(handle);
            } else if (previous) previous.disabled=false;
            return respond(caller,0);
          }
          const packet=gesturePackets.get(handle);
          if (packet?.pid!==pid || packet.tid!==tid) return respond(caller,6);
          if (action===GESTURE_READ && buffer instanceof SharedArrayBuffer && buffer.byteLength===24) {
            new Uint32Array(buffer).set(packet.info);
          } else if (action===GESTURE_CLOSE) {
            gesturePackets.delete(handle);
            const target=gestureTargets.get(packet.hwnd);
            if (target && !--target.pending && target.disabled) gestureTargets.delete(packet.hwnd);
          } else return respond(caller,87);
          respond(caller,0);
        } else if (q.op === 'getWindowRegion') {
          const status=server.getWindowRegion(tid,q.hwnd);
          if (status) return respond(caller,status);
          const [count]=values();
          if (!(q.buffer instanceof SharedArrayBuffer) || count>GUEST_WINDOW_REGION_LIMIT ||
              q.buffer.byteLength<count*16) return respond(caller,87);
          new Int32Array(q.buffer).set(new Int32Array(server.memory.buffer,server.windowRegionBuffer(),4*count));
          respond(caller,0,[count]);
        } else if (q.op === 'setWindowRegion') {
          const {rects,hwnd,redraw}=q;
          if (!Array.isArray(rects) || rects.length%4 || rects.length>GUEST_WINDOW_REGION_LIMIT*4 ||
              !rects.every(n=>n===(n|0))) return respond(caller,87);
          new Int32Array(server.memory.buffer,server.windowRegionBuffer(),rects.length).set(rects);
          const error=server.setWindowRegion(tid,hwnd,rects.length/4,!!redraw);
          if (error) return respond(caller,error);
          postMessage({kind:'windowRegion',hwnd,rects});
          respond(caller,0);
        } else if (q.op === 'waitInputIdle') {
          if (q.handle!==(q.handle>>>0) || q.timeout!==(q.timeout>>>0)) return respond(caller,0xc000000d);
          wait(caller,server.waitInputIdle(tid,q.handle,q.timeout),s=>respond(caller,s));
        } else if (q.op === 'waitMessageObjects') {
          if (!Array.isArray(q.handles) || q.handles.length>=64 ||
              ![q.timeout,q.mask,q.flags,...q.handles].every(n=>n===(n>>>0)))
            return respond(caller,0xc000000d);
          new Uint32Array(server.memory.buffer,server.messageWaitHandles(),q.handles.length).set(q.handles);
          wait(caller,server.waitMessageObjects(tid,q.handles.length,q.timeout,q.mask,q.flags),s=>respond(caller,s));
        } else if (q.op === 'processSnapshot') {
          if (!(q.buffer instanceof SharedArrayBuffer) || typeof q.base!=='bigint' ||
              (q.extended!==0 && q.extended!==1)) return respond(caller,0xc000000d);
          const status=server.processSnapshot(q.base,q.buffer.byteLength,q.extended)>>>0;
          const [size,ptr]=values();
          if (!status) new Uint8Array(q.buffer).set(new Uint8Array(server.memory.buffer,ptr,size));
          respond(caller,status,[size]);
        } else if (q.op === 'processImageName') {
          if (q.handle!==(q.handle>>>0) || q.size!==(q.size>>>0) || q.size>65534 || (q.size&1) ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==65534)
            return respond(caller,0xc000000d);
          const status=server.queryProcessImageName(tid,q.handle,q.size);
          const [length]=values(1);
          if (!status) {
            const count=Math.min(length,q.size);
            new Uint8Array(q.buffer,0,count).set(new Uint8Array(server.memory.buffer,server.processImageNameBuffer(),count));
          }
          respond(caller,status,[length]);
        } else if (q.op === 'threadDescription') {
          if (q.handle!==(q.handle>>>0) || q.size!==(q.size>>>0) || q.size>65534 || (q.size&1) ||
              (q.set!==true && q.set!==false) ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==65534)
            return respond(caller,0xc000000d);
          const staging=server.threadDescriptionBuffer();
          const data=new Uint8Array(server.memory.buffer,staging,65534);
          if(q.set) data.set(new Uint8Array(q.buffer,0,q.size));
          const status=server.threadDescription(tid,q.handle,q.set,q.size);
          const [count]=values(1);
          if(!status && !q.set && count<=q.size) new Uint8Array(q.buffer,0,count).set(data.subarray(0,count));
          respond(caller,status,[count]);
        } else if (q.op === 'processWorkingSet') {
          const status=server.processWorkingSet(tid,q.handle,+q.set,q.min,q.max,q.flags);
          respond(caller,status,status || q.set ? [] : values(4));
        } else if (q.op===RPC_PROCESS_HANDLE_COUNT) {
          const handles=q.buffer && new Uint32Array(q.buffer);
          let cursor=handles ? 1 : 0,used=0,pid;
          do {
            const status=server.call(tid,q.op,q.handle,cursor);
            if (status) return respond(caller,status);
            const [count,target,next]=values(3);
            if (handles && count && used<handles.length) {
              const n=Math.min(count,handles.length-used);
              handles.set(new Uint32Array(server.memory.buffer,server.activeHandles(),n),used);
            }
            pid=target;
            used+=count;
            cursor=next;
          } while (cursor);
          // Section handles live outside the Wine object table.
          for (const handle of endpoints.get(pid)?.sections.keys() ?? []) {
            if (handles && used<handles.length) handles[used]=handle;
            ++used;
          }
          respond(caller,handles && used>handles.length ? 0xc0000004 : 0,[used]);
        } else if (q.op === 'threadTimes') {
          if (!Number.isInteger(q.mode) || q.mode<0 || q.mode>3 ||
              !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==32)
            return respond(caller,0xc000000d);
          const status=server.call(tid,RPC_THREAD_TIMES,q.handle,q.mode);
          if (status) return respond(caller,status);
          const [createLow,createHigh,exitLow,exitHigh,targetTid,targetPid,userLow,userHigh]=values(8);
          const pair=(low,high)=>BigInt(low)|(BigInt(high)<<32n);
          // Bit 0 selects the process, bit 1 selects cycles instead of time.
          const slot=q.mode>>1;
          const live=exitLow || exitHigh ? undefined : endpoints.get(targetPid)?.workers;
          let count=pair(userLow,userHigh);
          if (q.mode&1) {
            for (const worker of live?.values() ?? []) {
              if (worker.timeFinal) continue;
              count+=Atomics.load(worker.userTime,slot)-(worker.creditedTime?.[slot] ?? 0n);
            }
          } else {
            const target=live?.get(targetTid);
            if (target) count=Atomics.load(target.userTime,slot);
          }
          if (slot) {
            new BigUint64Array(q.buffer)[0]=count;
            return respond(caller,0);
          }
          // The emulator schedules guest user code. There is no guest kernel CPU scheduler.
          new BigUint64Array(q.buffer).set([pair(createLow,createHigh),pair(exitLow,exitHigh),0n,count]);
          respond(caller,0);
        } else if (q.op===RPC_CHILD_MEMORY) {
          const status=server.call(tid,q.op,q.handle,q.operation);
          if (status) return respond(caller,status);
          const child=endpoints.get(values()[0]);
          const target=child?.workers.get(child.tid);
          if (!target?.startupCaller || target.creator!==endpoint || target.memoryRequest)
            return respond(caller,0xc00000bb);
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength<CHILD_MEMORY_HEADER ||
              q.buffer.byteLength>target.startupMemory.byteLength) return respond(caller,0xc000000d);
          target.memoryRequest={caller,buffer:q.buffer};
          new Uint8Array(target.startupMemory).set(new Uint8Array(q.buffer));
          respond(target.startupCaller,0xc0,[q.operation,q.buffer.byteLength]);
        } else if (q.op==='childMemoryDone') {
          const request=worker.memoryRequest;
          if (!request) return respond(caller,0xc000000d);
          worker.memoryRequest=undefined;
          if (!q.status) new Uint8Array(request.buffer).set(new Uint8Array(worker.startupMemory,0,request.buffer.byteLength));
          respond(request.caller,q.status);
          if (worker.resumeStatus!==undefined) worker.completeStartup(worker.resumeStatus);
        } else if (q.op===RPC_SET_THREAD_TOKEN || q.op===RPC_GET_THREAD_TOKEN) {
          const status=server.call(tid,q.op,q.handle,0);
          if (status) return respond(caller,status);
          const [targetPid,targetTid]=values(2);
          const initial=endpoints.get(targetPid)?.workers.get(targetTid)?.initialToken;
          if (!initial) return respond(caller,0xc00000bb);
          if (q.op===RPC_GET_THREAD_TOKEN) {
            const level=Atomics.load(new Uint32Array(initial,0,1),0);
            if (!level) return respond(caller,0xc000007c);
            if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength>initial.byteLength-4)
              return respond(caller,0xc000000d);
            new Uint8Array(q.buffer).set(new Uint8Array(initial,4,q.buffer.byteLength));
            return respond(caller,0,[level]);
          }
          if (q.level<0 || q.level>3 || (q.level && (!(q.data instanceof Uint8Array) ||
              q.data.length>initial.byteLength-4))) return respond(caller,0xc000000d);
          if (q.level) new Uint8Array(initial,4).set(q.data);
          Atomics.store(new Uint32Array(initial,0,1),0,q.level);
          respond(caller,0);
        } else if (q.op===RPC_OBJECT_INFO) {
          if (q.timeout===2 && (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==120))
            return respond(caller,0xc000000d);
          const status=server.call(tid,q.op,q.handle,q.timeout);
          if (!status && q.timeout===2)
            new Uint8Array(q.buffer).set(new Uint8Array(server.memory.buffer,server.objectType(),120));
          respond(caller,status,values());
        } else if (q.op===RPC_FILE_OBJECT) {
          if ((q.handle&0xf0000003)===0x50000003) {
            const info=pipes.queryObject(pid,q.handle,q.timeout);
            return respond(caller,info ? 0 : 0xc0000008,info);
          }
          if (!data.hostFiles) {
            const file=openFiles.get(q.handle);
            if (!file) return respond(caller,0xc0000008);
            if (q.timeout===16) return respond(caller,0,[file.fileMode]);
            const n=openFiles.size;
            return respond(caller,0,q.timeout===2 ? [n,n,n,n] : [0x120089,1,1,0]);
          }
          const request={op:'fileObject',handle:q.handle,kind:q.timeout};
          const reply=await requestHost({kind:'fileOperation',fileOwner:endpoint.fileOwner,request});
          respond(caller,reply.status ? 0xc0000008 : 0,reply.values);
        } else if (q.op===RPC_SECTION_REAP) {
          respond(caller,0,endpoint.sectionTable.reap());
        } else if (q.op===RPC_DUP_HANDLE) {
          const disk=(q.handle&0xf0000003)===0x40000001;
          if (disk || (q.handle&0xf0000003)===0x50000003) {
            if ((q.flags&~3) || (q.attributes&~2)) return respond(caller,0xc000000d);
            let status=server.call(tid,RPC_DUP_SOURCE_PROCESS,q.from,0);
            if (status) return respond(caller,status);
            const [from]=values(1);
            status=server.call(tid,RPC_DUP_SOURCE_PROCESS,q.to,0);
            if (status) return respond(caller,status);
            const [to]=values(1);
            if (!endpoints.has(from) || !endpoints.has(to)) return respond(caller,0xc0000008);
            if (disk) {
              if (!data.hostFiles) return respond(caller,0xc00000bb);
              // Only this path can construct a cross-process request for
              // the filesystem. Both process handles have been checked.
              const source=endpoints.get(from), target=endpoints.get(to);
              const request={op:'fileDuplicate',handle:q.handle,target:target.fileOwner,access:q.access,
                options:q.flags,inherit:!!(q.attributes&2)};
              const reply=await requestHost({kind:'fileOperation',fileOwner:source.fileOwner,request});
              if (!reply.status && (q.flags&1) && endpoints.get(from)===source)
                directoryReads?.close(from,q.handle);
              if (!reply.status && endpoints.get(from)===source && endpoints.get(to)===target)
                diskCompletions.duplicate(from,q.handle,to,reply.values[0],q.flags&1);
              const error=reply.status===5 ? 0xc0000022 : reply.status===4 ? 0xc0000017 : 0xc0000008;
              return respond(caller,reply.status ? error : 0,reply.values);
            }
            const [code,handle]=pipes.duplicate(from,to,q.handle,q.access,q.attributes,q.flags);
            return respond(caller,code,code ? [] : [handle]);
          }
          if ((q.handle&0xe0000003)===0x40000002) {
            if ((q.flags&~3) || (q.attributes&~2))
              return respond(caller,0xc00000bb);
            let status=server.call(tid,RPC_DUP_SOURCE_PROCESS,q.from,0);
            if (status) return respond(caller,status);
            const owner=endpoints.get(values()[0]);
            const source=owner?.sections.get(q.handle);
            if (!source) return respond(caller,0xc0000008);
            // A pseudo-handle source is closed by the caller in its own
            // address space. Remote sources may have live mapped views.
            if ((q.flags&1) && q.from!==0xffffffff) owner.sectionTable.retire(q.handle);
            status=server.call(tid,RPC_DUP_SOURCE_PROCESS,q.to,0);
            if (status) return respond(caller,status);
            const dest=endpoints.get(values()[0]);
            if (!dest) return respond(caller,0xc0000008);
            const access=(q.flags&2) || q.access===0x2000000 ? source.access : q.access;
            if (access&~source.access) return respond(caller,0xc0000022);
            while (dest.sections.has(dest.nextRemoteSection)) dest.nextRemoteSection+=4;
            if (dest.nextRemoteSection>=0x60000000) return respond(caller,0xc0000017);
            const handle=dest.nextRemoteSection;
            dest.nextRemoteSection+=4;
            dest.sectionTable.duplicate(handle,source,access,q.attributes>>1);
            return respond(caller,0,[handle]);
          }
          const status=server.duplicateObject(tid,q.from,q.handle,q.to,q.access,q.attributes,q.flags);
          const result=values(1);
          if (q.flags&1) drainJobExits();
          respond(caller,status,result);
        } else if (q.op===RPC_SECTION_PUBLISH || q.op===RPC_SECTION_IMPORT) {
          // A view stays in the broker. Never return the source Wasm memory
          // to another worker, even when a section is duplicated.
          if ((q.handle ? (q.handle & 0xe0000003)!==0x40000002 : q.op!==RPC_SECTION_PUBLISH || !q.bytes) ||
              (q.bytes!==null &&
              (!(q.bytes instanceof Uint8Array) || !(q.bytes.buffer instanceof SharedArrayBuffer) ||
                (q.bytes.byteOffset&3) || (q.bytes.length&4095) ||
                !q.bytes.length))) return respond(caller,0xc000000d);
          if (q.op===RPC_SECTION_PUBLISH) {
            endpoint.sectionTable.publish(q.handle,q.bytes,q.access,q.protection,q.attributes,q.flags);
            return respond(caller,0);
          }
          const status=server.call(tid,RPC_DUP_SOURCE_PROCESS,q.process,0);
          if (status) return respond(caller,status);
          const source=endpoints.get(values()[0])?.sections.get(q.handle);
          if (!source) return respond(caller,0xc0000008);
          // The sizing round trip has two DWORDs for the full byte length.
          // Return the handle metadata once the destination has supplied its frames.
          if (!q.bytes) return respond(caller,0,[source.object.size>>>0,Math.floor(source.object.size/2**32)]);
          if (!endpoint.sectionTable.importFrames(source,q.bytes)) return respond(caller,0xc000000d);
          respond(caller,0,[source.flags,source.access,source.protection,source.attributes]);
        } else if (q.op === 'ready') {
          worker.startupCaller=caller;
          worker.completeStartup=status=>{
            worker.startupCaller=worker.creator=worker.startupMemory=undefined;
            worker.initialToken=undefined;
            respond(caller,status);
          };
          wait(caller,server.ready(caller.tid),status=>{
            if (worker.memoryRequest) worker.resumeStatus=status;
            else worker.completeStartup(status);
          });
        } else {
          // A detached thread can lose its last reference inside kill_thread.
          // Account while its ID is still bound to this worker. The last
          // thread continues through process teardown and can accrue a delta.
          if (q.op===RPC_THREAD_EXIT) retainThreadTime(tid,worker);
          const status = server.call(caller.tid,q.op,q.handle,q.timeout);
          const result = values();
          if (q.op===RPC_THREAD_EXIT && !status && !result[0]) worker.timeFinal=true;
          if (!status && (q.op===RPC_PROCESS_SUSPEND || q.op===RPC_PROCESS_RESUME)) {
            const [targetPid]=result;
            const target=endpoints.get(targetPid);
            if (target) for (const [targetTid,{suspended:gate}] of target.workers) {
              const suspended=server.threadSuspended(targetPid,targetTid);
              if (Atomics.exchange(gate,0,suspended) && !suspended) Atomics.notify(gate,0);
            }
          }
          if (!status && (q.op===RPC_THREAD_SUSPEND || q.op===RPC_THREAD_RESUME)) {
            const [,targetTid,targetPid,suspended]=result;
            const gate=endpoints.get(targetPid)?.workers.get(targetTid)?.suspended;
            // Until the worker is launched, Wine's RPC_THREAD_START wait
            // observes the same count. Nested resumes keep the gate closed.
            if (gate && Atomics.exchange(gate,0,suspended) && !suspended) Atomics.notify(gate,0);
          }
          if (!status && q.op===RPC_TERMINATE_TARGET) drainJobExits();
          if (!status && (q.op===RPC_OBJECT_CLOSE || q.op===RPC_NATIVE_OBJECT_CLOSE)) {
            directoryChanges?.close(pid,q.handle);
            drainJobExits();
          }
          if (!status && q.op === RPC_PROCESS_TERMINATE) {
            for (const tid of endpoint.workers.keys()) if (tid !== caller.tid) {
              pending.delete(tid);
            }
          }
          wait(caller,status,s => respond(caller,s,result));
        }
      }
      start();
      function start(waitResult) {
        // A resumed thread has a fresh worker-local wait summary.
        if (waitResult) objectTimings?.restart(caller);
        endpoint.workers.set(tid,worker);
        worker.onerror = event => { event.preventDefault(); finish(endpoint, 0xc0000142, event.message); };
        worker.onmessage=receive;
        worker.postMessage({module:data.module, cpuCompiler, cpuExecution, releaseIdle, waitResult, pageIndex:pages.index, initialToken:worker.initialToken, startupMemory:worker.startupMemory,
          pagePromotions:data.tier2 ?? true, pageHeat:pages.heat,
          sectionPermit,sectionPages:endpoint.sectionTable.bitmap,nativeSectionPages:endpoint.sectionTable.nativePages,
          storedSectionPages:endpoint.sectionTable.storedPages,nativeSectionActivity,
          retiredSections:endpoint.sectionTable.pending,
          tickOrigin:performance.timeOrigin, frameClock, systemDllPaths, drawTarget, windowGeneration:windowGeneration.buffer,
          openALChannels:data.openALChannels,audioUpdates:endpoint.audioUpdates,
          inputSequence:endpoint.inputSequence, keyGeneration:keyGeneration.buffer, screenSize:data.screenSize, gamepadState:data.gamepadState, file:thread ? null : file, libraries:thread ? undefined : libraries, filesystemFirst:data.filesystemFirst, mailbox:caller.mailbox.buffer,drawSlot,
          drawSignal:drawBurst?.word,
          thread,userTime:worker.userTime.buffer, tracePulmu:data.tracePulmu,
          ...(testWineGdiMemory && !thread ? {testWineGdiMemory:true,wineGdiMemoryNamespace:1} : {}),
          suspended:worker.suspended, jitNotifications:worker.jitNotifications.buffer, imagePath:path, testGraphicsTransfer,testD3D11ReadbackFixture,testDxgiHwndFixture,runtimeD3D11,d3d11Status,runtimeD3D9,runtimeVulkan,testD3D9Fixture,testD3D9Index32Fixture,testD3D9IndexStripFixture,testD3D9ScissorFixture,testD3D9ViewportFixture,testD3D9ColorWriteFixture,testGraphicsSnapshots, testVisibleChildWindows:testVisibleChildWindows&&!thread,testUpDownFixture:!!upDownSha&&!thread,testEditTextInput:!!editSha&&!thread,testChildPositionFixture:testChildPositionFixture&&!thread,testModelessDialogFixture:!!modelessDialogSha&&!thread,
          // Registry-backed profiles apply independently of the DLL search policy.
          profileEnvironment:!parent && !thread && !!data.registryProvider, networkState:endpoint.networkState, networkOffline:!data.networkProvider, registryProvider:data.registryProvider, registryQueryPath:data.registryQueryPath, packageData, apiSetSchema:thread ? undefined : data.apiSetSchema, encoding:data.encoding, codePage:data.codePage, regionalSettings:data.regionalSettings, commandLine:command, cwd, childLaunch:thread ? undefined : childLaunch, pid, tid});
      }
    }
    try {
      if (inherit && data.hostFiles && (!handles.length || handles.some(h=>(h&0xf0000003)===0x40000001))) {
        // The filesystem owns the authoritative grant flags. Request a
        // snapshot before the new thread can open or close any handles.
        const reply=await requestHost({kind:'fileOperation',fileOwner:parent.owner.fileOwner,
          request:{op:'fileInherit',target:endpoint.fileOwner,handles}});
        if (endpoints.get(pid)!==endpoint) return;
        if (reply.status || endpoints.get(parent.owner.pid)!==parent.owner)
          return finish(endpoint,0xc0000008);
        for (const handle of reply.values)
          diskCompletions.duplicate(parent.owner.pid,handle,pid,handle,false);
      }
      launch(tid);
    } catch (error) { finish(endpoint,0xc0000142,String(error)); }
  }
  try {
    await spawn(null,rootPath,data.command,data.cwd);
  } catch (error) {
    postMessage({kind:'root', error:String(error)});
    postMessage({kind:'drained'});
  }
}

onmessage = ({data}) => {
  serve(data).catch(error => {
    postMessage({kind:'root', error:String(error)});
    postMessage({kind:'drained'});
  });
};

// Use one broker clock for the service and pending intervals. Capture
// the issuer at Wine's synchronous wake callback, before the completion
// microtask or the next request. Only the server's process and thread IDs
// and operation numbers enter the bounded summary. Never retain handles.
function createObjectTimings(now=()=>performance.now()) {
  const rows=new WeakMap();
  const watchers=new WeakMap();
  let current;
  return {
    enter(caller,op) {
      current={pid:caller.owner.pid,tid:caller.tid,op,started:now()};
    },
    leave(caller,pending,complete) {
      const {op,started}=current;
      current=undefined;
      const submitted=now();
      let group=rows.get(caller);
      if (!group) rows.set(caller,group=new Map());
      let total=group.get(op);
      if (!total) group.set(op,total={immediate:0,deferred:0,serviceMs:0,pendingMs:0,resumeMs:0,wakes:new Map()});
      total.serviceMs+=submitted-started;
      if (!pending) {
        ++total.immediate;
        return complete;
      }
      let trigger,woken;
      function finish(status) {
        const finished=now();
        ++total.deferred;
        const ms=(woken??finished)-submitted;
        total.pendingMs+=ms;
        total.resumeMs+=finished-(woken??finished);
        const source=trigger && status===0 ? trigger : undefined;
        const id=source ? source.pid+"/"+source.tid+"/"+source.op : "status/"+status;
        const key=total.wakes.size<64 || total.wakes.has(id) ? id : "other";
        let row=total.wakes.get(key);
        if (!row) {
          row={source:key,calls:0,ms:0,maxMs:0};
          total.wakes.set(key,row);
        }
        ++row.calls;
        row.ms+=ms;
        row.maxMs=Math.max(row.maxMs,ms);
        complete(status);
      }
      watchers.set(finish,()=>{ trigger=current; woken=now(); });
      return finish;
    },
    wake(complete) { watchers.get(complete)?.(); },
    restart(caller) { rows.delete(caller); },
    attach(caller,waits) {
      const group=rows.get(caller);
      if (!group || !waits) return;
      for (const row of waits) {
        if (!row.operation.startsWith("broker/")) continue;
        const total=group.get(Number(row.operation.slice(7)));
        if (total) row.broker={...total,wakes:Array.from(total.wakes.values(),item=>({...item}))};
      }
    },
  };
}

// Copy the four result words before another request can reuse the Wine
// result buffer. An immediate reply copies directly into the mailbox.
function createObjectRequest(server,pollTimeouts,wait,respond,pendingStatus,timings) {
  return function objectRequest(caller,op,handle,timeout) {
    const {tid,owner}=caller;
    if (!server.liveThread(owner.pid,tid)) return respond(caller,0xc000004b);
    pollTimeouts();
    timings?.enter(caller,op);
    if (op===RPC_EVENT_CHANGE || op===RPC_RELEASE_MUTANT || op===RPC_RELEASE_SEMAPHORE)
      owner.sectionTable.synchronize();
    const status=server.call(tid,op,handle,timeout);
    const view=new Uint32Array(server.memory.buffer,server.result(),4);
    if (status!==pendingStatus) {
      timings?.leave(caller,false);
      respond(caller,status,view);
      pollTimeouts();
      return;
    }
    const result=view.slice();
    const send=s=>respond(caller,s,result);
    wait(caller,status,timings ? timings.leave(caller,true,send) : send);
  };
}
