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
const dll="shell32.dll", exe="probe.exe", guest=String.raw`C:\ShellFixture\probe.exe`;
const get=name=>readFileSync(join(runtime,"assets",name));
const kernelbase=get("kernelbase.dll");
const fresh=readFileSync(join(fixture,dll)), binary=readFileSync(join(fixture,exe));
const scripts=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
const run=runInThisContext(scripts.map(get).concat("runExecutable").join("\n"));
const wasm=get("process.wasm"), module=new WebAssembly.Module(wasm);
function guestTree(image) {
  const win=leaf=>["C:","Attrs",leaf].join(String.fromCharCode(92));
  const file=win("테스트.ExE"),folder=win("Docs"),moving=win("Moving"),denied=win("Denied");
  const files=new Map([[file,image],[win("리을"),image],[win(".hidden"),image]]);
  const directories=new Set([folder,moving,win("문서.v2"),["C:",""].join(String.fromCharCode(92))]);
  const paths=[];
  return {
    paths,
    stat(path) {
      paths.push(path);
      if (path===denied) throw Error("Fixture access denied");
      if (files.has(path)) return {kind:"file"};
      if (directories.has(path)) {
        if (path===moving) directories.delete(path); // Remove after issuing the physical PIDL.
        return {kind:"directory"};
      }
      return undefined;
    },
  };
}
const expected=["테스트.ExE","Docs","Docs","테스트.ExE","테스트.ExE","Missing","Denied","Docs","Docs","Moving","Moving"]
  .map(leaf=>["C:","Attrs",leaf].join(String.fromCharCode(92)));
const displayPaths=["리을","문서.v2","리을","문서.v2","문서.v2","테스트.ExE",".hidden","@root","Missing","Denied"]
  .map(leaf=>(leaf==="@root"?["C:",""]:["C:","Attrs",leaf]).join(String.fromCharCode(92)));
const tree=guestTree(binary);
const node=(mode,request,registryProvider=false)=>run(module,binary,()=>{},{
  libraries:{[dll]:fresh,"kernelbase.dll":kernelbase},commandLine:mode,registryProvider,...(request?{request}:{}),
});
assert.equal(node("A"),42);
assert.equal(node("Q"),42);
function request(q) {
  if (q.op==="libraryOpen") return {status:2};
  if (q.op===7) return {status:0,values:[q.timeout]};
  assert.equal(q.op,"guestStat");
  assert.equal(q.classify,true);
  try {
    const info=tree.stat(q.path);
    return {status:info?.kind==="directory"?0:info?.kind==="file"?1:0x80070002};
  } catch { return {status:0x80070005}; }
}
assert.equal(node("P",request),42);
assert.equal(node("D",request),42);
assert.deepEqual(tree.paths,[...expected,...displayPaths]);
for (const hide of [true,false]) {
  const keys=new Map();
  let serial=0;
  assert.equal(node("H",q=>{
    if (q.op==="registryOpen") {
      keys.set(++serial,q);
      return {status:0,values:[serial]};
    }
    if (q.op==="registryClose") {
      assert.ok(keys.delete(q.handle));
      return {status:0};
    }
    if (q.op!=="registryQuery") return request(q);
    const {handle,path}=keys.get(q.handle);
    if (handle===0x80000001 && path.endsWith("\\Explorer\\Advanced") && q.name==="HideFileExt") {
      new Uint8Array(q.buffer).set([Number(hide),0,0,0]);
      return {status:0,values:[4,4]};
    }
    if (handle===0x80000000 && path===".ExE" && !q.name) {
      const bytes=Buffer.from("exefile\0","utf16le");
      new Uint8Array(q.buffer).set(bytes);
      return {status:0,values:[1,bytes.length]};
    }
    if (handle===0x80000000 && path==="exefile" && q.name==="NeverShowExt")
      return {status:0,values:[1,0]};
    return {status:2};
  },true),42);
  assert.equal(keys.size,0);
}
console.log("Node/Wasm: physical Shell attributes, masks, stale PIDL, missing/denied/no-provider and unchanged invalid flags; true physical display names and shared IShellItem semantics (42).");

if (process.env.CHROME) {
  const html=`<!doctype html><output>running</output><script type="module">
  import { runProcessGroup } from "/process-group.js";
  const out=document.querySelector("output");
  const get=async name=>new Uint8Array(await (await fetch("/fixtures/"+name)).arrayBuffer());
  const guest=${JSON.stringify(guest)},dll=${JSON.stringify(dll)};
  try {
    const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
    const [app,shell,kernelbase]=await Promise.all([get("probe.exe"),get("shell32.dll"),get("kernelbase.dll")]);
    const tree=(${guestTree})(app);
    const execute=(commandLine,statFile)=>runProcessGroup(wasm,{[guest]:app,[dll]:shell,"kernelbase.dll":kernelbase},guest,()=>{},{
      baseURL:new URL("/assets/",location.href),display:document.body,commandLine,...(statFile?{statFile}:{}),
    });
    const codes=[await execute("A"),await execute("Q"),await execute("P",tree.stat),await execute("D",tree.stat)];
    out.textContent=JSON.stringify({codes,paths:tree.paths});
  } catch(e) {out.textContent=JSON.stringify({error:String(e)});}
  </script>`;
  const routes=new Map([["/",[html,"text/html; charset=utf-8"]],
    ["/process-group.js",[readFileSync(join(runtime,"process-group.js")),"text/javascript"]],
    ["/openal.js",[readFileSync(join(runtime,"openal.js")),"text/javascript"]],
    ["/stream-stretch.js",[readFileSync(join(runtime,"stream-stretch.js")),"text/javascript"]],
    ["/fixtures/probe.exe",[binary,"application/octet-stream"]],
    ["/fixtures/kernelbase.dll",[kernelbase,"application/octet-stream"]],
    ["/fixtures/shell32.dll",[fresh,"application/octet-stream"]]]);
  for (const name of [...scripts,"process-worker.js","server-worker.js","process.wasm","process-server.wasm"])
    routes.set("/assets/"+name,[get(name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]);
  const server=createServer((request,response)=>{
    const entry=routes.get(request.url);
    if (!entry) return response.writeHead(404).end();
    response.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(entry[0]);
  });
  const profile=mkdtempSync(join(tmpdir(),"execute-fileinfo-attributes-browser-"));
  let chrome,socket;
  async function wait(probe) {
    for (let i=0;i<300;++i) { const value=await probe(); if (value) return value; await delay(100); }
    throw Error("Timed out on AMD64 Chromium file attributes fixture");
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
    assert.deepEqual(result,{codes:[42,42,42,42],paths:[...expected,...displayPaths]});
    console.log("Chromium checked all 21 expected paths. All four missing-provider and actual-data modes returned 42.");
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
console.log(JSON.stringify({shell32:hash(fresh),program:hash(binary),wasm:hash(wasm)}));
