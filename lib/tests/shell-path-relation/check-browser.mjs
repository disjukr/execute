import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname, join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { registryExpected,statExpected } from "./provider.mjs";

const [, ,runtime,artifact,prior]=process.argv;
assert(runtime&&artifact&&prior,"usage: node lib/tests/shell-path-relation/check-browser.mjs RUNTIME FIXTURE PRIOR_RUNTIME");
const files=new Map([
  ["/",join(import.meta.dirname,"browser.html")],
  ["/process-group.js",join(runtime,"process-group.js")],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js",
                    "run.js","process-services.js","api-set-schema.js","pe.js","threads.js",
                    "kernelbase.dll","shell32.dll"])
  files.set("/assets/"+name,join(runtime,"assets",name));
files.set("/fixture/probe.exe",join(artifact,"probe.exe"));
files.set("/prior/shell32.dll",join(prior,"assets","shell32.dll"));
files.set("/fixture/provider.mjs",join(import.meta.dirname,"provider.mjs"));
const server=createServer((req,res)=>{
  const file=files.get(new URL(req.url,"http://localhost").pathname);
  if (!file) return res.writeHead(404).end();
  res.writeHead(200,{
    "Content-Type":({".html":"text/html",".js":"text/javascript",".mjs":"text/javascript",".wasm":"application/wasm"})[extname(file)]??
      "application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
  }).end(readFileSync(file));
});
const profile=mkdtempSync(join(tmpdir(),"execute-storage-path-relation-chromium-"));
await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
let chrome,socket,launchError;
async function waitFor(check) {
  for (let i=0;i<200;++i) {
    if (launchError) throw launchError;
    const result=await check();
    if (result) return result;
    await delay(100);
  }
  throw Error("Timed out waiting for Chromium #850 diagnostic");
}
try {
  chrome=spawn(process.env.CHROME||"chromium",[
    "--headless","--no-sandbox","--disable-dev-shm-usage","--disable-background-networking","--remote-debugging-port=0","--user-data-dir="+profile,
    "http://127.0.0.1:"+server.address().port+"/",
  ],{stdio:"ignore"});
  chrome.on("error",error=>{launchError=error;});
  chrome.on("exit",(code,signal)=>{launchError=Error("Chromium exited: "+(signal??code));});
  const active=join(profile,"DevToolsActivePort");
  const port=await waitFor(()=>existsSync(active) && readFileSync(active,"utf8").split("\n")[0]);
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let serial=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const msg=JSON.parse(data);
    const resolve=pending.get(msg.id);
    if (resolve) { pending.delete(msg.id); resolve(msg); }
  };
  const output=await waitFor(async ()=>{
    const id=++serial;
    const reply=new Promise(ok=>pending.set(id,ok));
    socket.send(JSON.stringify({id,method:"Runtime.evaluate",params:{
      expression:'document.querySelector("#status")?.textContent',returnByValue:true,
    }}));
    const value=(await reply).result?.result?.value;
    return value && value!=="Running" && value;
  });
  const result=JSON.parse(output);
  assert.equal(result.error,undefined);
  assert.match(result.ordinaryError,/Missing export #850 in shell32\.dll/i);
  assert.equal(result.unconfigured,42,JSON.stringify(result));
  assert.equal(result.configured,42,JSON.stringify(result));
  assert.deepEqual(result.stats,statExpected);
  assert.deepEqual(result.registry,registryExpected);
  assert.equal(result.handles,0);
  assert.deepEqual([result.violations,result.writes,result.issues],[[],[],[]]);
  assert.ok(result.reads.every(path=>/^C:\\(?:Fixtures|Windows\\System32)\\(?:kernelbase|shell32|kernel32|ntdll)\.dll$/i.test(path)),JSON.stringify(result.reads));
  console.log(JSON.stringify(result));
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null && chrome.pid) {
    const closed=new Promise(ok=>chrome.once("exit",ok));
    if (chrome.kill()) await closed;
  }
  await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
