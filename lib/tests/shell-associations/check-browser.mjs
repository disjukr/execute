import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { createServer } from "node:http";
import { stripTypeScriptTypes } from "node:module";
import { tmpdir } from "node:os";
import { extname,join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,capsule,propsys]=process.argv;
assert.ok(runtime&&capsule&&propsys,
  "usage: node lib/tests/shell-associations/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD KEYSTORE_PROPSYS_DLL|--defaults");
const defaults=propsys==="--defaults";
const here=import.meta.dirname;
const compiledRegistry=stripTypeScriptTypes(readFileSync(join(here,"../../browser/registry.ts"),"utf8"));
const files=new Map([
  ["/",join(here,defaults ? "default-properties-browser.html" : "browser.html")],
  ["/registry.mjs",join(here,"registry.mjs")],
  ["/process-group.js",join(runtime,"process-group.js")],
]);
if (!defaults) files.set("/fixture/propsys.dll",propsys);
for (const name of defaults ? ["shell32.dll","default-properties.exe","combase.dll"] : ["shell32.dll","shell-association.exe"])
  files.set("/fixture/"+name,join(capsule,name==="combase.dll" ? "tests/combase.dll" : name));
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js","run.js",
  "process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll"]) files.set("/assets/"+name,join(runtime,"assets",name));
const mime={".html":"text/html",".js":"text/javascript",".mjs":"text/javascript",".wasm":"application/wasm"};
const server=createServer((req,res)=>{
  const path=new URL(req.url,"http://localhost").pathname,file=files.get(path);
  if (!file && path!=="/registry-provider.js") return res.writeHead(404).end();
  res.writeHead(200,{
    "Content-Type":(file ? mime[extname(file)] : mime[".js"]) ?? "application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
  }).end(file ? readFileSync(file) : compiledRegistry);
});
await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
const profile=mkdtempSync(join(tmpdir(),"execute-shell-association-chrome-"));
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
  throw Error("Timed out waiting for Chromium Shell association fixture");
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
    const message=JSON.parse(data),receive=pending.get(message.id);
    if (receive) {
      pending.delete(message.id);
      receive(message);
    }
  };
  const answer=await waitFor(async ()=>{
    const tag=++id,response=new Promise(ok=>pending.set(tag,ok));
    socket.send(JSON.stringify({id:tag,method:"Runtime.evaluate",params:{
      expression:'document.querySelector("#status")?.textContent',returnByValue:true,
    }}));
    const value=(await response).result?.result?.value;
    return value && value!=="Running" && value;
  });
  const { error,outcomes,exit,log,fs }=JSON.parse(answer);
  assert.equal(error,undefined);
  if (defaults) {
    assert.equal(exit,42,JSON.stringify(log));
    assert.ok(log.some(([,path,value])=>path==="Fixture.DateDefaults" && value==="SetDefaultsFor"));
    assert.ok(log.some(([,path,value])=>path==="*" && value==="SetDefaultsFor"));
    assert.ok(!log.some(([op,path])=>op==="unexpected write" ||
      path.startsWith("SystemFileAssociations") || path==="Volatile Environment"));
    for (const [op,path] of fs) {
      assert.equal(op,"read");
      assert.match(path,/^C:\\(?:Fixtures|windows\\system32)\\(?:shell32|combase|kernel32|kernelbase|ntdll|advapi32)\.dll$/i);
    }
    console.log("Chromium: caller-owned date defaults use the live guest UTC clock without Commit or host writes");
  } else {
    assert.deepEqual(outcomes.map(x=>x.hostFirst),[false,true]);
    for (const {exit,log,fs,hostFirst,delivered} of outcomes) {
      assert.equal(exit,42,JSON.stringify(log));
      assert.deepEqual(delivered.map(path=>path.toLowerCase()),
        hostFirst ? ["c:\\windows\\system32\\propsys.dll"] : []);
      assert.deepEqual(log.slice(0,6),[
        ["open",".probe"],["read",".probe",""],["read",".probe",""],
        ["open","Fixture.Prog"],["read","Fixture.Prog","PreviewDetails"],["read","Fixture.Prog","PreviewDetails"],
      ]);
      assert.ok(log.some(([,path,name])=>path==="Fixture.Legacy" && name==="Details"));
      assert.ok(!log.some(([op,path])=>op==="unexpected write" || path==="Outside\\Key"));
      for (const [op,path] of fs) {
        assert.equal(op,"read");
        assert.match(path,/^C:\\(?:Fixtures|windows\\system32)\\(?:shell32|propsys|kernel32|kernelbase|ntdll|advapi32)\.dll$/i);
      }
    }
    console.log("Chromium: ordinal #778 returns genuine keys with catalog and host-first Propsys loading");
  }
} finally {
  socket?.close();
  if (chrome.pid!==undefined && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=new Promise(ok=>chrome.once("exit",ok));
    if (chrome.kill()) await closed;
  }
  await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
