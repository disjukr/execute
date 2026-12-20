import type {ExecuteDirectoryWatchEvent, ExecuteDirectoryWatchOptions} from "./file-system.ts";
import {windowsPath} from "./windows-path.ts";

type Event = ExecuteDirectoryWatchEvent;

// The memory drive can be shared by several process groups. Subscribe at
// the drive, so a change made outside one broker reaches its watchers too.
export function memoryDirectoryWatch() {
  const listeners=new Set<(event:Event)=>void>();
  function publish(event:Event) {
    for (const listener of listeners) listener(event);
  }
  function subscribe(path:string, {recursive,signal}:ExecuteDirectoryWatchOptions):AsyncIterable<Event> {
    signal.throwIfAborted();
    const root=windowsPath(path).toLowerCase();
    const prefix=root.endsWith("\\") ? root : root+"\\";
    let queue:Event[]=[];
    let resume:(()=>void)|undefined;
    function inside(path:string) {
      return path.toLowerCase().startsWith(prefix) &&
        (recursive || !path.includes("\\",prefix.length));
    }
    function accept(event:Event) {
      if (queue[0]?.kind==="rescan") return;
      if (event.kind==="renamed") {
        const from=inside(event.from), to=inside(event.to);
        if (!from && !to) return;
        if (!from || !to) event=from ?
          {kind:"removed",path:event.from,entryKind:event.entryKind} :
          {kind:"added",path:event.to,entryKind:event.entryKind};
      } else if (event.kind!=="rescan" && !inside(event.path)) return;
      if (event.kind==="rescan") queue=[];
      queue.push(event);
      resume?.();
    }
    function close() {
      listeners.delete(accept);
      signal.removeEventListener("abort",close);
      resume?.();
    }
    // Start collecting before resolving the open request.
    listeners.add(accept);
    signal.addEventListener("abort",close,{once:true});
    return (async function*() {
      try {
        while (!signal.aborted) {
          if (!queue.length) {
            await new Promise<void>(resolve=>resume=resolve);
            resume=undefined;
            continue;
          }
          const batch=queue;
          queue=[];
          for (const event of batch) {
            if (signal.aborted) return;
            yield event;
          }
        }
      } finally { close(); }
    })();
  }
  return {publish,subscribe};
}
