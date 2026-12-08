/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createHash} from "node:crypto";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runInThisContext} from "node:vm";

const [runtime,fixture,extra]=process.argv.slice(2);
if (!runtime || !fixture || extra) throw Error("Usage: check.mjs RUNTIME FIXTURE");
const dll="kernelbase.dll", exe="probe.exe", guest="C:\\LastErrorFixture\\probe.exe";
const get=name=>readFileSync(join(runtime,"assets",name));
const old=get(dll), fresh=readFileSync(join(fixture,dll)), binary=readFileSync(join(fixture,exe));
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const run=runInThisContext(scripts.map(get).concat("runExecutable").join("\n"));
const wasm=get("process.wasm"), module=new WebAssembly.Module(wasm);
const noExport=/Missing export (?:GetLastError|SetLastError) in kernelbase\.dll/i;
assert.throws(()=>run(module,binary,()=>{},{libraries:{[dll]:old},commandLine:"N"}),noExport);
assert.equal(run(module,binary,()=>{},{libraries:{[dll]:fresh},commandLine:"N"}),42);
console.log("Node/Wasm: exact old module rejected; eager KernelBase and distinct Kernel32/NTDLL share one TEB Win32 error and preserve NT status (42).");

if (process.env.CHROME) {
  const html=`<!doctype html><output>running</output><script type="module">
  import { runProcessGroup } from "/process-group.js";
  const out=document.querySelector("output");
  const get=async name=>new Uint8Array(await (await fetch("/fixtures/"+name)).arrayBuffer());
  const guest=${JSON.stringify(guest)},dll=${JSON.stringify(dll)};
  try {
    const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
    const [app,before,after]=await Promise.all([get("probe.exe"),get("before.dll"),get("after.dll")]);
    const execute=(provider)=>runProcessGroup(wasm,{[guest]:app,[dll]:provider},guest,()=>{},{
      baseURL:new URL("/assets/",location.href),display:document.body,commandLine:"B",
    });
    let absent; try {await execute(before);} catch(e) {absent=String(e);}
    const code=await execute(after);
    out.textContent=JSON.stringify({code,absent});
  } catch(e) {out.textContent=JSON.stringify({error:String(e)});}
  </script>`;
  const routes=new Map([["/",[html,"text/html; charset=utf-8"]],
    ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
    ["/fixtures/probe.exe",[binary,"application/octet-stream"]],
    ["/fixtures/before.dll",[old,"application/octet-stream"]],
    ["/fixtures/after.dll",[fresh,"application/octet-stream"]]]);
  for (const name of [...scripts,"process-worker.js","server-worker.js","process.wasm","process-server.wasm"])
    routes.set("/assets/"+name,[get(name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]);
  const server=createServer((request,response)=>{
    const entry=routes.get(request.url);
    if (!entry) return response.writeHead(404).end();
    response.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(entry[0]);
  });
  const profile=mkdtempSync(join(tmpdir(),"execute-last-error-browser-"));
  let chrome,socket;
  async function wait(probe) {
    for (let i=0;i<300;++i) { const value=await probe(); if (value) return value; await delay(100); }
    throw Error("Timed out waiting for browser TEB isolation fixture");
  }
  try {
    server.listen(0,"127.0.0.1");
    await once(server,"listening");
    chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage","--disable-background-networking",
      "--remote-debugging-port=0","--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
    const active=join(profile,"DevToolsActivePort");
    const port=await wait(()=>existsSync(active) && readFileSync(active,"utf8").split("\n")[0]);
    const pages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
    socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
    await once(socket,"open");
    const pending=new Map();
    let serial=0;
    socket.onmessage=({data})=>{const msg=JSON.parse(data);pending.get(msg.id)?.(msg.result);pending.delete(msg.id);};
    const result=JSON.parse(await wait(async()=>{
      const id=++serial, request=new Promise(ok=>pending.set(id,ok));
      socket.send(JSON.stringify({id,method:"Runtime.evaluate",params:{
        expression:'document.querySelector("output")?.textContent',returnByValue:true}}));
      const text=(await request)?.result?.value;
      return text && text!=="running" && text;
    }));
    assert.equal(result.code,42,JSON.stringify(result));
    assert.match(result.absent,noExport);
    console.log("Chromium: exact old module rejected; three concurrent real guest TEBs retain distinct Win32 errors and NT statuses (42).");
  } finally {
    socket?.close();
    if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
      const closed=once(chrome,"close"); chrome.kill(); await closed;
    }
    if (server.listening) await new Promise(ok=>server.close(ok));
    rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
  }
}
const hash=bytes=>createHash("sha256").update(bytes).digest("hex");
console.log(JSON.stringify({kernelbase:hash(fresh),before:hash(old),program:hash(binary),wasm:hash(wasm)}));
