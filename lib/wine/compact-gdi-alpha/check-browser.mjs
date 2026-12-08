import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname,join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,capsule,flag]=process.argv;
const missing=flag==="--expect-no-alpha";
assert.ok(runtime&&capsule&&(!flag||missing),
  "usage: node lib/wine/compact-gdi-alpha/check-browser.mjs BUILD PROBE_FOLDER [--expect-no-alpha]");
const files=new Map([
  ["/",join(import.meta.dirname,"browser.html")],
  ["/process-group.js",join(runtime,"process-group.js")],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js","run.js",
                    "process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll","user32.dll","gdi32.dll"])
  files.set("/assets/"+name,join(runtime,"assets",name));
files.set("/probe.exe",join(capsule,"probe.exe"));
files.set("/selected-gdi32.dll",join(runtime,"assets",missing ? "gdi32.dll" : "gdi32-compact-alpha-fixture.dll"));
for (const file of files.values()) assert.ok(existsSync(file), "Missing fixture asset: "+file);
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
const profile=mkdtempSync(join(tmpdir(),"execute-compact-gdi-alpha-chrome-"));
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
  throw Error("Timed out waiting for Chromium compact GDI paint fixture");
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
  async function evaluate(expression) {
    const tag=++id;
    const response=new Promise(ok=>pending.set(tag,ok));
    socket.send(JSON.stringify({id:tag,method:"Runtime.evaluate",params:{expression,returnByValue:true}}));
    const result=await response;
    if (result.result?.exceptionDetails) throw Error(result.result.exceptionDetails.text);
    return result.result?.result?.value;
  }
  if (missing) {
    const error=await waitFor(async ()=>{
      const receipt=await evaluate("window.alphaReceipt");
      if (receipt?.exit!==null && receipt?.exit!==undefined) throw Error("Default GDI unexpectedly exited: "+receipt.exit);
      return receipt?.error;
    });
    assert.match(error,/Missing export GdiAlphaBlend in gdi32\.dll/i);
    console.log("Default compact GDI cannot bind GdiAlphaBlend");
  } else {
    const samples=[[0,0],[1,1],[2,1],[3,1],[4,1],[1,2],[3,2],[4,2],[5,2],[6,4],[6,5],[9,5]];
    const original=[170,85,34,255],transparent=[0,0,0,0];
    const expected=[original,[213,42,17,255],original,[125,85,82,255],[30,20,10,255],
      original,[0,255,64,255],[167,73,55,255],original,original,transparent,transparent];
    const actual=await waitFor(async ()=>{
      const receipt=await evaluate("window.alphaReceipt");
      if (receipt?.error || (receipt?.exit!==null && receipt?.exit!==undefined))
        throw Error(receipt.error||"Unexpected AMD64 probe exit "+receipt.exit+" (see probe.c)");
      if (!receipt?.ready) return;
      const values=await evaluate(`(()=>{
        const canvas=document.querySelector("canvas[aria-label='Compact alpha receipt']");
        if (!canvas) return;
        const ctx=canvas.getContext("2d");
        return ${JSON.stringify(samples)}.map(([x,y])=>Array.from(ctx.getImageData(x,y,1,1).data));
      })()`);
      if (values?.[0]?.[3]===255) return values;
    });
    assert.deepEqual(actual,expected,"browser canvas RGBA: mapped blend, two clips and untouched failure pixels");
    assert.equal(await evaluate(`(()=>{
      const canvas=document.querySelector("canvas[aria-label='Compact alpha receipt']");
      const button=canvas?.parentElement?.querySelector("[data-control=close]");
      if (!button) return false;
      button.click();
      return true;
    })()`),true);
    const status=await waitFor(async ()=>{
      const receipt=await evaluate("window.alphaReceipt");
      if (receipt?.error) throw Error(receipt.error);
      return receipt?.exit;
    });
    assert.equal(status,42);
    console.log("Compact AMD64 GdiAlphaBlend produced exact real Chromium RGBA pixels and preserved all invalid-operation controls");
  }
} finally {
  socket?.close();
  const closed=new Promise(ok=>chrome.once("exit",ok));
  if (chrome.exitCode===null && chrome.kill()) await closed;
  await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
