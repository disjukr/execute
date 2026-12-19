import { createDirectoryWatchClient, DirectoryWatchError } from "./directory-watch-transport.ts";
import type { ExecuteDirectoryWatchEvent } from "./file-system.ts";

const fileName=1, directoryName=2, lastWrite=0x10;
// The provider distinguishes structural changes from content changes.
// It does not expose attribute, timestamp or security deltas.
const supportedFilter=fileName|directoryName|lastWrite;
const invalidHandle=6, invalidParameter=87, notSupported=50, operationAborted=995;

type Watch = {
  pid:number; handle:number; filter:number; abort:AbortController;
  rearmed?:()=>void; failure?:number;
};

function matches(change:ExecuteDirectoryWatchEvent, filter:number):boolean {
  if (change.kind==="rescan") return true;
  if (change.kind==="changed") return !!(filter&lastWrite&(change.changes ?? lastWrite));
  if (!change.entryKind) return !!(filter&(fileName|directoryName));
  return !!(filter&(change.entryKind==="directory" ? directoryName : fileName));
}

export function directoryChangeBroker(client:ReturnType<typeof createDirectoryWatchClient>,
                                      setEvent:(pid:number,handle:number,signaled:boolean)=>boolean) {
  const watches=new Map<string,Watch>();
  const key=(pid:number,handle:number)=>`${pid}/${handle}`;
  const owns=(watch:Watch)=>watches.get(key(watch.pid,watch.handle))===watch;

  function close(pid:number,handle:number) {
    const id=key(pid,handle), watch=watches.get(id);
    if (!watch) return;
    watches.delete(id);
    watch.abort.abort();
    watch.rearmed?.();
  }

  async function pump(watch:Watch, changes:AsyncIterable<ExecuteDirectoryWatchEvent>) {
    try {
      for await (const change of changes) {
        if (!owns(watch)) return;
        if (!matches(change,watch.filter)) continue;
        if (!setEvent(watch.pid,watch.handle,true)) break;
        // Keep at most one signaled notification outside the provider's
        // bounded pending queue until the guest explicitly rearms it.
        await new Promise<void>(resolve=>watch.rearmed=resolve);
        if (!owns(watch)) return;
      }
      watch.failure=operationAborted;
    } catch {
      watch.failure=5;
    }
    if (owns(watch)) setEvent(watch.pid,watch.handle,true);
  }

  async function open(pid:number,handle:number,path:string,filter:number,recursive:boolean) {
    const id=key(pid,handle);
    if (!Number.isInteger(filter) || filter<=0 || filter>0xffffffff || typeof recursive!=="boolean")
      return invalidParameter;
    if (filter&~supportedFilter) return notSupported;
    if (watches.has(id) || !setEvent(pid,handle,false)) return invalidHandle;
    if (watches.size>=64) return 170;
    const watch:Watch={pid,handle,filter,abort:new AbortController()};
    watches.set(id,watch);
    try {
      const changes=await client.watchDirectory(pid,path,{signal:watch.abort.signal,...(recursive?{recursive:true as const}:{})});
      if (!owns(watch)) { await changes.return?.();return operationAborted; }
      void pump(watch,changes);
      return 0;
    } catch (error) {
      if (!owns(watch)) return operationAborted;
      close(pid,handle);
      if (!(error instanceof DirectoryWatchError)) return 5;
      if (error.status==="invalid") return invalidParameter;
      if (error.status==="unsupported") return notSupported;
      if (error.status==="busy") return 170;
      return error.status==="canceled" || error.status==="ended" ? operationAborted : 5;
    }
  }

  function next(pid:number,handle:number) {
    const watch=watches.get(key(pid,handle));
    if (!watch) return invalidHandle;
    if (watch.failure) return watch.failure;
    if (!setEvent(pid,handle,false)) return invalidHandle;
    watch.rearmed?.();
    watch.rearmed=undefined;
    return 0;
  }

  function release(pid:number) {
    for (const watch of watches.values()) if (watch.pid===pid) close(pid,watch.handle);
  }
  return {open,next,close,release};
}
