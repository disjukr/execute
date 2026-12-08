import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,mode]=process.argv.slice(2);
assert(input && process.env.CHROME && (!mode || mode==="--expect-no-edit" || mode==="--expect-disabled"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME [--expect-no-edit|--expect-disabled]");
const overlay=mode!=="--expect-no-edit",enabled=mode!=="--expect-disabled";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-edit-fixture-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"],
    user32:["RegisterClassW","CreateWindowExW","GetParent","IsWindow","IsWindowUnicode","GetClassNameW",
      "GetWindowLongPtrW","GetWindowTextLengthW","GetWindowTextW","SetWindowTextW","GetFocus","GetActiveWindow",
      "SetFocus","CallWindowProcW","GetMessageW","DispatchMessageW",
      "DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateSolidBrush","DeleteObject","AddFontMemResourceEx","RemoveFontMemResourceEx","CreateFontIndirectW"],
    msvcrt:["_cputs"],
  };
  const font=readFileSync(join(import.meta.dirname,"../fixtures/execute-metrics.ttf"));
  writeFileSync(join(work,"font.inc"),"static const unsigned char font_bytes[]={"+[...font].join(",")+"};\n");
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
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:400px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","edit.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"])
        files[name]=await read("/assets/"+(name==="user32.dll" && ${overlay} ? "user32-edit-fixture.dll" : name));
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if(marker) marks.push(marker);
      },{baseURL,display,testVisibleChildWindows:${enabled}});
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
    throw Error("Timed out on Chromium Edit HWND");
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
  const done=async()=>{
    const status=await evaluate("document.querySelector('#result')?.textContent");
    return status && status!=="running" ? JSON.parse(status) : null;
  };
  async function key(key,code,windowsVirtualKeyCode) {
    for (const type of ["rawKeyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode});
  }
  async function expectPaint(marker,wantA,wantB,accept=()=>true) {
    return until(async()=>{
      const failed=await done();
      assert.equal(failed,null,JSON.stringify(failed));
      const obs=await evaluate(`(()=>{
        if(!window.marks?.includes("${marker}")) return null;
        return ["Edit A","Edit B"].map(label=>{
          const cvs=document.querySelector('canvas[aria-label="'+label+'"]');
          if (!cvs) return null;
          const data=cvs.getContext("2d").getImageData(0,0,cvs.width,cvs.height).data;
          const edge=[...data.slice(0,4)].join(",");
          let ink=0,width=0;
          for (let y=2;y<cvs.height-1;y++) for (let x=2;x<cvs.width-1;x++) {
            const i=(y*cvs.width+x)*4;
            if(data[i]<88 && data[i+1]<88 && data[i+2]<88 && data[i+3]===255) { ink++; width=Math.max(width,x); }
          }
          return {edge,ink,width};
        });
      })()`);
      if (!obs || !obs.every(x=>x && x.ink>0) || obs[0].edge!==wantA || obs[1].edge!==wantB || !accept(obs)) return null;
      return obs;
    });
  }
  if (mode) {
    const result=await until(done);
    assert.deepEqual(result,{code:40,marks:[],remaining:0});
    console.log("Expected red: "+mode+" has no real opt-in Edit child");
  } else {
    const selected="33,100,212,255", plain="98,106,119,255";
    const first=await expectPaint("editing-a",selected,plain);
    await key("End","End",35);
    await key("Backspace","Backspace",8);
    const second=await expectPaint("editing-b",plain,selected);
    assert.ok(second[0].ink<first[0].ink && second[0].width<first[0].width && second[1].ink===first[1].ink,
      JSON.stringify({first,second}));
    await key("End","End",35);
    await key("Backspace","Backspace",8);
    const third=await expectPaint("edited-b",plain,selected,now=>
      now[1].ink<second[1].ink && now[1].width<second[1].width && now[0].ink===second[0].ink);
    await key("Enter","Enter",13);
    const result=await until(done);
    assert.deepEqual(result,{code:42,marks:["editing-a","editing-b","edited-b","all-closed"],remaining:0});
    console.log("Chromium opt-in Unicode Edit text, focus, owned parent notifications, exact child raster and physical keyboard: "+JSON.stringify({first,second,third,result}));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
