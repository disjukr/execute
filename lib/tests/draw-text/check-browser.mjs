import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname,join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,fixture]=process.argv;
assert.ok(runtime&&fixture,"usage: node lib/tests/property-system/check-browser.mjs RUNTIME_BUILD DRAW_TEXT_BUILD");
const files=new Map([
  ["/",join(import.meta.dirname,"browser.html")],
  ["/process-group.js",join(runtime,"process-group.js")],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js","run.js",
                    "process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll","user32.dll","gdi32.dll"])
  files.set("/assets/"+name,join(runtime,"assets",name));
for (const name of ["draw-text.exe","execute-metrics.ttf"])
  files.set("/fixture/"+name,join(fixture,name));
const server=createServer((req,res)=>{
  const file=files.get(new URL(req.url,"http://localhost").pathname);
  if (!file) return res.writeHead(404).end();
  res.writeHead(200,{
    "Content-Type":({".html":"text/html",".js":"text/javascript",".wasm":"application/wasm"})[extname(file)]||
      "application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
  }).end(readFileSync(file));
});
await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
const profile=mkdtempSync(join(tmpdir(),"execute-draw-text-chrome-"));
const chrome=spawn(process.env.CHROME||"google-chrome",[
  "--headless","--disable-background-networking","--remote-debugging-port=0","--user-data-dir="+profile,
  "http://127.0.0.1:"+server.address().port+"/",
],{stdio:"ignore"});
let launchError,socket;
chrome.on("error",err=>{launchError=err;});
async function waitFor(check) {
  for (let i=0;i<150;++i) {
    if (launchError) throw launchError;
    const result=await check();
    if (result) return result;
    await delay(100);
  }
  throw Error("Timed out waiting for Chromium single-line DrawText fixture");
}
try {
  const active=join(profile,"DevToolsActivePort");
  const port=await waitFor(()=>existsSync(active) && readFileSync(active,"utf8").split("\n")[0]);
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let id=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const receive=pending.get(message.id);
    if (receive) {
      pending.delete(message.id);
      receive(message);
    }
  };
  const answer=await waitFor(async ()=>{
    const tag=++id;
    const response=new Promise(ok=>pending.set(tag,ok));
    socket.send(JSON.stringify({id:tag,method:"Runtime.evaluate",params:{
      expression:'document.querySelector("#status")?.textContent',returnByValue:true,
    }}));
    const value=(await response).result?.result?.value;
    return value && value!=="Running" && value;
  });
  const result=JSON.parse(answer);
  assert.deepEqual(result,{exit:42,reads:1},"The guest must pass real layout and DIB pixels: "+answer);
  console.log("Chromium AMD64 DrawTextExW measured real selected text and clipped actual guest DIB ink");
} finally {
  socket?.close();
  const closed=new Promise(ok=>chrome.once("exit",ok));
  if (chrome.exitCode===null && chrome.kill()) await closed;
  await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
