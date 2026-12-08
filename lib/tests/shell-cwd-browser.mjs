/* Isolated Chromium regression against the actual built process worker. */
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createServer } from "node:http";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, join, resolve } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const build=resolve(process.argv[2] ?? "build/lib");
const files=new Map([
  ["/", ["text/html",'<meta charset="utf-8"><div id="result">Running</div><script type="module" src="/test.mjs"></script>']],
  ["/test.mjs",["text/javascript",String.raw`
import { runProcessGroup } from "/process-group.js";
const root="C:\\Apps\\shell-cwd.exe";
const start="C:\\Workspace\\Start", current=start+"\\build", other=start+"\\other";
const map={
  "kernelbase.dll":"assets/kernelbase.dll","shell32.dll":"assets/shell32.dll",
  [root]:"tests/shell-cwd.exe",[current+"\\shell-cwd-child.exe"]:"tests/shell-cwd-child.exe",
  [current+"\\cwd-test.dll"]:"tests/cwd-test.dll",
};
const result=document.getElementById("result");
try {
  const get=async path=>{
    const r=await fetch("/"+path);
    if (!r.ok) throw Error("Fixture asset not found: "+path);
    return new Uint8Array(await r.arrayBuffer());
  };
  const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
  const files=Object.fromEntries(await Promise.all(Object.entries(map).map(async ([p,f])=>[p,await get(f)])));
  for (const [path,value] of [[start,"I"],[current,"B"],[other,"O"]])
    files[path+"\\state.dat"]=new Uint8Array([value.charCodeAt(0)]);
  const statPaths=[];
  const code=await runProcessGroup(module,files,root,()=>{},{
    commandLine:"shell-cwd.exe 1",cwd:start+"\\",baseURL:new URL("/assets/",document.baseURI),
    statFile:async path=>{
      statPaths.push(path);
      if ([start,current,other].includes(path)) return {kind:"directory"};
      if (path===current+"\\state.dat") return {kind:"file"};
      return undefined;
    },
  });
  result.dataset.paths=JSON.stringify(statPaths);
  result.textContent="Exit code "+code;
} catch (e) { result.textContent=String(e); }
`]],
]);
const assetTypes={".wasm":"application/wasm",".js":"text/javascript",".dll":"application/octet-stream",
  ".exe":"application/octet-stream"};
const names=["process-group.js",...["process.wasm","process-server.wasm","process-worker.js","server-worker.js",
  "process-services.js","run.js","threads.js","pe.js","api-set-schema.js","kernelbase.dll","shell32.dll"]
  .map(name=>"assets/"+name),...["shell-cwd.exe","shell-cwd-child.exe","cwd-test.dll"].map(name=>"tests/"+name)];
for (const name of names) {
  const ext=basename(name).slice(basename(name).lastIndexOf("."));
  files.set("/"+name,[assetTypes[ext],readFileSync(join(build,name))]);
}
const server=createServer((request,response)=>{
  const file=files.get(request.url);
  if (!file) {response.writeHead(404).end();return;}
  response.writeHead(200,{"Content-Type":file[0],"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(file[1]);
});
await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
const profile=mkdtempSync(join(tmpdir(),"execute-chromium-cwd-"));
const chrome=spawn(process.env.CHROME||"google-chrome",["--headless","--disable-gpu","--remote-debugging-port=0",
  "--user-data-dir="+profile,"--disable-background-networking","about:blank"],{stdio:"ignore"});
let failure,ws;
chrome.on("error",error=>{failure=error;});
async function eventually(read,label) {
  for (let i=0;i<160;++i) {
    if (failure) throw failure;
    const result=await read();
    if (result) return result;
    await delay(100);
  }
  throw Error("Timed out: "+label);
}
try {
  const portfile=join(profile,"DevToolsActivePort");
  await eventually(()=>existsSync(portfile),"Chromium connection");
  const port=readFileSync(portfile,"utf8").split("\n")[0];
  const pages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  ws=new WebSocket(pages.find(p=>p.type==="page").webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{ws.onopen=resolve;ws.onerror=reject;});
  let id=0;
  const callbacks=new Map();
  ws.onmessage=({data})=>{
    const message=JSON.parse(data);
    const resolve=callbacks.get(message.id);
    if (resolve) {callbacks.delete(message.id);resolve(message);}
  };
  async function call(method,params) {
    const seq=++id;
    const promise=new Promise(resolve=>callbacks.set(seq,resolve));
    ws.send(JSON.stringify({id:seq,method,params}));
    const result=await promise;
    if (result.error) throw Error(result.error.message);
    return result.result;
  }
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"});
  const result=await eventually(async()=>{
    const response=await call("Runtime.evaluate",{expression:`(()=>{
      const e=document.querySelector("#result");
      return e && e.textContent!=="Running" && {text:e.textContent,paths:e.dataset.paths};
    })()`,returnByValue:true});
    return response.result.value;
  },"guest CWD");
  assert.equal(result.text,"Exit code 42");
  const start="C:\\Workspace\\Start", build=start+"\\build";
  assert.deepEqual(JSON.parse(result.paths),[start,build,build+"\\Missing",build+"\\state.dat",start+"\\other",start,start]);
  console.log("Chromium guest changed working directory, resolved relative files and DLLs, and isolated its child");
} finally {
  ws?.close();
  if (chrome.pid && chrome.exitCode===null) {
    const done=new Promise(resolve=>chrome.once("exit",resolve));chrome.kill();await done;
  }
  server.closeAllConnections();
  server.close();
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
