import type {ExecuteDirectoryWatchEvent, ExecuteFileSystem} from "./file-system.ts";

export type DirectoryWatchRequest =
  | {action:"open"; id:number; path:string; recursive?:true}
  | {action:"read" | "close"; id:number};
export type DirectoryWatchStatus = "ok" | "unsupported" | "invalid" | "busy" | "canceled" | "ended" | "failed";
export type DirectoryWatchReply = {status:DirectoryWatchStatus; events?:ExecuteDirectoryWatchEvent[]};
type Complete = (reply: DirectoryWatchReply) => void;
type Watch = {
  path:string;
  prefix:string;
  recursive:boolean;
  abort:AbortController;
  queue:ExecuteDirectoryWatchEvent[];
  queuedUnits:number;
  ready?:Complete;
  reader?:Complete;
  iterator?:AsyncIterator<ExecuteDirectoryWatchEvent>;
  terminal?:"ended" | "failed";
  closed:boolean;
};
const eventLimit=64, pathUnitLimit=65536, watchLimit=64, turnBudget=32;
const rescan={kind:"rescan"} as const;
export function isWatchId(value:unknown): value is number {
  return typeof value==="number" && Number.isSafeInteger(value) && value>0 && value<=0xffffffff;
}

/** Only normal, absolute drive paths can be scoped to the guest workspace. */
function watchPath(value:unknown) {
  if (typeof value!=="string" || value.length>32767) return;
  const path=value.replaceAll("/","\\");
  if (!/^[A-Za-z]:\\/.test(path)) return;
  const parts=path.slice(3).split("\\").filter(Boolean);
  if (parts.some(part=>part==="." || part===".." || /[:*?"<>|\x00-\x1f]/.test(part) ||
      /[. ]$/.test(part) || /^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³])(?: *\.|$)/i.test(part))) return;
  return path[0].toUpperCase()+":\\"+parts.join("\\");
}
function within(w:Watch, input:unknown) {
  const path=watchPath(input);
  if (!path || path.length<=w.prefix.length || path.slice(0,w.prefix.length).toLowerCase()!==w.prefix.toLowerCase()) return;
  const suffix=path.slice(w.prefix.length);
  if (!w.recursive && suffix.includes("\\")) return;
  return path;
}
function scoped(w:Watch, raw:unknown): ExecuteDirectoryWatchEvent | undefined {
  if (!raw || typeof raw!=="object") return;
  const value=raw as Record<string,unknown>;
  if (value.kind==="rescan") return rescan;
  const {entryKind}=value;
  const extra=entryKind==="file" || entryKind==="directory" ? {entryKind} as const : {};
  if (value.kind==="renamed") {
    const from=within(w,value.from), to=within(w,value.to);
    if (from && to) return {kind:"renamed",from,to,...extra};
    // One endpoint affected this watch, but exposing the other or guessing
    // what happened from a partial rename would be incorrect.
    if (from || to) return rescan;
  } else if (value.kind==="added" || value.kind==="removed" || value.kind==="changed") {
    const path=within(w,value.path);
    if (path && value.kind==="changed" && typeof value.changes==="number" &&
        Number.isInteger(value.changes) && value.changes>0 && value.changes<=0xfff)
      return {kind:"changed",path,changes:value.changes,...extra};
    if (path) return {kind:value.kind,path,...extra};
  }
}
function units(event:ExecuteDirectoryWatchEvent) {
  return event.kind==="rescan" ? 0 : event.kind==="renamed" ? event.from.length+event.to.length : event.path.length;
}
function enqueue(w:Watch, event:ExecuteDirectoryWatchEvent) {
  if (w.queue[0]?.kind==="rescan") return;
  const last=w.queue.at(-1);
  if (event.kind==="changed" && last?.kind==="changed" && last.path===event.path && last.entryKind===event.entryKind) {
    // Keep all affected notification filters when coalescing adjacent
    // events. A provider without a mask reports ordinary content changes.
    if (last.changes!==undefined || event.changes!==undefined)
      last.changes=(last.changes ?? 0x10)|(event.changes ?? 0x10);
    return;
  }
  const cost=units(event);
  if (event.kind==="rescan" || w.queue.length===eventLimit || w.queuedUnits+cost>pathUnitLimit) {
    w.queue=[rescan];
    w.queuedUnits=0;
  } else {
    w.queue.push(event);
    w.queuedUnits+=cost;
  }
}
function drain(w:Watch): DirectoryWatchReply {
  const events=w.queue;
  w.queue=[];
  w.queuedUnits=0;
  return {status:"ok",events};
}
function returnIterator(iterator:Watch["iterator"]) {
  try { void Promise.resolve(iterator?.return?.()).catch(()=>{}); } catch { /* a broken provider must not block teardown */ }
}

