/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { runInThisContext } from "node:vm";

const [runtime,fixture,winrt]=process.argv.slice(2).map(path=>resolve(path));
if (!runtime || !fixture || !winrt)
  throw Error("Usage: check.mjs RUNTIME STORAGE_PROOF_OUTPUT WINRT_CAPSULE_OUTPUT");
const provider="execute-guest-storage-item-fixture";
const statPaths={
  directory:"C:\\StorageItemProof\\자료",
  file:"C:\\StorageItemProof\\한글 문서.txt",
  replaced:"C:\\StorageItemProof\\changed-kind.txt",
  missing:"C:\\StorageItemProof\\missing.txt",
  protected:"C:\\StorageItemProof\\protected.txt",
  unknown:"C:\\StorageItemProof\\unknown.txt",
};
const checkOrder=[statPaths.missing,statPaths.replaced,statPaths.file,statPaths.directory];
const virtual=new Map([[statPaths.directory,"directory"],[statPaths.file,"file"],[statPaths.replaced,"directory"],
  [statPaths.protected,"file"],[statPaths.unknown,"file"]]);
const app=readFileSync(join(fixture,provider+".exe"));
const companions={
  [provider+".dll"]:readFileSync(join(fixture,provider+".dll")),
  "kernelbase.dll":readFileSync(join(runtime,"assets/kernelbase.dll")),
  "combase.dll":readFileSync(join(winrt,"combase.dll")),
};
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const asset=name=>readFileSync(join(runtime,"assets",name));
const wasm=asset("process.wasm"),module=new WebAssembly.Module(wasm);
const run=runInThisContext(scripts.map(name=>asset(name)).concat("runExecutable").join("\n"));

function node(useProvider) {
  const calls=[];
  const code=run(module,app,()=>{},{
    libraries:companions,
    request(message) {
      if(message.op==="libraryOpen") return {status:2};
      if(message.op===7) return {status:0,values:[message.timeout]};
      assert.equal(message.op,"guestStat");
      assert.equal(message.classify,true);
      calls.push(message.path);
      if(!useProvider) return {status:0x80004001};
      const kind=virtual.get(message.path);
      return {status:kind==="directory" ? 0 : kind==="file" ? 1 : 0x80070002};
    },
  });
  assert.equal(code,useProvider ? 42 : 4);
  assert.deepEqual(calls,useProvider ? checkOrder : checkOrder.slice(0,1));
}
node(false);
node(true);
console.log("Node/Wasm: actual admitted guest file/directory stat, scoped errors, WinRT text and retained COM lifetime (42)");

if (process.env.CHROME) {
  const work=mkdtempSync(join(tmpdir(),"execute-storage-browser-"));
  let server,chrome,socket;
  try {
    const html=`<!doctype html><output id="result"></output><script type="module">
      import {runProcessGroup} from "/process-group.js";
      const result=document.querySelector("#result");
      try {
        const read=async name=>{
          const response=await fetch("/proof/"+name);
          if(!response.ok) throw Error("Missing proof companion "+name);
          return new Uint8Array(await response.arrayBuffer());
        };
        const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
        const provider=${JSON.stringify(provider)}, calls=[];
        const path="C:\\\\Fixture\\\\"+provider+".exe";
        const files=Object.fromEntries(await Promise.all(${JSON.stringify(Object.keys(companions))}.map(
          async name=>[name,await read(name)])));
        files[path]=await read(provider+".exe");
        const entries=new Map(${JSON.stringify([...virtual])});
        const baseURL=new URL("/assets/",location.href);
        const absent=await runProcessGroup(module,files,path,()=>{},{baseURL,display:document.body});
        const code=await runProcessGroup(module,files,path,()=>{},{
          baseURL,display:document.body,
          async statFile(path) {
            calls.push(path);
            const kind=entries.get(path);
            return kind ? {kind} : undefined;
          },
        });
        result.textContent=JSON.stringify({absent,code,calls});
      } catch(error) { result.textContent=JSON.stringify({error:String(error)}); }
    </script>`;
    const routes=new Map([["/",[html,"text/html; charset=utf-8"]],["/process-group.js",[readFileSync(join(runtime,
      "process-group.js")),"text/javascript"]]]);
    for(const name of [...scripts,"server-worker.js","process-worker.js","process.wasm","process-server.wasm"])
      routes.set("/assets/"+name,[asset(name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]);
    for(const [name,bytes] of Object.entries({...companions,[provider+".exe"]:app}))
      routes.set("/proof/"+name,[bytes,"application/octet-stream"]);
    server=createServer((request,response)=>{
      const row=routes.get(request.url);
      if(!row){response.writeHead(404).end();return;}
      response.writeHead(200,{"Content-Type":row[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(row[0]);
    });
    await new Promise((done,reject)=>{server.once("error",reject);server.listen(0,"127.0.0.1",done);});
    chrome=spawn(process.env.CHROME,["--headless=new","--no-first-run","--remote-debugging-port=0",
      "--user-data-dir="+work,"about:blank"],{stdio:"ignore"});
    async function wait(fn) {
      for(let i=0;i<350;++i){const value=await fn();if(value)return value;await sleep(100);}
      throw Error("Chromium StorageItem proof timed out");
    }
    const active=join(work,"DevToolsActivePort");
    await wait(()=>existsSync(active));
    const port=readFileSync(active,"utf8").split("\n")[0];
    const [page]=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
    socket=new WebSocket(page.webSocketDebuggerUrl);
    await new Promise((done,reject)=>{socket.onopen=done;socket.onerror=reject;});
    let next=0;
    const pending=new Map();
    socket.onmessage=({data})=>{const reply=JSON.parse(data);pending.get(reply.id)?.(reply.result);pending.delete(reply.id);};
    function call(method,params) {
      const id=++next;
      return new Promise(done=>{pending.set(id,done);socket.send(JSON.stringify({id,method,params}));});
    }
    await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port});
    const report=JSON.parse(await wait(async()=>{
      const reply=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
      return reply?.result?.value;
    }));
    assert.deepEqual(report,{absent:4,code:42,calls:checkOrder});
    console.log("Chromium initial Worker: scoped guest stat, file/directory IStorageItem plus typed Append retains both references (42)");
  } finally {
    socket?.close();
    if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
      const closed=once(chrome,"close");chrome.kill();await closed;
    }
    if (server) await new Promise(done=>server.close(done));
    rmSync(work,{recursive:true,force:true});
  }
}
