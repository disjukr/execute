import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createServer } from "node:http";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { extname,join } from "node:path";
import { tmpdir } from "node:os";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,capsule,mode,freeCombase]=process.argv;
const freeActivation=mode==="--free-activation";
assert.ok(runtime && capsule && (!mode || (freeActivation && freeCombase)),
  "usage: node lib/tests/winrt/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD [--free-activation COMBASE_DLL]");
const pages=new Map([
  ["/",'<meta charset="utf-8"><output>Running</output><script type="module" src="/browser.mjs"></script>'],
  ["/browser.mjs",readFileSync(new URL(freeActivation?"./free-activation-browser.mjs":"./browser.mjs",import.meta.url))],
  ["/process-group.js",readFileSync(join(runtime,"process-group.js"))],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js",
  "process-services.js","threads.js","pe.js","api-set-schema.js","run.js","kernelbase.dll"])
  pages.set("/assets/"+name,readFileSync(join(runtime,"assets",name)));
if (freeActivation) {
  for (const name of ["free-activation.exe","execute-free-server.dll"])
    pages.set("/fixtures/"+name,readFileSync(join(capsule,name)));
  pages.set("/fixtures/free-activation-combase.dll",readFileSync(freeCombase));
} else {
  for (const name of ["combase.dll","ole32.dll"])
    pages.set("/assets/"+name,readFileSync(join(runtime,"assets",name)));
  pages.set("/package-class-cases.mjs",readFileSync(new URL("./package-class-cases.mjs",import.meta.url)));
  pages.set("/package-classes.mjs",readFileSync(new URL("../../wine/winrt/package-classes.mjs",import.meta.url)));
  for (const name of ["ole32.dll","combase.dll","combase-package.dll","execute-winrt-fixture.dll","execute-winrt-no-factory.dll","winrt-activate.exe","winrt-package-fixture.exe","winrt-apartment-fixture.exe",
    "combase-apartment-fixture.dll","combase-apartment-forward.dll","ole32-apartment.dll"])
    pages.set("/fixtures/"+name,readFileSync(join(capsule,name)));
}
const server=createServer((req,res)=>{
  const path=new URL(req.url,"http://127.0.0.1").pathname;
  if (!pages.has(path)) return res.writeHead(404).end();
  const type=path==="/"?"text/html":({".mjs":"text/javascript",".js":"text/javascript",".wasm":"application/wasm"}[extname(path)]||"application/octet-stream");
  res.writeHead(200,{"Content-Type":type,"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(pages.get(path));
});
await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
const profile=mkdtempSync(join(tmpdir(),"execute-chromium-winrt-"));
const page="http://127.0.0.1:"+server.address().port+"/";
const chrome=spawn(process.env.CHROME||"google-chrome",[
  "--headless","--disable-gpu","--disable-background-networking","--remote-debugging-port=0",
  "--user-data-dir="+profile,page,
],{stdio:"ignore"});
let failure;
chrome.on("error",error=>{failure=error;});
chrome.on("exit",code=>{failure??=Error("Chromium exited: "+code);});
const until=async fn=>{
  for (let i=0;i<200;++i) {
    if (failure) throw failure;
    const val=await fn();
    if (val) return val;
    await delay(100);
  }
  throw Error("Timed out waiting for Chromium WinRT fixture");
};
let ws;
try {
  const portFile=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(portFile));
  const [port]=readFileSync(portFile,"utf8").split("\n");
  const tabs=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  ws=new WebSocket(tabs.find(tab=>tab.type==="page").webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{ws.onopen=resolve;ws.onerror=reject;});
  let seq=0;
  const pending=new Map();
  ws.onmessage=({data})=>{
    const message=JSON.parse(data);
    if (!pending.has(message.id)) return;
    pending.get(message.id)(message);
    pending.delete(message.id);
  };
  const text=await until(async()=>{
    const id=++seq;
    const answer=new Promise(resolve=>pending.set(id,resolve));
    ws.send(JSON.stringify({id,method:"Runtime.evaluate",params:{
      expression:"document.querySelector('output')?.textContent",returnByValue:true}}));
    const response=await answer;
    const result=response.result?.result?.value;
    return result!=="Running" && result;
  });
  if (freeActivation) {
    assert.deepEqual(JSON.parse(text),{code:42,keys:0,registered:2},text);
    console.log("Chromium process group: STA activates an agile Free server on a distinct MTA thread and rejects a non-agile instance.");
  } else {
    const base="c:\\winrtfixture\\";
    assert.doesNotMatch(text,/^(?:Error|TypeError|SyntaxError):/);
    assert.deepEqual(JSON.parse(text),{absent:42,active:42,apartment:42,
      packageProof:"package graph, namespace, provenance, priority, ambiguity, and fail-closed paths",
      packagedActivation:"verified rows activate real AMD64 DLL on another drive; scope, replay, denial and lifetime pass",paths:[
      "execute-winrt-missing.dll","execute-winrt-no-factory.dll","execute-winrt-fixture.dll",
    ].map(name=>[2,base+name])});
    console.log("Chromium process group: opted-out manifest reads nothing, activation loads exact guest paths, live COM object, isolated guest-thread apartments, HSTRING text, forwarded task memory, GUID text and manifest-scoped cross-drive package activation and explicit Co/Ro lifetime with owner-only apartment query pass.");
  }
} finally {
  ws?.close();
  server.close();
  if (chrome.exitCode===null && chrome.pid) {
    const exited=new Promise(resolve=>chrome.once("exit",resolve));
    chrome.kill();
    await exited;
  }
  rmSync(profile,{force:true,recursive:true});
}
