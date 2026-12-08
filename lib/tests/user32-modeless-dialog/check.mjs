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
assert(input && process.env.CHROME && (!mode || ["--expect-ordinary","--expect-disabled","--expect-bad-digest"].includes(mode)),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-ordinary|--expect-disabled|--expect-bad-digest]");
const overlay=mode!=="--expect-ordinary";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-modeless-dialog-probe-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","SetLastError","GetCommandLineW","CreateThread","WaitForSingleObject",
      "GetExitCodeThread","CloseHandle","ExitProcess","GetModuleHandleW","GetProcAddress"],
    user32:["ExecuteCreateOwnedDialogFixture","RegisterClassW","CreateWindowExW","IsWindow","IsWindowEnabled",
      "IsWindowVisible","IsWindowInDestroy","GetWindow","GetParent","GetDlgItem","GetWindowLongW","SetWindowLongW",
      "GetWindowLongPtrW","SetWindowLongPtrW","GetFocus","GetActiveWindow","SetFocus","InvalidateRect",
      "GetMessageW","DispatchMessageW","DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateSolidBrush","DeleteObject"],
    msvcrt:["_cputs"],
  };
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-I",work,"-c",join(import.meta.dirname,"fixture.c"),"-o","probe.obj"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj",...Object.keys(symbols).map(dll=>dll+".lib")]);
  const pe=readFileSync(join(work,"probe.exe"));
  assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  const validSha=createHash("sha256").update(readFileSync(join(out,"assets/user32-modeless-dialog-fixture.dll"))).digest("hex");
  const selected=mode==="--expect-bad-digest" ? "0".repeat(64) : validSha;
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:400px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const prefix=["C:","ExecuteFixture",""].join(String.fromCharCode(92)),path=prefix+"dialog.exe";
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"]) {
        const opted=name==="user32.dll" && ${overlay};
        files[opted ? prefix+name : name]=await read("/assets/"+(opted ? "user32-modeless-dialog-fixture.dll" : name));
      }
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if(marker) marks.push(marker);
      },{baseURL,display,
        dllSearch:${overlay} ? {filesystemFirst:["user32.dll"]} : undefined,testVisibleChildWindows:true,testOwnerModal:true,testModelessDialogFixtureSha:"${mode==="--expect-disabled" ? "" : selected}",commandLine:"${mode?"n":"p"}"});
      result.textContent=JSON.stringify({code,marks,remaining:display.querySelectorAll(".execute-visible-child-fixture").length});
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
    throw Error("Timed out on Chromium modeless dialog");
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
  const evaluate=async expression=>{
    const reply=await call("Runtime.evaluate",{expression,returnByValue:true});
    if(reply.exceptionDetails) throw Error(reply.exceptionDetails.exception?.description ?? reply.exceptionDetails.text);
    return reply.result?.value;
  };
  const done=async()=>{
    const status=await evaluate("document.querySelector('#result')?.textContent");
    return status && status!=="running" ? JSON.parse(status) : null;
  };
  async function key(key,code,windowsVirtualKeyCode) {
    for (const type of ["rawKeyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode});
  }
  async function mark(name) {
    try {
      await until(async()=>{
        const terminal=await done();
        assert.ok(!terminal,JSON.stringify(terminal));
        return await evaluate("window.marks?.includes("+JSON.stringify(name)+")");
      });
    } catch (error) {
      error.message+="; waiting for "+name+", guest marks "+JSON.stringify(await evaluate("window.marks"));
      throw error;
    }
  }
  async function colors(expected) {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      const pixel=await evaluate(`["Dialog A","Dialog B"].map(name=>{
        const node=[...document.querySelectorAll("canvas")].find(c=>c.getAttribute("aria-label")===name);
        return node?.width ? [node.width,node.height,
          [...node.getContext("2d").getImageData(15,13,1,1).data].join(",")] : null;
      })`);
      return JSON.stringify(pixel)===JSON.stringify(expected) ? pixel : null;
    });
  }
  if(mode==="--expect-ordinary"){
    const end=await until(done);
    assert.match(end.error,/Missing export ExecuteCreateOwnedDialogFixture/);
    console.log("Ordinary USER32 not altered: "+JSON.stringify(end));
  } else if(mode){
    const end=await until(done);
    assert.deepEqual(end,{code:40,marks:["modeless-scope-disabled"],remaining:0});
    console.log("Explicitly disabled or wrong USER32 attestation: "+JSON.stringify({mode,end}));
  } else {
    await mark("modeless-dialog-ready");
    const before=await colors([[80,40,"195,55,69,255"],[90,38,"19,99,210,255"]]);
    await until(()=>evaluate('document.querySelector("main")?.contains(document.activeElement)'));
    await key("F6","F6",117);
    await mark("physical-key-dialog");
    const after=await colors([[80,40,"63,201,101,255"],[90,38,"19,99,210,255"]]);
    await key("F7","F7",118);
    const end=await until(done);
    assert.deepEqual(end,{code:42,marks:["modeless-dialog-ready","physical-key-dialog","modeless-cleanup"],remaining:0});
    console.log("Wine dialog extra bytes, real guest callback/result and physical typed child: "+JSON.stringify({before,after,end}));
  }

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
