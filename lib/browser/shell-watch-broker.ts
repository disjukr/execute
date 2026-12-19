import { createDirectoryWatchClient, DirectoryWatchError } from "./directory-watch-transport.ts";
import type { ExecuteDirectoryWatchEvent } from "./file-system.ts";

const invalidHandle=6, invalidParameter=87, operationAborted=995;
const watchedEvents=0x1|0x2|0x4|0x8|0x10|0x800|0x1000|0x2000|0x20000;
const updatedDir=0x1000, maxPath=259, maxWatches=64, maxReadyPackets=8;
type Owner = {pid:number; tid:number; hwnd:number};
type Notification = {event:number; paths:string[]; folder:boolean};
type Watch = Owner & {
  id:number; message:number; mask:number; path:string; abort:AbortController;
  ready:Promise<number>; packet:number; outstanding:Map<number,Notification>;
  resume?:()=>void;
};
type WatchServer = {
  alive(owner:Owner):boolean;
  post(owner:Owner, message:number, cookie:number):boolean;
};

function watchError(error:unknown) {
  if (!(error instanceof DirectoryWatchError)) return 5;
  switch (error.status) {
    case "unsupported": return 50;
    case "invalid": return invalidParameter;
    case "busy": return 170;
    case "canceled": return operationAborted;
    case "ended": return operationAborted;
    default: return 5;
  }
}
function notification(path:string, change:ExecuteDirectoryWatchEvent):Notification {
  const rescan:Notification={event:updatedDir,paths:[path],folder:true};
  if (change.kind==="rescan") return rescan;
  const folder=change.entryKind==="directory";
  if (change.kind==="renamed") {
    if (change.from.length>maxPath || change.to.length>maxPath || !change.entryKind) return rescan;
    return {event:folder ? 0x20000 : 0x1,paths:[change.from,change.to],folder};
  }
  if (change.path.length>maxPath || (change.kind!=="changed" && !change.entryKind)) return rescan;
  return {event:change.kind==="changed" ? 0x2000 : change.kind==="added" ? (folder ? 0x8 : 0x2) :
    (folder ? 0x10 : 0x4), paths:[change.path],folder};
}

