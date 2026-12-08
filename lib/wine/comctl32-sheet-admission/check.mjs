import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,mode]=process.argv.slice(2);
assert(input && process.env.CHROME && (!mode || mode==="--expect-no-reservation"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-no-reservation]");
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-sheet-admission-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work,stdio:"inherit"});
const put=(name,value)=>writeFileSync(join(work,name),value),get=name=>readFileSync(join(work,name));
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetProcessHeap","HeapAlloc","HeapFree","EnterCriticalSection","LeaveCriticalSection","GetModuleHandleW",
      "GetCurrentThreadId","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["IsWindow","IsWindowEnabled","IsWindowVisible","GetWindowThreadProcessId","GetAncestor",
      "GetActiveWindow","RegisterClassW","CreateWindowExW","DefWindowProcW","DestroyWindow"],
    msvcrt:["_cputs"],
  };
  const privateNames=["ExecuteReserveSheetPages","ExecuteReadSheetReservation","ExecuteAdoptReservedSheetPages",
    "ExecuteCloseSheetReservation"];
  function library(name,names,dll=name) {
    put(name+".def","LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib"]);
  }
  for(const [name,names] of Object.entries(symbols)) library(name,names);
  library("admission-probe-import",["CreatePropertySheetPageW","DestroyPropertySheetPage",...privateNames],"comctl32");
  put("comctl32.def",readFileSync(join(import.meta.dirname,"../comctl32-page/page.def"),"utf8")+
    (mode?"":privateNames.join("\n")+"\n"));
  for(const [name,source] of [["page","../comctl32-page/page.c"],["probe","probe.c"]])
    zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      ...(name==="page"&&!mode?["-DEXECUTE_PAGE_SHEET_ADMISSION_FIXTURE"]:[]),
      "-c",join(import.meta.dirname,source),"-o",name+".obj"]);
  zig(["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0",
    "/def:comctl32.def","/out:comctl32.dll","page.obj","kernel32.lib","user32.lib"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","admission-probe-import.lib",...Object.keys(symbols).map(x=>x+".lib")]);
  const pe=get("probe.exe"),comctl=get("comctl32.dll");
  for(const image of [pe,comctl]) assert.equal(image.readUInt16LE(image.readUInt32LE(0x3c)+4),0x8664);
  const digest=bytes=>createHash("sha256").update(bytes).digest("hex");
  console.log("AMD64 page "+digest(comctl)+"; Wasm "+digest(readFileSync(join(out,"assets","process.wasm"))));
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:460px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","sheet-admission.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe"),"comctl32.dll":await read("/comctl32.dll")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if(marker) marks.push(marker);
      },{baseURL,display});
      result.textContent=JSON.stringify({code,marks,remaining:display.querySelectorAll("canvas").length});
    } catch (error) {result.textContent=JSON.stringify({error:String(error)});}
    </script>`;
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if (path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if (path==="/probe.exe") return res.writeHead(200,headers).end(pe);
      if (path==="/comctl32.dll") return res.writeHead(200,headers).end(comctl);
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
    throw Error("Timed out on Chromium property-sheet prerequisite");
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
  if(mode) assert.match(result.error,/Missing export.*Execute(ReserveSheetPages|ReadSheetReservation|AdoptReservedSheetPages|CloseSheetReservation)/);
  else assert.deepEqual(result,{code:42,marks:["header-reserved-then-rolled-back","typed-pages-released-once-in-reverse",
    "retired-owner-rolls-back-before-adoption"],remaining:0});
  console.log(JSON.stringify(result));

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
