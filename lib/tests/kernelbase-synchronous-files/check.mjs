/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {stripTypeScriptTypes} from "node:module";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runInThisContext} from "node:vm";

const [runtime,fixture,flag,...extra]=process.argv.slice(2);
if (!runtime || !fixture || extra.length || (flag && flag!=="--expect-missing"))
  throw Error("Usage: check.mjs RUNTIME FIXTURES [--expect-missing]");
const old=flag==="--expect-missing";
const all=["kernel32","direct","contract"], routes=old ? ["kernel32"] : all;
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const asset=file=>readFileSync(join(runtime,"assets",file));
const binary=route=>readFileSync(join(fixture,"sync-file-"+route+".exe"));
const wasm=new WebAssembly.Module(asset("process.wasm"));
const run=runInThisContext(scripts.map(file=>asset(file).toString()).concat("runExecutable").join("\n"));
const libraries={"kernelbase.dll":asset("kernelbase.dll")};
for (const route of all) {
  const launch=()=>run(wasm,binary(route),()=>{throw Error("Unexpected console output");},
    {commandLine:"N",libraries});
  if (old && route!=="kernel32") assert.throws(launch,/Missing export (CreateFileW|ReadFile|WriteFile)/);
  else assert.equal(launch(),42,route);
}
console.log(old ? "Node/Wasm baseline: actual Kernel32 binding works; both new import routes fail." :
    "Node/Wasm: all three bindings resolve to the same existing Kernel32 implementations.");
if (!process.env.CHROME) process.exit(0);

const expected=routes.flatMap(route=>["W","R"].map(mode=>({route,mode,code:42,
  generated:mode==="W" ? [0x59,0x4d,0xda,0x25,0x05] : null, seed:[0x11,0x22,0x33,0x44],
  createdMissing:false})));
const html=[
  '<!doctype html><output></output><script type="module">',
  'import {runProcessGroup} from "/process-group.js";',
  'import {guestFiles} from "/guest-files.js";',
  'const baseURL=new URL("/assets/",location.href),out=document.querySelector("output");',
  'const routes='+JSON.stringify(routes)+',results=[];',
  'const load=async path=>new Uint8Array(await(await fetch(path)).arrayBuffer());',
  'try{const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));',
  'const provider=await load("/assets/kernelbase.dll");',
  'for(const route of routes) for(const mode of ["W","R"]){',
  'const exe="C:\\\\Fixture\\\\checking.exe",seed="c:\\\\fixture\\\\seed.bin",generated="c:\\\\fixture\\\\generated.bin",missing="c:\\\\fixture\\\\missing.bin";',
  'const memory=new Map([[seed,Uint8Array.of(0x11,0x22,0x33,0x44)]]);',
  'const files={readFile:async path=>memory.get(path.toLowerCase()),',
  '...(mode==="W" ? {writeFile:async (path,bytes)=>{memory.set(path.toLowerCase(),bytes.slice());}} : {})};',
  'const opts={baseURL,display:document.body,commandLine:mode,guestFiles:guestFiles(files)};',
  'let output="";const pe=await load("/"+route+".exe");',
  'const code=await runProcessGroup(wasm,{[exe]:pe,"kernelbase.dll":provider},exe,bytes=>output+=new TextDecoder().decode(bytes),opts);',
  'if(output) throw Error("Unexpected guest console output "+output);',
  'results.push({route,mode,code:code>>>0,generated:memory.has(generated)?Array.from(memory.get(generated)):null,seed:Array.from(memory.get(seed)),createdMissing:memory.has(missing)});',
  '}out.textContent=JSON.stringify({results});',
  '}catch(e){out.textContent=JSON.stringify({error:String(e),results});}</script>',
].join("\n");
const pages=new Map([["/",[html,"text/html; charset=utf-8"]],
  ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
  ["/guest-files.js",[stripTypeScriptTypes(readFileSync(new URL("../../browser/guest-files.ts",import.meta.url),"utf8")),"text/javascript"]],
  ["/assets/kernelbase.dll",[asset("kernelbase.dll"),"application/octet-stream"]],
  ...routes.map(route=>["/"+route+".exe",[binary(route),"application/octet-stream"]])]);
for (const file of [...scripts,"process-worker.js","server-worker.js","process.wasm","process-server.wasm"])
  pages.set("/assets/"+file,[asset(file),file.endsWith(".wasm")?"application/wasm":"text/javascript"]);
const server=createServer((req,res)=>{
  const entry=pages.get(req.url);
  if (!entry) return res.writeHead(404).end();
  res.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp"}).end(entry[0]);
});
const profile=mkdtempSync(join(tmpdir(),"execute-synchronous-file-browser-"));
let chrome,socket;
async function wait(probe){
  for(let i=0;i<400;i++){const result=await probe();if(result)return result;await delay(100);}
  throw Error("Timed out waiting for the synthetic guest file test");
}
try{
  await new Promise((ok,fail)=>{server.once("error",fail);server.listen(0,"127.0.0.1",ok);});
  chrome=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
  const active=join(profile,"DevToolsActivePort");
  const port=await wait(()=>existsSync(active)&&readFileSync(active,"utf8").split("\n")[0]);
  const browserPages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(browserPages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let id=0;const pending=new Map();
  socket.onmessage=({data})=>{const msg=JSON.parse(data);pending.get(msg.id)?.(msg.result);pending.delete(msg.id);};
  const result=JSON.parse(await wait(async()=>{
    const requestId=++id;
    const reply=new Promise(ok=>pending.set(requestId,ok));
    socket.send(JSON.stringify({id:requestId,method:"Runtime.evaluate",params:{
      expression:'document.querySelector("output")?.textContent',returnByValue:true}}));
    return (await reply)?.result?.value;
  }));
  assert.deepEqual(result.results,expected,JSON.stringify(result));
  console.log("Chromium actual guest workers: "+routes.join(", ")+"; writable + read-only in-memory provider, real I/O and LastError; final bytes verified.");
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close");chrome.kill();await closed;
  }
  if (server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
