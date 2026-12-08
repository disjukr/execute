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

const [runtime, fixture]=process.argv.slice(2);
if (!runtime || !fixture) throw Error("Usage: check.mjs RUNTIME FIXTURE");
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const get=name=>readFileSync(join(runtime,"assets",name));
const base="execute-software-terminal-fixture", dll=base+".dll", exe=base+".exe";
const provider=readFileSync(join(fixture,dll)), binary=readFileSync(join(fixture,exe));
// Ordinary Node/Wasm cannot schedule a real guest child Worker. Chromium
// separately runs those two modes through the production process manager.
const modes=["S","A","Z","V","C","E","I","N","H","K"], workers=["T","W"];
const expected=m=>m.map(mode=>({mode,code:{
  S:0xe0427a69,A:0xe0427a69,Z:0xe0427a69,V:0xc000000d,C:0xc0000025,E:0xc00000bb,
  I:0xc0000026,N:0xc00000bb,H:0xc00000bb,K:0xc00000bb,T:0xe0427a69,W:0xc00000bb,
}[mode],output:"SACEINT".includes(mode)?"GUEST FILTER\n":""}));
const decoder=new TextDecoder();
const before=get("run.js").toString();
const call="    consoleWrite(ptr, length) { write(new Uint8Array(core.memory.buffer, Number(ptr), length)); },";
assert.equal(before.split(call).length,2);
const splice=String.raw`
    consoleWrite(ptr, length) {
      const raw=new Uint8Array(core.memory.buffer, Number(ptr), length);
      const msg=new TextDecoder().decode(raw.slice());
      if (msg.startsWith("SEH-SWAP: ")) {
        const a=msg.trim().slice(10).split(" ").map(s=>BigInt("0x"+s));
        if (a.length!==2) throw Error("Bad private fixture registration signal");
        // Preserve original guest ABI arguments; no JS/native filter invocation.
        core.scatter(a[1],0n,8,core.executeExchangeGuestSoftwareFilterV1(a[0]));
        return;
      }
      if (msg.startsWith("SEH-RAISE: ")) {
        const a=msg.trim().slice(11).split(" ").map(s=>BigInt("0x"+s));
        if (a.length!==4) throw Error("Bad private fixture Raise signal: "+msg);
        // The sole test adapter; the runtime validates the original exception,
        // establishes exhaustion and executes the actual guest machine code.
        const result=core.executeGuestSoftwareTerminalV1(a[0],a[1],Number(a[2]));
        core.scatter(a[3],0n,4,BigInt(result>>>0));
        return;
      }
      write(raw);
    },
`;
const marker=before.replace(call,splice);
const code=scripts.map(name=>name==="run.js"?marker:get(name).toString()).concat("runExecutable").join("\n");
const module=new WebAssembly.Module(get("process.wasm"));
const run=runInThisContext(code);
assert.deepEqual(modes.map(mode=>{
  let output="";
  const code=run(module,binary,bytes=>output+=decoder.decode(bytes),{commandLine:mode,libraries:{[dll]:provider}});
  return {mode,code:code>>>0,output};
}),expected(modes));
assert.throws(()=>run(module,binary,()=>{},{commandLine:"S"}),/Missing dependency execute-software-terminal-fixture.dll/i);
console.log("Node/Wasm: real pinned software Raise, original same-thread terminal filter and explicit unsupported cases.");

if (process.env.CHROME) {
  const html=[
    '<!doctype html><output></output><script type="module">',
    'import {runProcessGroup} from "/process-group.js";',
    'const out=document.querySelector("output"), baseURL=new URL("/assets/",location.href);',
    'const modes='+JSON.stringify([...modes,...workers])+', decoder=new TextDecoder();',
    'try { const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));',
    'const image=new Uint8Array(await (await fetch("/fixture.exe")).arrayBuffer()); const provider=new Uint8Array(await (await fetch("/provider.dll")).arrayBuffer()); const results=[];',
    'const path="C:\\\\Fixture\\\\fixture.exe";',
    'for (const mode of modes) {let output="";',
    'const code=await runProcessGroup(module,{[path]:image,"execute-software-terminal-fixture.dll":provider},path,',
    'chunk=>{output+=decoder.decode(chunk);},{baseURL,display:document.body,commandLine:mode});',
    'results.push({mode,code:code>>>0,output});}',
    'out.textContent=JSON.stringify({results});',
    '} catch(e) {out.textContent=JSON.stringify({error:String(e)});}</script>',
  ].join("\n");
  const routes=new Map([["/",[html,"text/html; charset=utf-8"]],
    ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
    ["/fixture.exe",[binary,"application/octet-stream"]],["/provider.dll",[provider,"application/octet-stream"]]]);
  for (const name of [...scripts,"process-worker.js","server-worker.js","process.wasm","process-server.wasm"])
    routes.set("/assets/"+name,[name==="run.js"?marker:get(name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]);
  const server=createServer((req,res)=>{
    const entry=routes.get(req.url);
    if (!entry) return res.writeHead(404).end();
    res.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp"}).end(entry[0]);
  });
  const profile=mkdtempSync(join(tmpdir(),"execute-static-unwind-browser-"));
  let chrome,socket;
  async function wait(probe) {
    for (let i=0;i<300;++i){const v=await probe();if(v)return v;await delay(100);}
    throw Error("Timed out waiting for browser static unwind fixture");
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
    assert.deepEqual(result.results,expected([...modes,...workers]),JSON.stringify(result));
    console.log("Chromium Workers: exact terminal filter invocation and process-owned exchange across actual guest threads; unsupported child dispatch.");
  } finally {
    socket?.close();
    if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
      const closed=once(chrome,"close"); chrome.kill(); await closed;
    }
    if (server.listening) await new Promise(ok=>server.close(ok));
    rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
  }
}
