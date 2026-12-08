import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { createServer } from "node:http";
import { stripTypeScriptTypes } from "node:module";
import { tmpdir } from "node:os";
import { extname,join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,capsule,propsys,comctl,gdi,...extra]=process.argv;
assert.ok(runtime&&capsule&&propsys,
  "usage: node lib/tests/shell-associations/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD KEYSTORE_PROPSYS_DLL [COMCTL_PE GDI_ALPHA_PE]|--defaults|--storage-recent");
const defaults=propsys==="--defaults", storage=propsys==="--storage-recent";
const ownership=!!comctl;
assert.ok(!extra.length && ownership===!!gdi && (!ownership || !defaults && !storage));

const here=import.meta.dirname;
const compiledRegistry=stripTypeScriptTypes(readFileSync(join(here,"../../browser/registry.ts"),"utf8"));
const files=new Map([
  ["/",join(here,storage ? "storage-recent-browser.html" : defaults ? "default-properties-browser.html" : "browser.html")],
  ["/registry.mjs",join(here,"registry.mjs")],
  ["/process-group.js",join(runtime,"process-group.js")],
]);
if (!defaults && !storage) files.set("/fixture/propsys.dll",propsys);
if (ownership) {
  files.set("/fixture/comctl32.dll",comctl);
  files.set("/fixture/gdi32.dll",gdi);
  files.set("/assets/user32.dll",join(runtime,"assets","user32.dll"));
}

for (const name of storage ? ["shell32.dll","storage-recent.exe","storage-recent-store.mjs"] :
  defaults ? ["shell32.dll","default-properties.exe","combase.dll"] : ["shell32.dll","shell-association.exe"])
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
  "http://127.0.0.1:"+server.address().port+(ownership ? "/?ownership" : "/"),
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
  if (storage) {
    assert.deepEqual(outcomes.map(value=>value.kind),["enabled","disabled","canceled"]);
    const [enabled,disabled,canceled]=outcomes;
    const upper="C:\\Books\\日本.TXT", lower="C:\\books\\日本.txt";
    const miss="C:\\Books\\Missing.txt", deny="C:\\Books\\Denied.txt";
    const folder="C:\\Books\\Folder.txt", exe="C:\\Books\\Skip.exe", child="C:\\Books\\Child.txt";
    const cancel="C:\\Books\\Canceled.txt";
    assert.equal(enabled.exit,42,JSON.stringify(enabled));
    assert.equal(disabled.exit,42,JSON.stringify(disabled));
    assert.match(canceled.error??"",/AbortError: Desktop closed/);
    assert.deepEqual(enabled.stats,[upper,upper,upper,lower,miss,miss,deny,deny,folder,exe,child]);
    assert.deepEqual(disabled.stats,[upper,miss,deny,folder,exe,child]);
    assert.deepEqual(canceled.stats,[cancel,cancel]);
    assert.deepEqual(enabled.deliveries,[{path:upper,mode:2},{path:upper,mode:3},{path:lower,mode:2}]);
    assert.deepEqual(enabled.local,[{path:lower,mode:2},{path:upper,mode:3}]);
    for (const outcome of [disabled,canceled]) {
      assert.deepEqual(outcome.deliveries,[]);
      assert.deepEqual(outcome.local,[]);
    }
    assert.ok(outcomes.every(outcome=>outcome.events.length===0));
    console.log("Chromium: private #903 stores both opaque modes for existing guest text files only; child, disabled and canceled traffic cannot write history");
  } else if (defaults) {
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
      assert.deepEqual(log.slice(6,12),[
        ["open",".consumer"],["read",".consumer",""],["read",".consumer",""],
        ["open","Fixture.Consumer"],["read","Fixture.Consumer","PreviewDetails"],["read","Fixture.Consumer","PreviewDetails"],
      ]);
      assert.ok(log.some(([,path,name])=>path==="Fixture.Legacy" && name==="Details"));
      assert.ok(!log.some(([op,path])=>op==="unexpected write" || path==="Outside\\Key"));
      for (const [op,path] of fs) {
        assert.equal(op,"read");
        const normal=/^C:\\(?:Fixtures|windows\\system32)\\(?:shell32|propsys|kernel32|kernelbase|ntdll|advapi32)\.dll$/i;
        const pair=/^C:\\(?:Fixtures|windows\\system32)\\(?:comctl32|gdi32|user32)\.dll$/i;
        assert.ok(normal.test(path) || ownership && pair.test(path),path);
      }
    }
    console.log("Chromium: #778 source and named Propsys descriptions compose into a separate #408 guest store for both DLL loading routes"+
      (ownership ? "; each retains and retires a genuine Shell #71 COMCTL pair in the same guest" : ""));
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
