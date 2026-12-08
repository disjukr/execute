import {createDirectoryWatchClient} from "../browser/directory-watch-transport.ts";

const abort=new AbortController();
const emit=(kind:string,value?:unknown)=>globalThis.postMessage({kind,value});
globalThis.onmessage=async ({data})=>{
  if (data.kind==="cancel") { abort.abort(); return; }
  if (data.kind!=="start") return;
  const client=createDirectoryWatchClient(data.port);
  try {
    const late=client.watchDirectory(1,"C:/Late",{signal:abort.signal});
    emit("opening-late");
    try {
      await late;
      throw Error("Pending provider unexpectedly opened");
    } catch (error) {
      if (!(error instanceof DOMException) || error.name!=="AbortError") throw error;
      emit("canceled");
    }
    const normal=client.watchDirectory(1,"c:/Workspace//",{signal:new AbortController().signal,recursive:true});
    emit("opening");
    const stream=await normal;
    emit("ready");
    emit("event",await stream.next());
    const waiting=stream.next();
    await stream.return?.();
    emit("closed",await waiting);
  } catch (error) {
    emit("error",String(error));
  } finally {
    client.dispose();
  }
};