/** One instance per Execute desktop. Only the owning broker should assign pid. */
export function guestDirectoryWatches(fs:ExecuteFileSystem) {
  const watches=new Map<number,Map<number,Watch>>();
  // IDs on this channel identify process lifetimes, even if Wine reuses a PID.
  const exited=new Set<number>();
  let disposed=false, count=0;

  function remove(pid:number,id:number,w:Watch) {
    const owned=watches.get(pid);
    if (owned?.get(id)!==w) return;
    owned.delete(id);
    --count;
    if (!owned.size) watches.delete(pid);
  }
  function stop(pid:number,id:number,w:Watch,status:"canceled" | "failed" | "ended") {
    if (w.closed) return;
    w.closed=true;
    remove(pid,id,w);
    w.abort.abort();
    const {ready,reader,iterator}=w;
    w.ready=w.reader=w.iterator=undefined;
    w.queue=[];
    w.queuedUnits=0;
    ready?.({status});
    reader?.({status});
    returnIterator(iterator);
  }
  function flush(pid:number,id:number,w:Watch) {
    if (!w.reader) return;
    if (w.queue.length) {
      const reader=w.reader;
      w.reader=undefined;
      reader(drain(w));
    } else if (w.terminal) stop(pid,id,w,w.terminal);
  }

  async function pump(pid:number,id:number,w:Watch) {
    let iterator:Watch["iterator"];
    try {
      const source=await fs.watchDirectory!(w.path,{
        signal:w.abort.signal,...(w.recursive ? {recursive:true as const} : {}),
      });
      iterator=source[Symbol.asyncIterator]();
      if (w.closed) {
        returnIterator(iterator);
        return;
      }
      if (!iterator || typeof iterator.next!=="function") throw Error("Invalid directory watch iterator");
      w.iterator=iterator;
      const ready=w.ready;
      w.ready=undefined;
      ready?.({status:"ok"});
      for (let seen=0;!w.closed;) {
        const result=await iterator.next();
        if (w.closed) break;
        if (result.done) {
          w.terminal="ended";
          w.iterator=undefined; // the provider already closed naturally
          flush(pid,id,w);
          break;
        }
        const event=scoped(w,result.value);
        if (event) {
          enqueue(w,event);
          flush(pid,id,w);
        }
        // Immediate iterators must not starve teardown messages or repaint.
        if (++seen===turnBudget) {
          seen=0;
          await new Promise<void>(resolve=>setTimeout(resolve,0));
        }
      }
    } catch {
      if (w.closed) return;
      if (w.ready) stop(pid,id,w,"failed");
      else {
        w.terminal="failed";
        w.queue=[];
        w.queuedUnits=0;
        w.abort.abort();
        returnIterator(w.iterator);
        w.iterator=undefined;
        flush(pid,id,w);
      }
    }
  }

  async function request(pid:number,q:DirectoryWatchRequest): Promise<DirectoryWatchReply> {
    if (disposed || exited.has(pid)) return {status:"canceled"};
    if (!isWatchId(pid) || !isWatchId(q?.id)) return {status:"invalid"};
    const existing=watches.get(pid)?.get(q.id);
    if (q.action==="open") {
      if (!fs.watchDirectory) return {status:"unsupported"};
      const path=watchPath(q.path);
      if (!path || (q.recursive!==undefined && q.recursive!==true) || existing) return {status:"invalid"};
      if (count===watchLimit) return {status:"busy"};
      const owned=watches.get(pid) ?? new Map<number,Watch>();
      const prefix=path.endsWith("\\") ? path : path+"\\";
      const w:Watch={path,prefix,recursive:q.recursive===true,abort:new AbortController(),
        queue:[],queuedUnits:0,closed:false};
      owned.set(q.id,w);
      watches.set(pid,owned);
      ++count;
      return new Promise(resolve=>{
        w.ready=resolve;
        void pump(pid,q.id,w);
      });
    }
    if (!existing) return {status:"invalid"};
    if (q.action==="close") {
      stop(pid,q.id,existing,"canceled");
      return {status:"ok"};
    }
    if (q.action!=="read") return {status:"invalid"};
    if (existing.ready || existing.reader) return {status:"busy"};
    if (existing.queue.length) return drain(existing);
    if (existing.terminal) {
      const status=existing.terminal;
      stop(pid,q.id,existing,status);
      return {status};
    }
    return new Promise(resolve=>{existing.reader=resolve;});
  }

  return {
    request,
    release(pid?:number) {
      if (pid===undefined) { disposed=true; exited.clear(); }
      else if (!disposed) exited.add(pid);
      for (const [owner,byId] of watches)
        if (pid===undefined || owner===pid)
          for (const [id,w] of byId) stop(owner,id,w,"canceled");
    },
  };
}