export function shellWatchBroker(port:MessagePort, server:WatchServer, client=createDirectoryWatchClient(port)) {
  const watches=new Map<number,Watch>();
  // Also retains *metadata only* for an already-posted message that was
  // canceled before it could be dequeued. Repeated open/close cannot
  // flood the USER queue with more than maxWatches outstanding messages.
  const posted=new Map<number,{watch:Watch; payload?:Notification}>();
  // Only packets removed from the real owning window's queue can be locked.
  const delivered=new Map<number,Watch>();
  let nextWatch=0, nextPacket=0x7fffffff;
  const waitingForQueue=new Set<()=>void>();
  const owns=(w:Watch)=>watches.get(w.id)===w && !w.abort.signal.aborted && server.alive(w);

  function space() {
    if (posted.size>=maxWatches) return;
    for (const resume of waitingForQueue) resume();
    waitingForQueue.clear();
  }
  function close(w:Watch) {
    if (watches.get(w.id)!==w) return;
    watches.delete(w.id);
    w.abort.abort();
    w.resume?.();
    if (w.packet) {
      const pending=posted.get(w.packet);
      if (pending) pending.payload=undefined;
    }
    for (const cookie of w.outstanding.keys()) delivered.delete(cookie);
    w.outstanding.clear();
  }

  async function pump(w:Watch, iterator:AsyncIterable<ExecuteDirectoryWatchEvent>) {
    try {
      for await (const change of iterator) {
        if (!owns(w)) return;
        const payload=notification(w.path,change);
        if (!(w.mask&payload.event)) continue;
        while (owns(w) && posted.size>=maxWatches)
          await new Promise<void>(resolve=>{
            const wake=()=>{ waitingForQueue.delete(wake);w.abort.signal.removeEventListener("abort",wake);resolve(); };
            w.abort.signal.addEventListener("abort",wake,{once:true});
            waitingForQueue.add(wake);
          });
        if (!owns(w) || nextPacket===0xffffffff) return;
        const cookie=++nextPacket;
        if (!server.post(w,w.message,cookie)) return;
        posted.set(cookie,{watch:w,payload});
        w.packet=cookie;
        // The provider has its own bounded queue with explicit rescan on loss.
        // Do not manufacture additional USER messages before this dequeue.
        await new Promise<void>(resolve=>w.resume=resolve);
      }
    } catch { /* A failed stream stops. It is not a successful rescan. */ }
    finally { if (!owns(w)) close(w); }
  }

  function open(owner:Owner, options:{path:string; mask:number; message:number; recursive:boolean}) {
    if (!server.alive(owner)) return {status:invalidHandle};
    if (typeof options.path!=="string" || !options.path.length || options.path.length>maxPath ||
        !Number.isInteger(options.message) || options.message<0x400 || options.message>0xffff ||
        !Number.isInteger(options.mask) || !(options.mask&watchedEvents) ||
        typeof options.recursive!=="boolean") return {status:invalidParameter};
    if (watches.size>=maxWatches || nextWatch===0x7fffffff) return {status:170};
    const w:Watch={...owner,...options,id:++nextWatch,abort:new AbortController(),
      ready:Promise.resolve(operationAborted),packet:0,outstanding:new Map()};
    watches.set(w.id,w);
    w.ready=client.watchDirectory(w.pid,w.path,{signal:w.abort.signal,...(options.recursive ? {recursive:true as const} : {})})
      .then(iterator=>{
        if (!owns(w)) {void iterator.return?.();return operationAborted;}
        void pump(w,iterator);
        return 0;
      },err=>w.abort.signal.aborted ? operationAborted : watchError(err));
    return {status:0, id:w.id};
  }

  async function ready(pid:number,id:number) {
    const w=watches.get(id);
    // A registered SCNRT worker from the same process may wait for readiness.
    if (!w || w.pid!==pid) return invalidHandle;
    const status=await w.ready;
    if (status) close(w);
    return status;
  }
  function unsubscribe(pid:number,tid:number,id:number) {
    const w=watches.get(id);
    if (!w || w.pid!==pid || w.tid!==tid) return invalidHandle;
    close(w);
    return 0;
  }
  function dequeue(owner:Owner,message:number,cookie:number) {
    const item=posted.get(cookie);
    const w=item?.watch;
    if (!w || w.pid!==owner.pid || w.tid!==owner.tid || w.hwnd!==owner.hwnd || w.message!==message) return;
    posted.delete(cookie);
    space();
    w.packet=0;
    if (item.payload && owns(w)) {
      if (w.outstanding.size>=maxReadyPackets) {
        const oldest=w.outstanding.keys().next().value!;
        w.outstanding.delete(oldest);
        delivered.delete(oldest);
      }
      w.outstanding.set(cookie,item.payload);
      delivered.set(cookie,w);
    }
    w.resume?.();
    w.resume=undefined;
  }
  function read(pid:number,tid:number,cookie:number) {
    const w=delivered.get(cookie);
    if (!w || w.pid!==pid || w.tid!==tid || !owns(w)) return;
    const notification=w.outstanding.get(cookie);
    if (!notification) return;
    delivered.delete(cookie);
    w.outstanding.delete(cookie);
    return {...notification, watch:w.id};
  }
  function release(pid:number, tid?:number, hwnd?:number) {
    const owned=(w:Watch)=>w.pid===pid && (tid===undefined || w.tid===tid) &&
      (hwnd===undefined || w.hwnd===hwnd);
    for (const w of watches.values()) if (owned(w)) close(w);
    // USER purges posted messages when their HWND/thread/process is gone.
    for (const [cookie,item] of posted) if (owned(item.watch)) posted.delete(cookie);
    space();
  }
  return {open,ready,unsubscribe,dequeue,read,release};
}

// The unbundled process-family fixture uses the same private host port.
export { attachDirectoryWatchHost } from "./directory-watch-transport.ts";
export { createDirectoryWatchClient };
export { directoryChangeBroker } from "./directory-change-broker.ts";
export { directoryReadBroker } from "./directory-read-broker.ts";
