import {runProcessGroup} from "/process-group.js";

const output=document.querySelector("output");
const baseURL=new URL("/assets/",location.href);
const app="C:\\WinRtFixture\\free-activation.exe";
const dll="C:\\WinRtFixture\\execute-free-server.dll";
const classes=/^CLSID\\\{873b725[01]-1411-450b-87d8-c3fa8229fabd\}\\InprocServer32$/i;
const keys=new Set();
let next=16;
const guestRegistry={
  async request(_pid,{op,handle,path,name,buffer}) {
    if (op==="registryOpen") {
      if (handle!==0x80000000 || !classes.test(path)) return {status:2};
      keys.add(++next);
      return {status:0,values:[next]};
    }
    if (op==="registryClose") return {status:keys.delete(handle)?0:6};
    if (op==="registryQuery" && keys.has(handle)) {
      const value=name==="ThreadingModel"?"Free":!name?dll:undefined;
      if (value===undefined) return {status:2};
      const units=Uint16Array.from(value+"\0",unit=>unit.charCodeAt(0));
      new Uint16Array(buffer).set(units);
      return {status:0,values:[1,units.byteLength]};
    }
    return {status:2};
  },
};
async function bytes(path) {
  const response=await fetch(path);
  if (!response.ok) throw Error("Fixture asset unavailable: "+path);
  return new Uint8Array(await response.arrayBuffer());
}
try {
  const [module,exe,server,kernelbase,combase]=await Promise.all([
    WebAssembly.compileStreaming(fetch(new URL("process.wasm",baseURL))),
    bytes("/fixtures/free-activation.exe"),bytes("/fixtures/execute-free-server.dll"),
    bytes("/assets/kernelbase.dll"),bytes("/fixtures/free-activation-combase.dll"),
  ]);
  const code=await runProcessGroup(module,{
    [app]:exe,[dll]:server,"kernelbase.dll":kernelbase,"combase.dll":combase,
  },app,()=>{},{baseURL,guestRegistry});
  output.textContent=JSON.stringify({code,keys:keys.size,registered:next-16});
} catch (error) {
  output.textContent=JSON.stringify({error:String(error)});
}
