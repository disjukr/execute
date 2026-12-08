import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,alphaPath,mode]=process.argv.slice(2);
assert(input && alphaPath && process.env.CHROME && (!mode || mode==="--expect-no-append"),
  "Usage: ZIG=zig CHROME=chromium node check-append-browser.mjs RUNTIME OPT_IN_COMPACT_ALPHA_GDI [--expect-no-append]");
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-owned-pair-append-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work,stdio:"inherit"});
const put=(name,value)=>writeFileSync(join(work,name),value),get=name=>readFileSync(join(work,name));
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetCurrentThreadId","GetProcessHeap","HeapAlloc","HeapFree","CreateThread",
      "WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    ntdll:["RtlEnterCriticalSection","RtlLeaveCriticalSection"],
    user32:["RegisterClassW","CreateWindowExW","DefWindowProcW","InvalidateRect","BeginPaint",
      "EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateCompatibleDC","DeleteDC","CreateDIBSection","SelectObject","DeleteObject",
      "GetObjectW","BitBlt","GdiAlphaBlend","CreateSolidBrush"],
    msvcrt:["_cputs"],
  };
  const base=readFileSync(join(import.meta.dirname,"imagelist.def"),"utf8").trim().split(/\r?\n/).slice(2);
  const raster=["ImageList_Add","ImageList_Draw","ExecuteBeginOwnedImageListPair","ExecuteAppendOwnedImageListPixels",
    "ExecuteCommitOwnedImageListPair","ExecuteBorrowOwnedImageListPair","ExecuteRetireOwnedImageListPair",
    "ExecuteTestReadOwnedImagePixel"];
  const append=["ExecuteBeginOwnedImageListAppend","ExecuteStageOwnedImageListAppendPixels",
    "ExecuteCommitOwnedImageListAppend","ExecuteAbortOwnedImageListAppend"];
  function lib(name,names,dll=name) {
    put(name+".def","LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib"]);
  }
  for(const [dll,names] of Object.entries(symbols)) lib(dll,names);
  lib("append-test-import",[...base,...raster,...append],"comctl32");
  put("comctl32.def","LIBRARY comctl32.dll\nEXPORTS\n"+[...base,...raster,...(mode?[]:append)].join("\n")+"\n");
  for(const name of ["imagelist","alpha-append-probe"]) {
    zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      ...(name==="imagelist"?["-DCOMCTL_RASTER","-DCOMCTL_ALPHA_PAIR","-DCOMCTL_ALPHA_DRAW",...(mode?[]:["-DCOMCTL_ALPHA_APPEND"])]:[]),
      "-c",join(import.meta.dirname,name+".c"),"-o",name+".obj"]);
  }
  zig(["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0",
    "/def:comctl32.def","/out:comctl32.dll","imagelist.obj","gdi32.lib","kernel32.lib","ntdll.lib"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","alpha-append-probe.obj","append-test-import.lib",...Object.keys(symbols).map(dll=>dll+".lib")]);
  const pe=get("probe.exe"),comctl=get("comctl32.dll"),alpha=readFileSync(resolve(alphaPath));
  for(const image of [pe,comctl,alpha]) assert.equal(image.readUInt16LE(image.readUInt32LE(0x3c)+4),0x8664);
  const sha=image=>createHash("sha256").update(image).digest("hex");
  console.log("Scoped COMCTL "+sha(comctl)+"; compact alpha "+sha(alpha));
  const samples=[[4,20],[18,35],[19,35],[20,35],[28,4],[58,35],[59,35],[60,35],
    [64,20],[78,35],[79,35],[80,35],[84,4],[114,35],[115,35],[116,35],[5,43],[0,0]];
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:460px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","owned-pair.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe"),"comctl32.dll":await read("/comctl32.dll")};
      for (const name of ["user32.dll","kernelbase.dll"]) files[name]=await read("/assets/"+name);
      files["gdi32.dll"]=await read("/gdi32-compact-alpha-fixture.dll");
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const frames=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        const node=display.querySelector("canvas[aria-label='Paired tiles']");
        if(!node || node.width!==124 || node.height!==54) {frames.push([marker,"no owned canvas"]);return;}
        const ctx=node.getContext("2d");
        frames.push([marker,${JSON.stringify(samples)}.map(([x,y])=>Array.from(ctx.getImageData(x,y,1,1).data))]);
      },{baseURL,display});
      result.textContent=JSON.stringify({code,frames,remaining:display.querySelectorAll("canvas").length});
    } catch (error) {result.textContent=JSON.stringify({error:String(error)});}
    </script>`;
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if (path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if (path==="/probe.exe") return res.writeHead(200,headers).end(pe);
      if (path==="/comctl32.dll") return res.writeHead(200,headers).end(comctl);
      if (path==="/gdi32-compact-alpha-fixture.dll") return res.writeHead(200,headers).end(alpha);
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
    throw Error("Timed out on exact Chromium paired image-list append");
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
  const result=await until(done);
  if(mode) assert.match(result.error,/Missing export.*Execute(Begin|Abort|Stage|Commit)OwnedImageListAppend/);
  else {
    const w=[255,255,255,255],a=[159,191,143,255],b=[218,218,218,255],
          c=[63,199,71,255],d=[63,79,175,255],normal=[38,76,114,255];
    const old=[a,a,w,w,b,b,w,w],before=[...old,w,w,w,w,w,w,w,w,normal,w];
    const after=[...old,c,c,w,w,d,d,w,w,normal,w];
    assert.deepEqual(result,{code:42,frames:[["pair-before",before],["pair-committed",after],
      ["pair-retained",after]],remaining:0});
  }
  console.log(JSON.stringify(result));

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
