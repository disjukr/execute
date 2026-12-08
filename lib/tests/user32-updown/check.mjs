import { createHash } from "node:crypto";
import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,peer]=process.argv.slice(2);
assert(input && peer && process.env.CHROME,
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME VERIFIED_COMCTL_FIXTURE_DLL");
const companion=readFileSync(resolve(peer)),sha=createHash("sha256").update(companion).digest("hex");
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-updown-check-"));
const asset=name=>readFileSync(join(out,"assets",name));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","SetLastError","GetCommandLineW","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["RegisterClassW","CreateWindowExW","IsWindow","GetWindowLongPtrW","SendMessageW","DefWindowProcW","DestroyWindow"],
    comctl32:["InitCommonControlsEx"],
    msvcrt:["_cputs"],
  };
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"negative.c"),"-o","probe.obj"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj",...Object.keys(symbols).map(dll=>dll+".lib")]);
  const pe=readFileSync(join(work,"probe.exe"));
  assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:400px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const mode=location.search.slice(1);
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const prefix=["C:","ExecuteFixture",""].join(String.fromCharCode(92)),path=prefix+"updown.exe";
      const files={[path]:await read("/probe.exe"),[prefix+"comctl32.dll"]:await read("/comctl32.dll")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name==="user32.dll" ? "user32-updown-fixture.dll" : name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const mark=new TextDecoder().decode(chunk).trim(); if (mark) marks.push(mark);
      },{baseURL,display,testVisibleChildWindows:true,
         testUpDownFixtureSha:mode==="u" ? "0".repeat(64) : "${sha}",commandLine:mode});
      result.textContent=JSON.stringify({code,marks});
    } catch (error) {result.textContent=JSON.stringify({error:String(error)});}
    </script>`;
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if (path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if (path==="/probe.exe") return res.writeHead(200,headers).end(pe);
      if (path==="/comctl32.dll") return res.writeHead(200,headers).end(companion);
      if (path==="/process-group.js" || path==="/style.css" || /^\/assets\/[a-z0-9_.-]+$/.test(path)) {
        const kind={js:"text/javascript",wasm:"application/wasm",css:"text/css"}[path.split(".").at(-1)];
        const bytes=readFileSync(join(out,path.slice(1)));
        return res.writeHead(200,{...headers,"Content-Type":kind ?? "application/octet-stream"}).end(bytes);
      }
      res.writeHead(404).end();
    } catch { if (!res.headersSent) res.writeHead(404); res.end(); }
  }).listen(0,"127.0.0.1");
  await once(server,"listening");
  const profile=join(work,"chrome");
  chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage",
    "--remote-debugging-port=0","--user-data-dir="+profile,"about:blank"],{stdio:"ignore"});
  async function until(check) {
    for (let i=0;i<400;++i) {
      const found=await check();
      if (found) return found;
      await sleep(100);
    }
    throw Error("Timed out on Chromium attested UpDown scope");
  }
  const portFile=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(portFile));
  const port=readFileSync(portFile,"utf8").split("\n")[0];
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,bad)=>{socket.onopen=ok;socket.onerror=bad;});
  let seq=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data), cb=pending.get(reply.id);
    if (cb) {pending.delete(reply.id);cb(reply);}
  };
  const call=(method,params)=>new Promise((ok,bad)=>{
    const id=++seq;
    pending.set(id,reply=>reply.error?bad(reply.error):ok(reply.result));
    socket.send(JSON.stringify({id,method,params}));
  });
  await call("Emulation.setEmulatedMedia",{features:[{name:"prefers-reduced-motion",value:"reduce"}]});
  for (const mode of ["u","s","g"]) {
    await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/?"+mode});
    const result=JSON.parse(await until(async()=>{
      const {result}=await call("Runtime.evaluate",{expression:
        "location.search==="+JSON.stringify("?"+mode)+" && document.querySelector('#result')?.textContent",returnByValue:true});
      return result?.value!=="running" ? result?.value : null;
    }));
    assert.equal(result.error,undefined);
    assert.equal(result.code,42,JSON.stringify({mode,result}));
    assert.deepEqual(result.marks,[mode==="g" ? "checked-typed-message-scope" : "rejected-unauthenticated-class"]);
    console.log("Chromium AMD64 UpDown "+mode+": "+JSON.stringify(result));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
