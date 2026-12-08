import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,mode]=process.argv.slice(2);
assert(input && process.env.CHROME && (!mode || mode==="--expect-no-modal" || mode==="--expect-disabled"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-no-modal|--expect-disabled]");
const overlay=mode!=="--expect-no-modal",enabled=mode!=="--expect-disabled";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-owner-modal-fixture-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["RegisterClassW","CreateWindowExW","IsWindow","IsWindowVisible","IsWindowInDestroy",
      "IsWindowEnabled","GetWindow","GetFocus","GetActiveWindow","SetFocus","ExecuteEnterOwnerModalFixture",
      "GetMessageW","DispatchMessageW","DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateSolidBrush","DeleteObject"],
    msvcrt:["_cputs"],
  };
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"fixture.c"),"-o","probe.obj"]);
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
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","owner-modal.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name==="user32.dll" && ${overlay} ? "user32-owner-modal-fixture.dll" : name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim(); if(marker) marks.push(marker);
      },{baseURL,display,testVisibleChildWindows:true,testOwnerModal:${enabled}});
      result.textContent=JSON.stringify({code,marks,remaining:display.querySelectorAll("canvas").length});
    } catch (error) {result.textContent=JSON.stringify({error:String(error)});}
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
    throw Error("Timed out on Chromium owner modal");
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
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"});
  const evaluate=async expression=>(await call("Runtime.evaluate",{expression,returnByValue:true})).result?.value;
  async function done() {
    const text=await evaluate("document.querySelector('#result')?.textContent");
    return text && text!=="running" && JSON.parse(text);
  }
  async function marker(name) {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      return await evaluate("window.marks?.includes("+JSON.stringify(name)+")");
    });
  }
  async function canvas(label,colour) {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      return evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="'+${JSON.stringify(label)}+'"]');
        if (!node || !node.getClientRects().length) return null;
        if (node.getContext("2d").getImageData(20,20,1,1).data.join(",")!==${JSON.stringify(colour)}) return null;
        const {left,top}=node.getBoundingClientRect();
        if(document.elementFromPoint(left+24,top+21)!==node) return null;
        return {x:left+24,y:top+21};
      })()`);
    });
  }
  async function click(label,colour) {
    const {x,y}=await canvas(label,colour);
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
  }
  async function keyboard(key,code,windowsVirtualKeyCode) {
    for (const type of ["rawKeyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode});
  }
  if (mode) {
    const result=await until(done);
    if(mode==="--expect-no-modal")
      assert.match(result.error,/Missing export.*ExecuteEnterOwnerModalFixture/);
    else assert.deepEqual(result,{code:40,marks:[],remaining:0});
    console.log("Expected disabled modal path: "+JSON.stringify(result));
  } else {
    await marker("nested-ready");
    await click("Owner","36,57,93,255");
    await keyboard("k","KeyK",75);
    await click("Outer","65,99,124,255");
    await keyboard("k","KeyK",75);
    await click("Nested","208,97,57,255");
    await keyboard("m","KeyM",77);
    await marker("outer-restored");
    await until(()=>evaluate('document.activeElement?.getAttribute("aria-label")==="Outer"'));
    await keyboard("m","KeyM",77);
    await marker("owner-restored");
    await until(()=>evaluate('document.activeElement?.getAttribute("aria-label")==="Owner"'));
    await keyboard("m","KeyM",77);
    const result=await until(done);
    assert.deepEqual(result,{code:42,marks:["nested-ready","outer-restored","owner-restored","closed-with-real-callbacks"],remaining:0});
    console.log("Chromium exact modal owner/nested real hardware and focus restoration: "+JSON.stringify(result));
  }

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
