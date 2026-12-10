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
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-child-position-fixture-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","SetLastError","GetCommandLineW","CreateThread","WaitForSingleObject",
      "GetExitCodeThread","CloseHandle","ExitProcess","GetModuleHandleW","GetProcAddress"],
    user32:["RegisterClassW","CreateWindowExW","IsWindow","SetWindowPos","IsWindowEnabled",
      "GetWindowLongPtrW","SetWindowLongPtrW","GetFocus","GetActiveWindow","GetWindowRect","GetClientRect",
      "MapWindowPoints","ClientToScreen","GetDlgItem","SetFocus","CallWindowProcW","GetMessageW","DispatchMessageW",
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
  const validSha=createHash("sha256").update(readFileSync(join(out,"assets/user32-child-position-fixture.dll"))).digest("hex");
  const selected=mode==="--expect-bad-digest" ? "0".repeat(64) : validSha;
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:400px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const prefix=["C:","ExecuteFixture",""].join(String.fromCharCode(92)),path=prefix+"position.exe";
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"]) {
        const opted=name==="user32.dll" && ${overlay};
        files[opted ? prefix+name : name]=await read("/assets/"+(opted ? "user32-child-position-fixture.dll" : name));
      }
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if(marker) marks.push(marker);
      },{baseURL,display,testVisibleChildWindows:true,testOwnerModal:true,testChildPositionFixture:${mode!=="--expect-disabled"},testEditUser32FixtureSha:"${selected}",commandLine:"${!overlay?"o":mode?"n":"p"}"});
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
    throw Error("Timed out on Chromium positioned child");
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
  async function pixelState(width,height,expectedX,expectedY) {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      return await evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="ABC"]');
        if (!node || node.width!==${width} || node.height!==${height}) return null;
        const box=node.getBoundingClientRect(), pane=document.querySelector('canvas[aria-label="Nested clip"]');
        const parent=pane?.getBoundingClientRect();
        if (!parent || Math.abs(box.left-parent.left-(${expectedX}))>.01 ||
            Math.abs(box.top-parent.top-(${expectedY}))>.01) return null;
        const data=node.getContext("2d").getImageData(0,0,node.width,node.height).data;
        let ink=0;
        for(let y=2;y<Math.min(node.height-1,19);y++)for(let x=2;x<node.width-1;x++){
          const i=(y*node.width+x)*4;
          if(data[i]<80&&data[i+1]<80&&data[i+2]<80&&data[i+3]===255)ink++;
        }
        if (ink<20) return null;
        const rgb=[...data.slice(0,4)].join(",");
        return {x:box.left,y:box.top,ink,rgb,w:node.width,h:node.height};
      })()`);
    }).catch(async error=>{
      error.message+="; raster "+width+"x"+height+" and marks: "+
        JSON.stringify(await evaluate(`({marks:window.marks,nodes:[...document.querySelectorAll("canvas")].map(c=>({label:c.getAttribute("aria-label"),w:c.width,h:c.height,rect:c.getBoundingClientRect().toJSON(),
          edge:c.width&&c.height?[...c.getContext("2d").getImageData(0,0,1,1).data]:null,
          counts:(()=>{const rgba=c.getContext("2d").getImageData(0,0,c.width,c.height).data;
            let dark=0,white=0;for(let i=0;i<rgba.length;i+=4){if(rgba[i+3]!==255)continue;
              if(rgba[i]<80&&rgba[i+1]<80&&rgba[i+2]<80)dark++;
              if(rgba[i]===250&&rgba[i+1]===250&&rgba[i+2]===250)white++;}return [dark,white];})()}))})`));
      throw error;
    });
  }
  async function hit(x,y,label) {
    const got=await evaluate(`document.elementFromPoint(${x},${y})?.getAttribute("aria-label")`);
    assert.equal(got===label,true,`point ${x},${y}: expected ${label}, got ${got}`);
  }
  async function click(x,y) {
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",x,y,button:"none"});
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
  }
  if (mode==="--expect-ordinary") {
    const result=await until(done);
    assert.equal(result.code,40,JSON.stringify(result));
    assert.deepEqual(result.marks,["ordinary-scope"]);
    console.log("Ordinary USER32 preserves placement when unsupported frame changes are requested.");
  } else if (mode) {
    const result=await until(done);
    assert.equal(result.code,40,JSON.stringify(result));
    assert.deepEqual(result.marks,["scope-disabled"]);
    console.log("No authenticated placement: "+JSON.stringify({mode,result}));
  } else {
    await mark("placement-ready");
    const initial=await pixelState(142,30,-9,7);
    assert.equal(initial.rgb,"33,100,212,255");
    await hit(initial.x+29,initial.y+8,"ABC");
    assert.notEqual(await evaluate(`document.elementFromPoint(${initial.x+3},${initial.y+8})?.getAttribute("aria-label")`),"ABC");
    await click(initial.x+29,initial.y+8);
    await mark("moved-and-resized");
    const moved=await pixelState(82,20,55,33);
    assert.equal(moved.rgb,initial.rgb);
    assert.equal(moved.ink,initial.ink);
    assert.notEqual(await evaluate(`document.elementFromPoint(${initial.x+29},${initial.y+8})?.getAttribute("aria-label")`),"ABC");
    await click(initial.x+29,initial.y+8);
    await hit(moved.x+20,moved.y+8,"ABC");
    await click(moved.x+20,moved.y+8);
    await mark("nested-blocked");
    // The blocked window can remain visible and hit-testable by the DOM.
    // A trusted click now actually reaches that canvas, and the live
    // Wine ancestor modal check must prevent guest pointer delivery.
    await hit(moved.x+20,moved.y+8,"ABC");
    await click(moved.x+20,moved.y+8);
    const modal=await until(()=>evaluate(`(()=>{
      const node=document.querySelector('canvas[aria-label="Modal B"]');
      if (!node?.isConnected) return null;
      const box=node.getBoundingClientRect();
      const x=box.left+box.width/2,y=box.top+box.height/2;
      return box.width && document.elementFromPoint(x,y)===node ? {x,y} : null;
    })()`));
    await click(modal.x,modal.y);
    await until(()=>evaluate('document.activeElement?.getAttribute("aria-label")==="Modal B"'));
    await key("F2","F2",113);
    await mark("owner-restored");
    await hit(moved.x+20,moved.y+8,"ABC");
    await click(moved.x+20,moved.y+8);
    await mark("restored-hit");
    const shrunk=await pixelState(74,20,55,33);
    assert.equal(shrunk.ink,moved.ink);
    await hit(shrunk.x+20,shrunk.y+8,"ABC");
    await click(shrunk.x+20,shrunk.y+8);
    const result=await until(done);
    assert.deepEqual(result,{code:42,marks:["placement-ready","moved-and-resized","nested-blocked","owner-restored",
      "restored-hit","child-descendants-clean"],remaining:0});
    console.log("Real placed nested Edit, signed geometry/ink, physical old/new hit, modal/focus and cleanup: "+
      JSON.stringify({initial,moved,shrunk,result}));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
