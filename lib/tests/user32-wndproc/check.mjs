import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { runInNewContext } from "node:vm";

const [input,mode]=process.argv.slice(2);
assert(input && process.env.CHROME && (!mode || ["--expect-old","--notify","--expect-no-notify"].includes(mode)),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-old|--notify|--expect-no-notify]");
const notify=mode==="--notify" || mode==="--expect-no-notify";
const overlay=mode==="--notify";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-wndproc-fixture-"));
const asset=name=>readFileSync(join(out,"assets",name));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","SetLastError","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["RegisterClassW","RegisterClassA","CreateWindowExW","CreateWindowExA","IsWindowUnicode",
      "GetWindowLongPtrW","GetWindowLongPtrA","SetWindowLongPtrW","SetWindowLongW","CallWindowProcW",
      "DefWindowProcW","DefWindowProcA","DispatchMessageW","DestroyWindow"],
  };
  if (notify) {
    symbols.user32.push("SendMessageW","IsWindow");
    symbols.ntdll=["NtAllocateVirtualMemory","NtProtectVirtualMemory","NtFreeVirtualMemory"];
  }
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,notify ? "notify.c" : "fixture.c"),"-o","probe.obj"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj",...Object.keys(symbols).map(dll=>dll+".lib")]);
  const pe=readFileSync(join(work,"probe.exe"));
  assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  if (!mode) {
    const n=runInNewContext(asset("process-services.js").toString()+"\n([RPC_THREAD_CREATE,RPC_PROCESS_TERMINATE])");
    const wasm=new WebAssembly.Instance(new WebAssembly.Module(asset("process-server.wasm")),
      {transport:{keysChanged(){},wake(){}}}).exports;
    const read=()=>Array.from(new Uint32Array(wasm.memory.buffer,wasm.result(),4));
    assert.equal(wasm.create(0),0);
    const [,,pid,tid]=read();
    assert.equal(wasm.call(tid,n[0],0,0),0);
    const [,sameProcess]=read();
    assert.equal(wasm.create(0),0);
    const [,,foreignPid,foreign]=read();
    try {
      const original=0x140001000n, replacement=0x220001230n;
      const name="Private WndProc Broker";
      new Uint16Array(wasm.memory.buffer,wasm.classNameBuffer(),name.length)
        .set(Array.from(name,ch=>ch.charCodeAt(0)));
      const atom=wasm.registerClass(tid,name.length,original,0);
      const h=wasm.openWindow(tid,32,32,0,atom,0x10cf0000,0,0,0,0);
      assert(h);
      const readCurrent=(proc)=>assert.deepEqual(read().slice(0,2),
        [Number(proc&0xffffffffn),Number(proc>>32n)]);
      assert.equal(wasm.windowProcedure(tid,h,0,0n),0);
      readCurrent(original);
      assert.equal(wasm.windowProcedure(foreign,h,1,replacement)>>>0,0xc0000022);
      readCurrent(0n);
      assert.equal(wasm.windowProcedure(sameProcess,h,0,0n)>>>0,0xc00000bb);
      readCurrent(0n);
      assert.equal(wasm.windowProcedure(tid,h&65535,1,replacement)>>>0,0xc0000008);
      readCurrent(0n);
      assert.equal(wasm.windowProcedure(tid,h,0,0n),0);
      readCurrent(original);
    } finally {
      wasm.finishProcess(foreignPid,0);
      wasm.finishProcess(pid,0);
    }
  }
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      let opened=0;
      const observer=new MutationObserver(events=>{
        for (const event of events) for (const node of event.addedNodes)
          if (node instanceof Element && (node.matches("canvas") || node.querySelector("canvas"))) ++opened;
      });
      observer.observe(display,{subtree:true,childList:true});
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","wndproc.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name==="user32.dll" && ${overlay} ? "user32-notify-fixture.dll" : name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const code=await runProcessGroup(wasm,files,path,()=>{},{baseURL,display});
      observer.disconnect();
      result.textContent=code+","+opened;
    } catch (error) { result.textContent="error: "+String(error); }
    </script>`;
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if (path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if (path==="/probe.exe") return res.writeHead(200,headers).end(pe);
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
    throw Error("Timed out on Chromium guest WNDPROC");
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
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"});
  const result=await until(async()=>{
    const {result}=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
    return result?.value!=="running" ? result?.value : null;
  });
  if (mode==="--expect-old") assert.match(result,/^34,[3-9]\d*$/);
  else if (mode==="--expect-no-notify") assert.match(result,/Missing export SendMessageW in user32[.]dll/i);
  else assert.match(result,/^42,[4-9]\d*$/);
  const label={
    "--expect-old":"Chromium expected red: live Unicode HWND with unavailable WNDPROC",
    "--expect-no-notify":"Chromium expected red: ordinary USER32 still lacks partial SendMessageW",
    "--notify":"Chromium AMD64 opt-in WM_NOTIFY synchronously forwards nested callbacks, signed return and retire",
  }[mode] ?? "Node server isolation; Chromium AMD64 USER32 WndProc get, chain, reject and restore";
  console.log(label+": "+result);
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
