import type {ExecuteDirectoryWatchEvent} from "../browser/file-system.ts";
import {attachDirectoryWatchHost} from "../browser/directory-watch-transport.ts";

const output=document.querySelector<HTMLOutputElement>("#result")!;
const check=(value:unknown,message:string)=>{ if (!value) throw Error(message); };
const wait=()=>new Promise<void>(resolve=>setTimeout(resolve,10));
async function until(fn:()=>unknown) {
  for (let i=0;!fn() && i<250;i++) await wait();
  check(fn(),"Timed out: "+fn);
}
function feed() {
  let waiting:((item:IteratorResult<ExecuteDirectoryWatchEvent>)=>void)|undefined;
  let returned=0, nexts=0;
  const queue:ExecuteDirectoryWatchEvent[]=[];
  const pump=()=>{
    if (waiting && queue.length) {
      const resolve=waiting;
      waiting=undefined;
      resolve({done:false,value:queue.shift()!});
    }
  };
  return {
    get returned(){ return returned; },
    get nexts(){return nexts;},
    emit(...events:ExecuteDirectoryWatchEvent[]) { queue.push(...events); pump(); },
    [Symbol.asyncIterator]() { return this; },
    next() {
      nexts++;
      return new Promise<IteratorResult<ExecuteDirectoryWatchEvent>>(resolve=>{ waiting=resolve; pump(); });
    },
    async return() {
      returned++;
      const resolve=waiting;
      waiting=undefined;
      const done={done:true,value:undefined} as const;
      resolve?.(done);
      return done;
    },
  };
}

const late=feed(), normal=feed(), opened:Record<string,{signal:AbortSignal; ready:()=>void; recursive?:true}>={};
const {port1,port2}=new MessageChannel();
const host=attachDirectoryWatchHost(port1,{
  readFile(){},
  watchDirectory(path,{signal,recursive}) {
    return new Promise<AsyncIterable<ExecuteDirectoryWatchEvent>>(resolve=>{
      opened[path]={signal,recursive,ready:()=>resolve(path.endsWith("Late") ? late : normal)};
    });
  },
});
const worker=new Worker(new URL("./directory-watch-probe-worker.ts",import.meta.url),{type:"module"});
const events:Record<string,unknown>={};
worker.onmessage=({data})=>{ events[data.kind]=data.value ?? true; };
worker.onerror=error=>{ events.error=error.message; };

try {
  check(!Object.keys(opened).length,"No provider call until explicit subscription");
  const latePath="C:/Late".replaceAll("/",String.fromCharCode(92));
  const normalPath="C:/Workspace".replaceAll("/",String.fromCharCode(92));
  worker.postMessage({kind:"start",port:port2},[port2]);
  await until(()=>opened[latePath]);
  worker.postMessage({kind:"cancel"});
  await until(()=>events.canceled);
  check(opened[latePath].signal.aborted,"Pending provider was not aborted");
  opened[latePath].ready();
  await until(()=>late.returned===1);
  check(late.nexts===0,"Canceled provider produced late events");

  await until(()=>opened[normalPath]);
  check(!events.ready && opened[normalPath].recursive===true,"Readiness must wait for the recursive baseline");
  opened[normalPath].ready();
  await until(()=>events.ready && normal.nexts);
  normal.emit(
    {kind:"added",path:"C:/Workspace2/out-of-scope.txt"},
    {kind:"renamed",from:"c:/Workspace/in/old",to:"C:/Workspace/in/new",entryKind:"directory"},
  );
  await until(()=>events.event && events.closed);
  const expected={done:false,value:{kind:"renamed",
    from:normalPath+String.fromCharCode(92)+"in"+String.fromCharCode(92)+"old",
    to:normalPath+String.fromCharCode(92)+"in"+String.fromCharCode(92)+"new",entryKind:"directory"}};
  check(JSON.stringify(events.event)===JSON.stringify(expected),"Worker received a wrong scoped event: "+JSON.stringify(events.event));
  check((events.closed as IteratorResult<unknown>)?.done,"Returning a watch didn’t end its pending next");
  await until(()=>normal.returned===1 && opened[normalPath].signal.aborted);
  check(!events.error,String(events.error));
  output.textContent="Passed";
} catch (error) {
  output.textContent=String(error)+"; worker: "+String(events.error ?? "");
} finally {
  host.dispose();
  worker.terminate();
  port1.close();
}
