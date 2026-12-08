import assert from "node:assert/strict";
import { scalableFace } from "./scalable-face.mjs";
import { createHash } from "node:crypto";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [input,source,mode]=process.argv.slice(2);
assert(input && source && process.env.CHROME && (!mode || mode==="--expect-no-modal" || mode==="--expect-disabled" || mode==="--expect-raw-font-rejected" || mode==="--with-link" || mode==="--with-indirect" || mode==="--expect-no-indirect"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME PINNED_WINE_SOURCE [--expect-no-modal|--expect-disabled|--expect-raw-font-rejected|--with-link|--with-indirect|--expect-no-indirect]");
const withLink=mode==="--with-link";
const withIndirect=mode==="--with-indirect",testIndirect=withIndirect||mode==="--expect-no-indirect";
const overlay=mode!=="--expect-no-modal",enabled=mode!=="--expect-disabled";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-authored-warning-fixture-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work,stdio:"inherit"});
function pinned(path,sha) {
  const bytes=readFileSync(join(source,path));
  assert.equal(createHash("sha256").update(bytes).digest("hex"),sha);
  return bytes;
}
let server,chrome,socket;
try {
  const rawFont=pinned("fonts/tahoma.ttf","f1e0bfc7e7102145f2416fdc19e375fe61d0038910dcf4e8c07750aaaeb8e801");
  const font=mode==="--expect-raw-font-rejected" ? rawFont : scalableFace(rawFont);
  const ico=pinned("dlls/user32/resources/oic_bang.ico","874b1d41239d4a1796eaa4f777754f47a952f944f99bfa6fe3afd9db24a7d3e9");
  assert.equal(ico.readUInt32LE(0),0x00010000);
  const frames=ico.readUInt16LE(4);
  assert(frames && frames<=32 && 6+16*frames<=ico.length);
  const selected=[];
  for(let i=0;i<frames;++i) {
    const p=6+16*i;
    if(ico[p]===32 && ico[p+1]===32 && ico.readUInt16LE(p+6)===32)
      selected.push({start:ico.readUInt32LE(p+12),size:ico.readUInt32LE(p+8)});
  }
  assert.equal(selected.length,1);
  const {start,size}=selected[0];
  assert(start>=6+16*frames && size===4264 && start+size<=ico.length);
  assert.deepEqual([ico.readUInt32LE(start),ico.readInt32LE(start+4),ico.readInt32LE(start+8),
      ico.readUInt16LE(start+12),ico.readUInt16LE(start+14),ico.readUInt32LE(start+16),
      ico.readUInt32LE(start+20),ico.readUInt32LE(start+32)],[40,32,64,1,32,0,4096,0]);
  const bgra=ico.subarray(start+40,start+40+4096);
  const asC=(name,bytes)=>"static const unsigned char "+name+"[]={"+Array.from(bytes).join(",")+"};";
  writeFileSync(join(work,"warning-data.inc"),asC("warning_font",font)+"\n"+asC("warning_bgra",bgra)+"\n");
  const symbols={
    kernel32:["GetCurrentThreadId"],
    user32:["RegisterClassW","CreateWindowExW","IsWindow","IsWindowEnabled","GetFocus","GetActiveWindow","SetFocus","IsWindowVisible","IsWindowUnicode","GetWindowThreadProcessId","GetAncestor",
      "ExecuteEnterOwnerModalFixture","GetWindowRect","InvalidateRect","GetMessageW","DispatchMessageW",
      "PostQuitMessage","DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["AddFontMemResourceEx","RemoveFontMemResourceEx","CreateFontIndirectW","CreateCompatibleDC",
      "CreateDIBSection","SelectObject","DeleteDC","DeleteObject","CreateSolidBrush","BitBlt","TextOutW","SetBkMode","GetTextExtentPoint32W"],
    msvcrt:["_cputs"],
    comctl32:["ExecuteWarningDialogFixture",...(withIndirect?["TaskDialogIndirect"]:[])],
  };
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  if(testIndirect && !withIndirect) {
    writeFileSync(join(work,"indirect-test-import.def"),"LIBRARY comctl32.dll\nEXPORTS\nTaskDialogIndirect\n");
    zig(["dlltool","-m","i386:x86-64","-d","indirect-test-import.def","-l","indirect-test-import.lib"]);
  }
  for (const name of ["dialog",testIndirect?"indirect-probe":"probe"])
    zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      "-I",work,...(withLink && name==="probe"?["-DWITH_LINK"]:[]),
      ...(withIndirect && name==="dialog"?["-DEXECUTE_TASKDIALOG_INDIRECT_FIXTURE"]:[]),"-c",join(import.meta.dirname,name+".c"),"-o",name+".obj"]);
  const runtimeLibraries=Object.keys(symbols).filter(dll=>dll!=="comctl32").map(dll=>dll+".lib");
  zig(["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0",
    "/def:comctl32.def","/out:comctl32.dll","dialog.obj",...runtimeLibraries]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe",testIndirect?"indirect-probe.obj":"probe.obj",
    testIndirect && !withIndirect?"indirect-test-import.lib":"comctl32.lib",...runtimeLibraries]);
  const comctl=readFileSync(join(work,"comctl32.dll"));
  assert.equal(comctl.readUInt16LE(comctl.readUInt32LE(0x3c)+4),0x8664);
  const pe=readFileSync(join(work,"probe.exe"));
  assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:460px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","owner-modal.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe"),"comctl32.dll":await read("/comctl32.dll")};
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
  async function canvas(label,x,y) {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      return evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="'+${JSON.stringify(label)}+'"]');
        if (!node || !node.getClientRects().length) return null;
        if (${JSON.stringify(label)}!=="Warning owner") {
          const ctx=node.getContext("2d");
          const samples=[[0,0,[248,248,248]],[29,36,[207,97,9]],[23,59,[251,172,58]],
            [277,87,[42,87,142]],[4,107,[232,237,242]],[329,4,[229,235,242]]];
          if (!samples.every(([a,b,[r,g,h]])=>ctx.getImageData(a,b,1,1).data.join(",")===[r,g,h,255].join(","))) return null;
          for (const [a,b,w,h] of [[13,11,80,20],[54,42,150,20],[303,90,35,19]]) {
            const bytes=ctx.getImageData(a,b,w,h).data; let dark=0;
            for(let i=0;i<bytes.length;i+=4) if(bytes[i]<80&&bytes[i+1]<80&&bytes[i+2]<80) ++dark;
            if(dark<16) return null;
          }
        }
        const {left,top}=node.getBoundingClientRect(),x=left+${x},y=top+${y};
        // Inert owner may be covered by its own surface disabled style; do not
        // insist on a hit-test target for the deliberately blocked negative.
        if(${JSON.stringify(label)}!=="Warning owner" && document.elementFromPoint(x,y)!==node) return null;
        return {x,y};
      })()`);
    });
  }
  async function input(type,{x,y}) { await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1}); }
  async function click(point) {
    for (const type of ["mousePressed","mouseReleased"]) await input(type,point);
  }
  async function key(type,key,code,windowsVirtualKeyCode,autoRepeat=false) {
    await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode,autoRepeat});
  }
  async function linkPoint(focused,label="Warning link") {
    return until(async()=>{
      const terminal=await done();
      assert.ok(!terminal,JSON.stringify(terminal));
      return evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="'+${JSON.stringify(label)}+'"]');
        if (!node || !node.getClientRects().length) return null;
        const ctx=node.getContext("2d"),isBlue=(x,y)=>ctx.getImageData(x,y,1,1).data.join(",")==="25,78,155,255";
        for(let y=55;y<=66;++y) {
          const line=[];
          for(let x=79;x<=179;++x) if(isBlue(x,y)) line.push(x);
          if(line.length<20 || line.at(-1)-line[0]+1!==line.length ||
             !!isBlue(line[0]+1,41)!==${focused}) continue;
          if(!isBlue(line[0],y) || isBlue(line[0]-1,y) || isBlue(line.at(-1)+1,y)) continue;
          const {left,top}=node.getBoundingClientRect(),x=left+line[Math.floor(line.length/2)],at=top+46;
          return document.elementFromPoint(x,at)===node?{x,y:at}:null;
        }
        return null;
      })()`);
    });
  }
  if(withIndirect) {
    await marker("public-created-hidden");
    const target=await linkPoint(false,"Public A");
    await click(target);
    await marker("public-link-received");
    const ok=await canvas("Public A",311,98);
    await click(ok);
    await marker("public-button-veto");
    await click(await canvas("Public A",311,98));
    await marker("public-result-ok");
    await click(await canvas("Public B",342,16));
    await marker("public-optional-success");
    await canvas("Public C",311,98);
    await key("rawKeyDown","Escape","Escape",27);
    await key("keyUp","Escape","Escape",27);
    const phases=["warning-prepared","warning-popup"],init=["public-constructed-hidden","public-created-hidden"],
          visible=["warning-entered","warning-painted"];
    assert.deepEqual(await until(done),{code:42,marks:[...phases,...init,...visible,"public-link-received",
      "public-button-veto","public-button-accepted","public-destroyed-stale","public-result-ok",
      ...phases,...visible,"public-optional-success",...phases,...init,...visible,"public-button-accepted",
      "public-destroyed-stale","public-result-cancel"],remaining:0});
    console.log("Chromium TaskDialogIndirect exact scoped lifecycle, physical button veto/close/Escape, optional outputs");
  } else if (mode && !withLink) {
    const result=await until(done);
    if(mode==="--expect-no-modal") assert.match(result.error,/Missing export.*ExecuteEnterOwnerModalFixture/);
    else if(mode==="--expect-no-indirect") assert.match(result.error,/Missing export.*TaskDialogIndirect/);
    else if(mode==="--expect-raw-font-rejected") assert.deepEqual(result,{code:37,marks:["enter-warning-a","font-add-red"],remaining:0});
    else assert.deepEqual(result,{code:36,marks:["enter-warning-a","warning-prepared","warning-popup","owner-enter-red"],remaining:0});
    console.log("Expected negative "+mode+": "+JSON.stringify(result));
  } else {
    await marker("warning-painted");
    const ok=await canvas("Warning A",311,98);
    await click(await canvas("Warning owner",2,2));
    await input("mousePressed",ok);
    await input("mouseReleased",await canvas("Warning A",60,48));
    await click(ok);
    await marker("warning-ok-owner-restored");
    await click(await canvas("Warning B",342,16));
    if(withLink) {
      await marker("warning-close-owner-restored");
      const point=await linkPoint(false), outside=await canvas("Warning link",55,47);
      await key("rawKeyDown","Enter","Enter",13);
      await key("keyUp","Enter","Enter",13);  // unfocused Enter cannot activate a link
      await input("mousePressed",point);
      await input("mouseReleased",outside);
      await click(point);
      await marker("link-click-callback");   // guest is still inside the real modal pump
      await key("rawKeyDown","Tab","Tab",9);
      await key("rawKeyDown","Tab","Tab",9,true);
      await key("keyUp","Tab","Tab",9);
      await linkPoint(true);
      await key("rawKeyDown","Enter","Enter",13);
      await key("rawKeyDown","Enter","Enter",13,true);
      await key("keyUp","Enter","Enter",13);
      await marker("link-key-callback");
      await click(await canvas("Warning link",311,98));
    }
    const result=await until(done);
    const phases=["warning-prepared","warning-popup","warning-entered","warning-painted"];
    assert.deepEqual(result,{code:42,marks:["enter-warning-a",...phases,"warning-ok-owner-restored",
      ...phases,"warning-close-owner-restored",...(withLink ?
        [...phases,"link-click-callback","link-key-callback","warning-link-owner-restored"]:[])],remaining:0});
    console.log("Chromium authored warning with physical OK/close"+(withLink?", mouse and keyboard guest hyperlink callbacks":"")+", restored owner: "+JSON.stringify(result));
  }

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
