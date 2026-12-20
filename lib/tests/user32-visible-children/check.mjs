import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,mode]=process.argv.slice(2);
assert(input && process.env.CHROME && (!mode || mode==="--expect-no-child" || mode==="--expect-disabled"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-no-child|--expect-disabled]");
const overlay=mode!=="--expect-no-child",enabled=mode!=="--expect-disabled";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-visible-children-fixture-"));
const asset=name=>readFileSync(join(out,"assets",name));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["RegisterClassW","CreateWindowExW","IsWindow","IsWindowVisible","IsWindowInDestroy",
      "GetWindowLongPtrW","GetWindow","GetParent","GetAncestor","GetClientRect","GetWindowRect","ClientToScreen",
      "DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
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
      const path=["C:","ExecuteFixture","children.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name==="user32.dll" && ${overlay} ? "user32-visible-children-fixture.dll" : name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=new Set();
      let observation, remaining;
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if (marker==="clip-z-live") {
          marks.add(marker);
          const canvas=name=>display.querySelector('canvas[aria-label="Fixture '+name+'"]');
          const root=canvas("parent"),a=canvas("child A"),b=canvas("child B"),c=canvas("grandchild C");
          const childHidden=canvas("hidden descendant");
          if (!root || !a || !b || !c || !childHidden) {observation={missing:true};return;}
          const box=root.getBoundingClientRect();
          const hit=(x,y)=>document.elementFromPoint(box.left+x,box.top+y)?.getAttribute("aria-label") ?? "";
          const readColour=canvas=>Array.from(canvas.getContext("2d").getImageData(0,0,1,1).data);
          observation={shells:display.querySelectorAll(".execute-window").length,
            framedChildren:display.querySelectorAll(".execute-visible-child-fixture .execute-caption").length,
            hidden:!childHidden.getClientRects().length,
            ancestry:a.closest(".execute-window")===root.closest(".execute-window") &&
              c.closest(".execute-visible-child-fixture").parentElement.closest(".execute-visible-child-fixture")===
              a.closest(".execute-visible-child-fixture"),
            hit:[hit(-2,7),hit(1,5),hit(2,12),hit(9,12),hit(24,12),hit(45,12)],
            pixels:[root,a,b,c].map(readColour)};
        } else if (marker==="all-children-closed") {
          marks.add(marker);
          remaining=display.querySelectorAll(".execute-visible-child-fixture").length;
        }
      },{baseURL,display,testVisibleChildWindows:${enabled}});
      result.textContent=JSON.stringify({code,marks:[...marks],observation,remaining});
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
    throw Error("Timed out on Chromium guest child HWND");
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
  const result=JSON.parse(await until(async()=>{
    const {result}=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
    return result?.value!=="running" ? result?.value : null;
  }));
  if (mode) {
    assert.deepEqual(result,{code:40,marks:[]});
    console.log("Expected red: "+mode+" without a real child: "+JSON.stringify(result));
  } else {
    assert.equal(result.error,undefined);
    assert.equal(result.code,42,JSON.stringify(result));
    assert.deepEqual(result.marks,["clip-z-live","all-children-closed"]);
    assert.equal(result.remaining,0);
    assert.deepEqual(result.observation,{
      shells:2,framedChildren:0,hidden:true,ancestry:true,
      hit:["","Fixture grandchild C","Fixture child A","Fixture child A","Fixture child B",""],
      pixels:[[22,24,29,255],[219,44,88,255],[38,70,219,255],[35,241,120,255]],
    });
    console.log("Chromium real nested child HWND placement, clip, z-order and teardown: "+JSON.stringify(result));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
