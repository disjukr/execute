import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { buildBuiltins } from "../../process/builtins-pe.js";

const [input,mode]=process.argv.slice(2);
const modes=["--expect-no-edit","--expect-bad-digest","--expect-no-modify",
  "--multiline","--expect-multiline-rejected","--expect-multiline-disabled","--expect-multiline-old",
  "--multiline-navigation","--expect-no-navigation","--multiline-lines","--expect-no-lines",
  "--multiline-clean-close","--multiline-dirty-close",
  "--multiline-caption-clean-close","--multiline-caption-dirty-close","--expect-multiline-caption-old",
  "--expect-multiline-caption-disabled","--expect-multiline-caption-bad-digest"];
assert(input && process.env.CHROME && (!mode || modes.includes(mode)),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME ["+modes.join("|")+"]");
const overlay=mode!=="--expect-no-edit";
const navigation=mode==="--multiline-navigation" || mode==="--expect-no-navigation";
const querying=mode==="--multiline-lines" || mode==="--expect-no-lines";
const dirtyClose=mode==="--multiline-dirty-close" || mode==="--multiline-caption-dirty-close";
const closing=dirtyClose || mode==="--multiline-clean-close" || mode==="--multiline-caption-clean-close";
const captionDisabled=mode==="--expect-multiline-caption-disabled";
const captionBadDigest=mode==="--expect-multiline-caption-bad-digest";
const expectCaptionRejected=captionDisabled || captionBadDigest || mode==="--expect-multiline-caption-old";
const caption=expectCaptionRejected || /^--multiline-caption-/.test(mode ?? "");
const multiline=navigation || querying || !!mode?.includes("multiline");
const invalidSha=captionBadDigest || mode==="--expect-bad-digest" || mode==="--expect-multiline-rejected";
const disableVisible=captionDisabled || mode==="--expect-multiline-disabled";
const expectMultilineRejected=multiline && !navigation && !querying && !closing && mode!=="--multiline";
const commandLine=expectCaptionRejected ? "r" : closing ? (dirtyClose ? "d" : "c") :
  mode==="--expect-no-lines" ? "z" : querying ? "q" :
  mode==="--expect-no-navigation" ? "b" : navigation ? "v" :
  mode==="--expect-multiline-old" ? "o" :
  mode==="--expect-bad-digest" || expectMultilineRejected ? "n" : "p";
const out=resolve(input),work=mkdtempSync(join(tmpdir(),"execute-user32-edit-fixture-"));
const zig=args=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
let server,chrome,socket;
try {
  const symbols={
    kernel32:["GetLastError","SetLastError","GetCommandLineW"],
    user32:["RegisterClassW","CreateWindowExW","GetParent","IsWindow","IsWindowUnicode","GetClassNameW",
      "GetWindowLongPtrW","GetWindowTextLengthW","GetWindowTextW","SetWindowTextW","GetFocus","GetActiveWindow",
      "SetFocus","CallWindowProcW","GetMessageW","DispatchMessageW","TranslateMessage","SendMessageW",
      "DefWindowProcW","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateSolidBrush","DeleteObject","AddFontMemResourceEx","RemoveFontMemResourceEx","CreateFontIndirectW"],
    msvcrt:["_cputs"],
  };
  if (closing || caption) symbols.user32.push("PostQuitMessage");
  if (caption) symbols.user32.push("GetClientRect","GetWindowRect","ClientToScreen");
  if (multiline)
    buildBuiltins(process.env.ZIG ?? "zig",process.env.EXECUTE_WINE_SOURCE ??
      join(import.meta.dirname,"../../../vendor/wine"),work);
  const font=readFileSync(join(import.meta.dirname,"../fixtures/execute-metrics.ttf"));
  writeFileSync(join(work,"font.inc"),"static const unsigned char font_bytes[]={"+[...font].join(",")+"};\n");
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
  }
  zig(["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    ...(closing || caption ? ["-DEXECUTE_EDIT_CLOSE_TEST"] : []),
    ...(caption ? ["-DEXECUTE_EDIT_CAPTION_CLOSE_TEST"] : []),
    "-I",work,"-c",join(import.meta.dirname,multiline?"multiline.c":"fixture.c"),"-o","probe.obj"]);
  zig(["lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj",...(multiline?["guest-gui.obj"]:[]),...Object.keys(symbols).map(dll=>dll+".lib")]);
  const pe=readFileSync(join(work,"probe.exe"));
  assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  const validSha=createHash("sha256").update(readFileSync(join(out,"assets/user32-edit-fixture.dll"))).digest("hex");
  const selected=invalidSha ? "0".repeat(64) : validSha;
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:400px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const prefix=["C:","ExecuteFixture",""].join(String.fromCharCode(92)),path=prefix+"edit.exe";
      const files={[path]:await read("/probe.exe")};
      for (const name of ["gdi32.dll","user32.dll","kernelbase.dll"]) {
        const opted=name==="user32.dll" && ${overlay};
        files[opted ? prefix+name : name]=await read("/assets/"+(opted ? "user32-edit-fixture.dll" : name));
      }
      const baseURL=new URL("/assets/",location.href);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        if(marker) marks.push(marker);
      },{baseURL,display,testVisibleChildWindows:${!disableVisible},testEditUser32FixtureSha:"${selected}",commandLine:"${commandLine}"});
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
  async function paint(label,previous=0) {
    return until(async()=>{
      const observation=await evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="'+${JSON.stringify(label)}+'"]');
        if (!node) return 0;
        const data=node.getContext("2d").getImageData(0,0,node.width,node.height).data;
        let ink=0;
        for(let y=2;y<node.height-1;y++)for(let x=2;x<node.width-1;x++){
          const i=(y*node.width+x)*4;
          if(data[i]<88&&data[i+1]<88&&data[i+2]<88&&data[i+3]===255)ink++;
        }
        return ink;
      })()`);
      return observation>previous ? observation : null;
    });
  }
  const letter=(keyName,physical=keyName)=>key(keyName,"Key"+physical,physical.charCodeAt(0));
  async function lines(wantsSecond) {
    let last;
    return until(async()=>{
      const failed=await done();
      assert.equal(failed,null,JSON.stringify(failed));
      const ink=await evaluate(`(()=>{
        const node=document.querySelector('canvas[aria-label="Multiline Edit"]');
        if (!node) return null;
        const data=node.getContext("2d").getImageData(0,0,node.width,node.height).data;
        let first=0,second=0;
        for(let y=2;y<node.height-1;y++)for(let x=2;x<node.width-1;x++){
          const i=(y*node.width+x)*4;
          if(data[i]<88&&data[i+1]<88&&data[i+2]<88&&data[i+3]===255) {
            if (y<24) first++; else second++;
          }
        }
        return [first,second];
      })()`);
      last=ink;
      return ink && ink[0]>0 && (ink[1]>0)===wantsSecond ? ink : null;
    }).catch(error=>{
      error.message+="; expected "+(wantsSecond?"two":"one")+" text rows, last ink "+JSON.stringify(last);
      throw error;
    });
  }
  if (expectCaptionRejected) {
    const result=await until(done);
    assert.deepEqual(result,{code:40,marks:["decorated-edit-parent-rejected"],remaining:0});
    console.log("Decorated multiline Edit creation rejected ("+mode+"): "+JSON.stringify(result));
  } else if (expectMultilineRejected) {
    const result=await until(done);
    assert.deepEqual(result,{code:40,marks:["multiline-style-rejected"],remaining:0});
    console.log("Multiline Edit rejected "+mode+": "+JSON.stringify(result));
  } else if (closing) {
    const box=async()=>until(()=>evaluate(`(()=>{
      const canvas=document.querySelector('canvas[aria-label="Multiline test"]');
      const root=canvas?.closest('.execute-window');
      const edit=root?.querySelector('canvas[aria-label="Multiline Edit"]');
      const button=root?.querySelector('button[data-control="close"]');
      if (!canvas || !edit || !button || button.hidden) return null;
      const c=canvas.getBoundingClientRect(), e=edit.getBoundingClientRect(), b=button.getBoundingClientRect();
      const clip=edit.closest('.execute-visible-child-clip-fixture');
      const p=clip.getBoundingClientRect();
      const target=(x,y)=>document.elementFromPoint(x,y);
      // Exercise a caption point where an unclipped child would cover it.
      const x=b.left+b.width/2,y=b.bottom-3;
      return {x,y,
        geometry:[c.width,c.height,e.left-c.left,e.top-c.top,e.width,e.height],
        clip:[p.left-c.left,p.top-c.top,p.width,p.height],
        captionAboveEdit:b.bottom===c.top && e.left<x && x<e.right && e.top<y &&
          y<e.bottom && button.contains(target(x,y)),
        inside:target(c.left+12,c.top+1)===edit && target(c.right-1,c.bottom-1)===edit,
        outside:target(c.left+12,c.top-1)!==edit && target(c.left+12,c.bottom+1)!==edit &&
          target(c.right+1,c.top+12)!==edit};
    })()`));
    async function click(x,y) {
      for (const type of ["mousePressed","mouseReleased"])
        await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
    }
    async function assertCaption() {
      const metrics=await box();
      assert.deepEqual(metrics.geometry,[160,66,6,-7,156,82]);
      assert.deepEqual(metrics.clip,[0,0,160,66]);
      assert.ok(metrics.captionAboveEdit && metrics.inside && metrics.outside,JSON.stringify(metrics));
      return metrics;
    }
    async function close() {
      if (!caption) return key("F4","F4",115);
      const {x,y}=await assertCaption();
      await click(x,y);
    }
    const ready=dirtyClose ? "awaiting-dirty-input" : "clean-close-ready";
    const expected=[ready];
    await mark(ready);
    const cleanInk=await lines(true);
    if (dirtyClose) {
      await letter("B");
      await mark("dirty-close-ready");
      const dirtyInk=await until(async()=>{
        const ink=await lines(true);
        return ink[0]>cleanInk[0] && ink[1]===cleanInk[1] ? ink : null;
      });
      await close();
      await mark("dirty-close-cancelled");
      assert.deepEqual(await lines(true),dirtyInk);
      await key("F2","F2",113);
      await mark("dirty-discard-selected");
      expected.push("dirty-close-ready");
      if (!caption) expected.push("close-request-queued");
      expected.push("dirty-close-cancelled","dirty-discard-selected");
    }
    await close();
    const result=await until(done);
    if (!caption) expected.push("close-request-queued");
    assert.deepEqual(result,{code:42,marks:[...expected,
      dirtyClose ? "dirty-close-discarded" : "clean-close-accepted","parent-destroyed","guest-loop-quit"],
    remaining:0});
    await until(()=>evaluate("!document.querySelector('.execute-window')"));
    console.log((caption ? "Physical caption click with client clipping" : "Trusted browser input")+
      " queued guest WM_CLOSE and chose "+
      (dirtyClose ? "cancel, then discard" : "clean close")+": "+JSON.stringify(result));
  } else if (querying) {
    if (mode==="--expect-no-lines") {
      const result=await until(done);
      assert.deepEqual(result,{code:44,marks:["old-lines-unsupported"],remaining:0});
      console.log("Old multiline Edit does not support line queries: "+JSON.stringify(result));
    } else {
      const end=()=>key("End","End",35),right=()=>key("ArrowRight","ArrowRight",39);
      await mark("line-layout-ready");
      await end(); await right();
      await mark("caret-second-line");
      await end(); await right();
      await mark("caret-trailing-line");
      await key("Backspace","Backspace",8);
      const result=await until(done);
      assert.deepEqual(result,{code:42,marks:["line-layout-ready","caret-second-line",
        "caret-trailing-line","line-queries-complete"],remaining:0});
      console.log("Read-only Wine Edit line queries, UTF-16 CRLF and caret-relative offsets: "+JSON.stringify(result));
    }
  } else if (navigation) {
    const left=()=>key("ArrowLeft","ArrowLeft",37),right=()=>key("ArrowRight","ArrowRight",39);
    const up=()=>key("ArrowUp","ArrowUp",38),down=()=>key("ArrowDown","ArrowDown",40);
    await mark("nav-down-ready");
    await key("Home","Home",36);
    await right(); await right();
    await down(); await down();
    await letter("B");
    if (mode==="--expect-no-navigation") {
      const result=await until(done);
      assert.deepEqual(result,{code:43,marks:["nav-down-ready","old-arrows-kept-first-line"],remaining:0});
      console.log("Old multiline guest ignored real vertical arrows: "+JSON.stringify(result));
    } else {
      await mark("nav-up-ready");
      await down(); await down();
      await key("End","End",35);
      await left();
      await up(); await up();
      await letter("B");
      await mark("nav-proportional-ready");
      await right(); await right(); await down();
      await letter("한","G");
      const result=await until(done);
      assert.deepEqual(result,{code:42,marks:["nav-down-ready","nav-up-ready","nav-proportional-ready","nav-complete"],remaining:0});
      console.log("Trusted multiline Up/Down used the nearest measured x on each step: "+JSON.stringify(result));
    }
  } else if (multiline) {
    await mark("one-line-clean");
    const initial=await lines(false);
    await key("End","End",35);
    await key("Enter","Enter",13);
    await mark("atomic-limit-rejected");
    await key("Enter","Enter",13);
    await mark("crlf-inserted");
    await letter("A");
    await mark("two-lines-visible");
    const two=await lines(true);
    assert.equal(two[0],initial[0]);
    await key("Home","Home",36);
    await key("Backspace","Backspace",8);
    await mark("atomic-crlf-delete");
    const merged=await lines(false);
    assert.ok(merged[0]>two[0]);
    await key("Escape","Escape",27);
    const result=await until(done);
    assert.deepEqual(result,{code:42,marks:["one-line-clean","atomic-limit-rejected","crlf-inserted",
      "two-lines-visible","atomic-crlf-delete","multiline-closed"],remaining:0});
    console.log("Attested Wine guest multiline paint, real keys, dirty state, and rejection guards: "+
      JSON.stringify({initial,two,merged,result}));
  } else if (mode==="--expect-no-edit") {
    const result=await until(done);
    assert.match(result.error,/(Missing export (SendMessageW|TranslateMessage))/);
    console.log("Ordinary USER32 still lacks the diagnostic route: "+JSON.stringify(result));
  } else if (mode==="--expect-no-modify") {
    const result=await until(done);
    assert.equal(result.code,64,JSON.stringify(result));
    assert.deepEqual(result.marks,[]);
    console.log("Old opt-in Edit rejects EM_GETMODIFY: "+JSON.stringify(result));
  } else if (mode==="--expect-bad-digest") {
    await mark("limit-ready");
    await letter("A");
    await key("Enter","Enter",13);
    const result=await until(done);
    assert.deepEqual(result,{code:40,marks:["limit-ready","untrusted-provider-had-no-packet"],remaining:0});
    console.log("Wrong digest keeps physical input out of Unicode packet delivery: "+JSON.stringify(result));
  } else {
    await mark("limit-ready");
    await evaluate(`(()=>{
      const target=document.activeElement;
      for(const type of ["keydown","keyup"]) target.dispatchEvent(new KeyboardEvent(type,
        {key:"X",code:"KeyX",keyCode:88,bubbles:true}));
    })()`);
    // A real modified key uses the ordinary raw VK route, never a character packet.
    for(const type of ["rawKeyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key:"X",code:"KeyX",windowsVirtualKeyCode:88,modifiers:2});
    for (const ch of ["A","B","A","B"]) await letter(ch);
    await mark("four-typed");
    const capped=await paint("Limited Edit",220);
    await letter("A");
    await mark("limit-rejected-fifth");
    await key("ArrowLeft","ArrowLeft",37);
    await key("Backspace","Backspace",8);
    await mark("caret-retained-after-limit");
    await letter("A");
    await mark("caret-edit-restored");
    await letter("C");
    await mark("focus-revoked-packet");
    await letter("한","G");
    await mark("other-edit-received-bmp");
    const other=await paint("Other Edit");
    assert.equal(await paint("Limited Edit"),capped);
    await key("Enter","Enter",13);
    const result=await until(done);
    assert.deepEqual(result,{code:42,marks:["limit-ready","four-typed","limit-rejected-fifth",
      "caret-retained-after-limit","caret-edit-restored","focus-revoked-packet",
      "other-edit-received-bmp","verified-edit-limit"],remaining:0});
    console.log("Real browser packet, EM_LIMITTEXT and dirty state: "+JSON.stringify({capped,other,result}));
  }

} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
