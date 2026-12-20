import type {ExecuteDirectoryWatchEvent, ExecuteDirectoryWatchOptions, ExecuteFileSystem} from "./file-system.ts";
import {guestDirectoryWatches, isWatchId, type DirectoryWatchRequest, type DirectoryWatchReply,
  type DirectoryWatchStatus} from "./guest-directory-watches.ts";

export class DirectoryWatchError extends Error {
  readonly status:Exclude<DirectoryWatchStatus,"ok">;
  constructor(status:Exclude<DirectoryWatchStatus,"ok">) {
    super("Directory watch: "+status);
    this.status=status;
  }
}

type Packet = {kind:"directoryWatchRequest"; transaction:number; pid:number; operation:DirectoryWatchRequest};
type Reply = {kind:"directoryWatchReply"; transaction:number; reply:DirectoryWatchReply};
const ended={done:true,value:undefined} as const;

function record(value:unknown): value is Record<string,unknown> {
  return !!value && typeof value==="object" && !Array.isArray(value);
}
function validRequest(operation:unknown):operation is DirectoryWatchRequest {
  return record(operation) && isWatchId(operation.id) &&
    (operation.action==="open" || operation.action==="read" || operation.action==="close");
}

/**
 * Attach to one privately transferred port from the trusted process-group
 * broker, never directly to a guest thread. That broker assigns PID and must
 * release watches as soon as a process exits. No watch is opened on attach.
 */
export function attachDirectoryWatchHost(port:MessagePort, fs:ExecuteFileSystem) {
  const broker=guestDirectoryWatches(fs);
  let closed=false, lastTransaction=0;
  const onMessage=({data}:MessageEvent<unknown>)=>{
    if (closed || !record(data) || data.kind!=="directoryWatchRequest" ||
        !isWatchId(data.transaction) || data.transaction<=lastTransaction) return;
    const transaction=lastTransaction=data.transaction;
    const respond=(reply:DirectoryWatchReply)=>{
      if (!closed) port.postMessage({kind:"directoryWatchReply",transaction,reply} satisfies Reply);
    };
    if (!isWatchId(data.pid) || !validRequest(data.operation)) {
      respond({status:"invalid"});
      return;
    }
    void broker.request(data.pid,data.operation).then(respond,()=>respond({status:"failed"}));
  };
  port.addEventListener("message",onMessage);
  port.start();
  function dispose() {
    if (closed) return;
    closed=true;
    broker.release();
    port.removeEventListener("message",onMessage);
    port.postMessage({kind:"directoryWatchEnded"});
  }
  return {releaseProcess: (pid:number)=>broker.release(pid), dispose};
}

/** Runs on the owning broker side of the port. Each returned iterator is single-use. */
export function createDirectoryWatchClient(port:MessagePort) {
  let disposed=false, transaction=0, nextWatch=0;
  const pending=new Map<number,(reply:DirectoryWatchReply)=>void>();
  const interests=new Set<(notify:boolean)=>void>();
  function dispose(notify=true) {
    if (disposed) return;
    for (const finish of interests) finish(notify);
    disposed=true;
    port.removeEventListener("message",onMessage);
    for (const resolve of pending.values()) resolve({status:"canceled"});
    pending.clear();
  }
  const onMessage=({data}:MessageEvent<unknown>)=>{
    if (!record(data)) return;
    if (data.kind==="directoryWatchEnded") { dispose(false); return; }
    if (data.kind!=="directoryWatchReply" || !isWatchId(data.transaction)) return;
    const resolve=pending.get(data.transaction);
    if (!resolve) return;
    pending.delete(data.transaction);
    const reply=data.reply as DirectoryWatchReply;
    resolve(reply ?? {status:"failed"});
  };
  port.addEventListener("message",onMessage);
  port.start();

  function request(pid:number,operation:DirectoryWatchRequest): Promise<DirectoryWatchReply> {
    if (disposed) return Promise.resolve({status:"canceled"});
    if (!isWatchId(transaction+1)) return Promise.resolve({status:"busy"});
    return new Promise(resolve=>{
      const id=++transaction;
      pending.set(id,resolve);
      try { port.postMessage({kind:"directoryWatchRequest",transaction:id,pid,operation} satisfies Packet); }
      catch { pending.delete(id); resolve({status:"failed"}); }
    });
  }

  return {
    async watchDirectory(pid:number,path:string,{signal,recursive}:ExecuteDirectoryWatchOptions):
      Promise<AsyncIterableIterator<ExecuteDirectoryWatchEvent>> {
      signal.throwIfAborted();
      if (!isWatchId(nextWatch+1)) throw new DirectoryWatchError("busy");
      const id=++nextWatch;
      let closed=false, events:ExecuteDirectoryWatchEvent[]=[];
      function finish(notify:boolean) {
        if (closed) return;
        closed=true;
        interests.delete(finish);
        signal.removeEventListener("abort",abort);
        events=[];
        if (notify) void request(pid,{action:"close",id});
      }
      const abort=()=>finish(true);
      interests.add(finish);
      signal.addEventListener("abort",abort,{once:true});
      const ready=await request(pid,{action:"open",id,path,...(recursive!==undefined ? {recursive} : {})});
      if (ready.status!=="ok" || closed) {
        finish(ready.status==="ok");
        signal.throwIfAborted();
        throw new DirectoryWatchError(ready.status==="ok" ? "canceled" : ready.status);
      }
      let tail:Promise<unknown>=Promise.resolve();
      async function pull():Promise<IteratorResult<ExecuteDirectoryWatchEvent>> {
        if (closed) return ended;
        if (!events.length) {
          const reply=await request(pid,{action:"read",id});
          if (closed) return ended;
          if (reply.status==="ended" || reply.status==="canceled") {
            finish(false);
            return ended;
          }
          if (reply.status!=="ok" || !reply.events?.length) {
            finish(true);
            throw new DirectoryWatchError(reply.status==="ok" ? "failed" : reply.status);
          }
          events=reply.events.reverse();
        }
        return {done:false,value:events.pop()!};
      }
      const iterator:AsyncIterableIterator<ExecuteDirectoryWatchEvent>={
        [Symbol.asyncIterator]() { return this; },
        next() {
          const reading=tail.then(pull);
          tail=reading.then(()=>{},()=>{});
          return reading;
        },
        async return() {
          // An async generator's return cannot interrupt an awaited next().
          finish(true);
          return ended;
        },
      };
      return iterator;
    },
    dispose,
  };
}
