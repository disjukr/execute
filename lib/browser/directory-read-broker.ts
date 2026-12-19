import { createDirectoryWatchClient, DirectoryWatchError } from "./directory-watch-transport.ts";
import type { ExecuteDirectoryWatchEvent } from "./file-system.ts";

type Io = {
  address: bigint; event: number; skipPort: boolean;
  status: BigUint64Array; information: BigUint64Array; pages: Uint8Array[];
};
interface Request {
  handle: number; count: number; filter: number; recursive: boolean; io: Io;
}
interface Completion {
  acquire(pid:number,tid:number,handle:number):number;
  release(pid:number,event:number,signal:boolean):void;
  post(pid:number,handle:number,address:bigint,status:number,length:number):void;
}
type Pending={tid:number; event:number; count:number; io:Io};
type Watch={
  pid:number; handle:number; prefix:string; filter:number; recursive:boolean;
  abort:AbortController; capacity:number; size:number; queue:Uint8Array[];
  pending?:Pending; failed?:boolean;
};
const canceled=0xc0000120, rescan=new Uint8Array();
const fileName=1, directoryName=2, lastWrite=0x10;

// Emit complete FILE_NOTIFY_INFORMATION records. The two sides of a
// rename are adjacent, even if another guest write arrives in between.
function encode(w:Watch,change:ExecuteDirectoryWatchEvent) {
  if (change.kind==="rescan") return rescan;
  const filter=change.kind==="changed" ? change.changes ?? lastWrite :
    change.entryKind==="directory" ? directoryName : change.entryKind==="file" ? fileName : fileName|directoryName;
  if (!(filter&w.filter)) return;
  const records:[number,string][]=change.kind==="renamed" ? [[4,change.from],[5,change.to]] :
    [[change.kind==="added" ? 1 : change.kind==="removed" ? 2 : 3,change.path]];
  let total=0;
  const parts=records.map(([action,path])=>{
    const name=path.slice(w.prefix.length);
    const bytes=(12+2*name.length+3)&~3;
    total+=bytes;
    return {action,name,bytes};
  });
  if (total>w.capacity-w.size) return rescan;
  const out=new Uint8Array(total), view=new DataView(out.buffer);
  let pos=0;
  for (const {name,action,bytes} of parts) {
    view.setUint32(pos,pos+bytes<total ? bytes : 0,true);
    view.setUint32(pos+4,action,true);
    view.setUint32(pos+8,name.length*2,true);
    for (let i=0;i<name.length;i++) view.setUint16(pos+12+i*2,name.charCodeAt(i),true);
    pos+=bytes;
  }
  return out;
}

function valid(q:Request) {
  const {io,count,filter}=q;
  const word=(field:BigUint64Array)=>field instanceof BigUint64Array &&
    field.length===1 && field.buffer instanceof SharedArrayBuffer;
  return Number.isInteger(count) && count>0 && count<=16*1024*1024 &&
    Number.isInteger(filter) && filter>0 && filter<=0x17f && !(filter&~0x17f) &&
    typeof q.recursive==="boolean" && io && typeof io.address==="bigint" &&
    io.address>0n && word(io.status) && word(io.information) &&
    Array.isArray(io.pages) && io.pages.every(page=>page instanceof Uint8Array &&
        page.buffer instanceof SharedArrayBuffer) && io.pages.reduce((n,page)=>n+page.length,0)===count;
}

export function directoryReadBroker(client:ReturnType<typeof createDirectoryWatchClient>, events:Completion) {
  const watches=new Map<string,Watch>();
  const id=(pid:number,handle:number)=>pid+"/"+handle;
  function complete(w:Watch,status:number) {
    const pending=w.pending;
    if (!pending) return;
    const {io,event,count}=pending;
    w.pending=undefined;
    let length=0;
    if (!status && w.size<=count) {
      let current=0, offset=0;
      for (let i=0;i<w.queue.length;i++) {
        const packet=w.queue[i];
        if (i+1<w.queue.length) {
          // Relink the final record (possibly the second half of a rename).
          const view=new DataView(packet.buffer);
          const last=view.getUint32(0,true);
          view.setUint32(last,packet.length-last,true);
        }
        for (let p=0;p<packet.length;) {
          const page=io.pages[current];
          const n=Math.min(packet.length-p,page.length-offset);
          page.set(packet.subarray(p,p+n),offset);
          p+=n;
          offset+=n;
          if (offset===page.length) { current++; offset=0; }
        }
      }
      length=w.size;
    }
    w.queue.length=w.size=0;
    Atomics.store(io.information,0,BigInt(length));
    Atomics.store(io.status,0,BigInt(status));
    if (event) events.release(w.pid,event,true);
    if (!io.skipPort) events.post(w.pid,w.handle,io.address,status,length);
  }

  async function pump(w:Watch, changes:AsyncIterable<ExecuteDirectoryWatchEvent>) {
    try {
      for await (const change of changes) {
        if (w.abort.signal.aborted) return;
        if (w.queue[0]===rescan) continue;
        const packet=encode(w,change);
        if (!packet) continue;
        if (!packet.length || w.queue.length>=1024) {
          w.queue=[rescan];
          w.size=0;
        } else {
          w.queue.push(packet);
          w.size+=packet.length;
        }
        complete(w,0);
      }
    } catch { /* Signal a failed or disconnected provider to the waiter. */ }
    if (!w.abort.signal.aborted) {
      w.failed=true;
      complete(w,canceled);
    }
  }
  function close(pid:number,handle:number) {
    const key=id(pid,handle), w=watches.get(key);
    if (!w) return;
    watches.delete(key);
    w.abort.abort();
    complete(w,canceled);
  }
  function release(pid:number) {
    for (const w of watches.values()) if (w.pid===pid) close(pid,w.handle);
  }
  function cancel(pid:number,tid:number,handle:number,address:bigint,own:boolean) {
    const w=watches.get(id(pid,handle));
    if (!w?.pending || (own && w.pending.tid!==tid) || (address && w.pending.io.address!==address))
      return 1168;
    complete(w,canceled);
    return 0;
  }
  async function read(pid:number,tid:number,q:Request,path:string) {
    if (!valid(q)) return 87;
    const {handle,filter,recursive,count,io}=q;
    const key=id(pid,handle);
    let w=watches.get(key);
    if (w?.failed) return 995;
    if (w && (w.pending || w.recursive!==recursive || w.filter!==filter)) return 87;
    const event=io.event ? events.acquire(pid,tid,io.event) : 0;
    if (io.event && !event) return 6;
    const pending={tid,event,io,count};
    if (w) {
      w.pending=pending;
      if (w.queue.length) complete(w,0);
      return 0;
    }
    const abort=new AbortController();
    const prefix=path.endsWith("\\") ? path : path+"\\";
    w={pid,handle,prefix,filter,recursive,abort,capacity:count,size:0,queue:[],pending};
    watches.set(key,w);
    try {
      const changes=await client.watchDirectory(pid,path,{signal:abort.signal,...(recursive?{recursive:true as const}:{})});
      if (abort.signal.aborted) { await changes.return?.();return 0; }
      void pump(w,changes);
      return 0;
    } catch (error) {
      if (abort.signal.aborted) return 0;
      watches.delete(key);
      if (!w.pending) return 0;
      if (event) events.release(pid,event,false);
      return error instanceof DirectoryWatchError && error.status==="unsupported" ? 50 : 5;
    }
  }
  return {read,close,release,cancel};
}
