import { runProcessGroup } from "/process-group.js";

const status=document.querySelector("#result");
const fixture="print-file-dialog.exe";
const app="C:\\"+fixture;
async function asset(name) {
  const response=await fetch("/assets/"+name);
  if (!response.ok) throw Error("Fixture could not read "+name);
  return new Uint8Array(await response.arrayBuffer());
}
try {
  const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
  const files=Object.fromEntries(await Promise.all([
    ...["comdlg32.dll","kernelbase.dll","gdi32.dll","user32.dll"].map(async name=>[name,await asset(name)]),
    asset(fixture).then(bytes=>[app,bytes]),
  ]));
  const code=await runProcessGroup(module,files,app,()=>{}, {
    baseURL:new URL("/assets/",document.baseURI),
    display:document.querySelector("#guest"),
  });
  status.textContent="Exit code "+code;
} catch (error) {
  status.textContent=String(error);
}
