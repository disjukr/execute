/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runInThisContext} from "node:vm";

const [runtime, fixture, expectation]=process.argv.slice(2);
if (!runtime || !fixture || (expectation && expectation!=="--expect-missing"))
  throw Error("Usage: check.mjs RUNTIME FIXTURE [--expect-missing]");
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const get=name=>readFileSync(join(runtime,"assets",name));
const names=["direct","contract"], variants=["","-936","-949","-950"];
const binary=name=>readFileSync(join(fixture,"filetime-systemtime-"+name+".exe"));
const provider=variant=>get("kernelbase"+variant+".dll");
const expected=variants.flatMap(variant=>names.map(name=>({name,variant,code:42})));
const decoder=new TextDecoder();
const code=scripts.map(name=>get(name).toString()).concat("runExecutable").join("\n");
const module=new WebAssembly.Module(get("process.wasm"));
const run=runInThisContext(code);
if (expectation) {
  for (const name of names)
    assert.throws(()=>run(module,binary(name),()=>{},{libraries:{"kernelbase.dll":provider("")}}),
      /Missing export FileTimeToSystemTime/);
  console.log("Exact baseline rejects both physical and API-set FileTimeToSystemTime imports.");
} else {
  assert.deepEqual(variants.flatMap(variant=>names.map(name=>{
    let output="";
    const code=run(module,binary(name),bytes=>output+=decoder.decode(bytes),
       {libraries:{"kernelbase.dll":provider(variant)}});
    assert.equal(output,"");
    return {name,variant,code:code>>>0};
  })),expected);
  console.log("Node/Wasm: actual AMD64 direct/API-set UTC FILETIME conversion, all four PE variants.");
}

if (process.env.CHROME && !expectation) {
  const html=[
    '<!doctype html><output></output><script type="module">',
    'import {runProcessGroup} from "/process-group.js";',
    'const out=document.querySelector("output"), baseURL=new URL("/assets/",location.href);',
    'const names='+JSON.stringify(names)+', variants='+JSON.stringify(variants)+', decoder=new TextDecoder();',
    'try { const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm")); const results=[];',
    'const path="C:\\\\Fixture\\\\fixture.exe";',
    'const get=async p=>new Uint8Array(await (await fetch(p)).arrayBuffer());',
    'for (const variant of variants) {',
    '  const provider=await get("/kernelbase"+variant+".dll");',
    '  for (const name of names) {let output="";',
    '    const image=await get("/"+name+".exe");',
    '    const code=await runProcessGroup(module,{[path]:image,"kernelbase.dll":provider},path,',
    '      chunk=>{output+=decoder.decode(chunk);},{baseURL,display:document.body});',
    '    if (output) throw Error("Unexpected guest console output "+output);',
    '    results.push({name,variant,code:code>>>0});',
    '  }',
    '}',
    'out.textContent=JSON.stringify({results});',
    '} catch(e) {out.textContent=JSON.stringify({error:String(e)});}</script>',
  ].join("\n");
  const routes=new Map([["/",[html,"text/html; charset=utf-8"]],
    ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
    ...names.map(name=>["/"+name+".exe",[binary(name),"application/octet-stream"]]),
    ...variants.map(variant=>["/kernelbase"+variant+".dll",[provider(variant),"application/octet-stream"]])]);
  for (const name of [...scripts,"process-worker.js","server-worker.js","shell-watch-broker.js","process.wasm","process-server.wasm"])
    routes.set("/assets/"+name,[get(name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]);
  const server=createServer((req,res)=>{
    const entry=routes.get(req.url);
    if (!entry) return res.writeHead(404).end();
    res.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp"}).end(entry[0]);
  });
  const profile=mkdtempSync(join(tmpdir(),"execute-filetime-systemtime-browser-"));
  let chrome,socket;
  async function wait(probe) {
    for (let i=0;i<900;++i){const v=await probe();if(v)return v;await delay(100);}
    throw Error("Timed out waiting for browser UTC calendar fixture");
  }
  try {
    await new Promise((ok,fail)=>{server.once("error",fail);server.listen(0,"127.0.0.1",ok);});
    chrome=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
      "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
    const active=join(profile,"DevToolsActivePort");
    const port=await wait(()=>existsSync(active) && readFileSync(active,"utf8").split("\n")[0]);
    const pages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
    socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
    await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
    const pending=new Map();let serial=0;
    socket.onmessage=({data})=>{const msg=JSON.parse(data);pending.get(msg.id)?.(msg.result);pending.delete(msg.id);};
    const result=JSON.parse(await wait(async()=>{
      const id=++serial, request=new Promise(ok=>pending.set(id,ok));
      socket.send(JSON.stringify({id,method:"Runtime.evaluate",params:{
        expression:'document.querySelector("output")?.textContent',returnByValue:true}}));
      return (await request)?.result?.value;
    }));
    assert.deepEqual(result.results,expected,JSON.stringify(result));
    console.log("Chromium Workers: actual pinned UTC FILETIME conversion, direct/API-set, all four PE variants.");
  } finally {
    socket?.close();
    if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
      const closed=once(chrome,"close"); chrome.kill(); await closed;
    }
    if (server.listening) await new Promise(ok=>server.close(ok));
    rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
  }
}
