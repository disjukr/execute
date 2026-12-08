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
const exe=readFileSync(join(fixture,"execute-static-unwind-fixture.exe"));
const modes=["S","P","M","E","B","O","W","I","R","T","Q","J"];
const expected=modes.map((mode,i)=>({mode,code:42,output:"PASS "+i+"\n"}));
const decoder=new TextDecoder();
const before=get("run.js").toString();
const call="    consoleWrite(ptr, length) { write(new Uint8Array(core.memory.buffer, Number(ptr), length)); },";
assert.equal(before.split(call).length,2);
const splice=String.raw`
    consoleWrite(ptr, length) {
      const raw=new Uint8Array(core.memory.buffer, Number(ptr), length);
      const msg=new TextDecoder().decode(raw.slice());
      if (msg.startsWith("STATIC-SEARCH ")) {
        const fields=msg.trim().slice(14).split(" ").map(x=>BigInt("0x"+x));
        if (fields.length!==6) throw Error("Incorrect authored first-chance signal "+msg);
        const [ctx,out,ip,sp,root,handler]=fields;
        const mode=options.commandLine, index="RTQJ".indexOf(mode);
        const expected=[0,0,0xc0000225,0xc00000bb][index];
        const at=(a,n)=>core.gather(a,BigInt(n),8);
        const got=core.executeStaticUnwindSearchV1(ctx,out)>>>0;
        if (got!==expected) throw Error("Unexpected static search status "+mode+" "+got.toString(16));
        if (at(ctx,0xf8)!==ip || at(ctx,0x98)!==sp) throw Error("Search rewrote original CONTEXT");
        if (got) {
          if (at(out,0)!==0x1234567824689123n || at(out,8)!==0x1357902468abcdefn)
            throw Error("Incomplete search modified output");
        } else {
          const tag=at(out,0), image=at(out,8), table=at(out,24), frames=tag>>32n;
          const begin=image+core.gather(table,0n,4), end=image+core.gather(table,4n,4);
          if (mode==="R" ? (tag&0xffffffffn)!==2n || frames!==2n || root<begin ||
              root>=end || at(out,40)!==0n : tag!==0x100000001n || at(out,40)!==handler)
            throw Error("Incorrect bounded search result "+mode+" "+[tag,root,begin,end,at(out,40)].map(x=>x.toString(16)));
        }
        write(new TextEncoder().encode("PASS "+(index+8)+"\n"));
        return;
      }
      if (!msg.startsWith("STATIC-UNWIND ")) { write(raw); return; }
      const fields=msg.trim().slice(14).split(" ").map(x=>BigInt("0x"+x));
      if (fields.length!==10) throw Error("Malformed authored fixture signal "+msg);
      const [ctx,out,owned,ip,sp,next,final,frame,handler,begin]=fields;
      const mode=options.commandLine;
      const index="SPMEBOWI".indexOf(mode);
      const want=[0,0,0xc0000225,0xc00000bb,0xc0000028,0xc0000028,0xc00000ff,0xc0000005][index];
      const at=(a,n)=>core.gather(a,BigInt(n),8);
      const got=core.executeStaticUnwindStepV1(ctx,out)>>>0;
      if (got!==want) throw Error("Unexpected private unwind status "+mode+" "+got.toString(16)+" expected "+want.toString(16));
      if (got) {
        if (at(ctx,0xf8)!==ip || at(ctx,0x98)!==sp || at(owned,0)!==0x1357902468abcdefn)
          throw Error("Rejected frame modified output/context");
      } else {
        if (at(ctx,0xf8)!==next || at(ctx,0x98)!==final || at(ctx,0xd8)!==0x1122334455667788n ||
            at(owned,8)!==ip || at(owned,24)!==frame || at(owned,32)!==handler)
          throw Error("Unexpected static snapshot "+mode+" "+[at(ctx,0xf8),at(ctx,0x98),at(ctx,0xd8),at(owned,8),at(owned,24),at(owned,32)].map(x=>x.toString(16)));
        const image=at(owned,0), entry=at(owned,16), data=at(owned,40), end=at(owned,48);
        if (!image || !entry || core.gather(entry,0n,4)+image!==begin ||
            (handler ? !data || data>=end || core.gather(data,0n,4)!==0x93021badn : data || end))
          throw Error("Incorrect PE-owned exception snapshot");
      }
      write(new TextEncoder().encode("PASS "+index+"\n"));
    },
`;
const marker=before.replace(call,splice);
const code=scripts.map(name=>name==="run.js"?marker:get(name).toString()).concat("runExecutable").join("\n");
const module=new WebAssembly.Module(get("process.wasm"));
const run=runInThisContext(code);
assert.deepEqual(modes.map(mode=>{
  let output="";
  const code=run(module,exe,bytes=>output+=decoder.decode(bytes),{commandLine:mode});
  return {mode,code:code>>>0,output};
}),expected);
console.log("Node/Wasm: static PE steps, genuine C entry exhaustion, FLS callback negative and exact statuses.");

if (process.env.CHROME) {
  const html=[
    '<!doctype html><output></output><script type="module">',
    'import {runProcessGroup} from "/process-group.js";',
    'const out=document.querySelector("output"), baseURL=new URL("/assets/",location.href);',
    'const modes='+JSON.stringify(modes)+', decoder=new TextDecoder();',
    'try { const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));',
    'const image=new Uint8Array(await (await fetch("/fixture.exe")).arrayBuffer()); const results=[];',
    'const path="C:\\\\Fixture\\\\fixture.exe";',
    'for (const mode of modes) {let output="";',
    'const code=await runProcessGroup(module,{[path]:image},path,',
    'chunk=>{output+=decoder.decode(chunk);},{baseURL,display:document.body,commandLine:mode});',
    'results.push({mode,code:code>>>0,output});}',
    'out.textContent=JSON.stringify({results});',
    '} catch(e) {out.textContent=JSON.stringify({error:String(e)});}</script>',
  ].join("\n");
  const routes=new Map([["/",[html,"text/html; charset=utf-8"]],
    ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
    ["/fixture.exe",[exe,"application/octet-stream"]]]);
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
    assert.deepEqual(result.results,expected,JSON.stringify(result));
    console.log("Chromium initial Workers: terminal root proven apart from handler candidates, missing metadata and FLS callback return.");
  } finally {
    socket?.close();
    if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
      const closed=once(chrome,"close"); chrome.kill(); await closed;
    }
    if (server.listening) await new Promise(ok=>server.close(ok));
    rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
  }
}
