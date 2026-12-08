import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const [runtime,binaries,selection]=process.argv.slice(2);
const matrix=selection==="--reason-4"?4:selection==="--reason-1"?1:0;
const mode=matrix?undefined:selection;
assert(runtime&&binaries&&process.env.CHROME&&(!mode||mode==="--ordinary"||mode==="--disabled"||mode==="--without-caption"),
  "usage: CHROME=chromium node check.mjs RUNTIME BINARIES [--ordinary|--disabled|--without-caption|--reason-4|--reason-1]");
const out=resolve(runtime),built=resolve(binaries), work=mkdtempSync(join(tmpdir(),"execute-caption-browser-"));
const pe=readFileSync(join(built,"probe.exe"));
const dwm=readFileSync(mode==="--ordinary"?join(out,"assets","dwmapi.dll"):join(built,"caption.dll"));
function digest(bytes){return createHash("sha256").update(bytes).digest("hex");}
for(const file of [pe,dwm]) assert.equal(file.readUInt16LE(file.readUInt32LE(0x3c)+4),0x8664);
console.log({pe:digest(pe),dwm:digest(dwm),process:digest(readFileSync(join(out,"assets","process.wasm"))),
  server:digest(readFileSync(join(out,"assets","process-server.wasm")))});
const html=`<!doctype html><link rel="stylesheet" href="/style.css">
  <main class="execute-workarea" id="desk" style="position:relative;width:800px;height:400px"></main>
  <output id="result">running</output>
  <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const output=document.querySelector("#result"), display=document.querySelector("#desk");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const path=["C:","ExecuteFixture","dwm-caption.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe"),"dwmapi.dll":await read("/scoped-dwm.dll")};
      for(const name of ["user32.dll","gdi32.dll","kernelbase.dll"]) files[name]=await read("/assets/"+name);
      const baseURL=new URL("/assets/",location.href), wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim(); if(marker) marks.push(marker);
      },{baseURL,display,testDwmCaptionHit:${mode!=="--disabled"},
        onShellEvent(event){
          if(event.kind==="surfaceOpen") {
            // Put real top-level frames at their guest screen origins.
            // One intentionally diverges, to prove we reject a mere CSS move.
            const {element,canvas,x,y}=event, drift=canvas.getAttribute("aria-label")==="Diverged caption";
            if(drift) queueMicrotask(()=>{
              element.style.left=(x+15)+"px";
              element.style.top=y+"px";
            });
          }
        }});
      output.textContent=JSON.stringify({code,marks,canvas:display.querySelectorAll("canvas").length});
    } catch(error) {output.textContent=JSON.stringify({error:String(error)});}
  </script>`;
let server,chrome,socket;
try {
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if(path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if(path==="/probe.exe"||path==="/scoped-dwm.dll") return res.writeHead(200,headers).end(path==="/probe.exe"?pe:dwm);
      if(path==="/style.css"||path==="/process-group.js"||/^\/assets\/[a-z0-9_.-]+$/.test(path)) {
        const type={js:"text/javascript",wasm:"application/wasm",css:"text/css"}[path.split(".").at(-1)];
        return res.writeHead(200,{...headers,"Content-Type":type??"application/octet-stream"})
          .end(readFileSync(join(out,path.slice(1))));
      }
      res.writeHead(404).end();
    } catch {if(!res.headersSent) res.writeHead(404); res.end();}
  }).listen(0,"127.0.0.1");
  await once(server,"listening");
  const profile=join(work,"chrome");
  chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage",
    "--window-size=1024,720","--remote-debugging-port=0","--user-data-dir="+profile,"about:blank"],{stdio:"ignore"});
  async function until(check) {
    for(let i=0;i<350;i++) {const found=await check(); if(found) return found; await sleep(100);}
    throw Error("Timed out awaiting real caption controls");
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
    if(cb) {pending.delete(reply.id);cb(reply);}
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
    const raw=await evaluate("document.querySelector('#result')?.textContent");
    return raw&&raw!=="running"&&JSON.parse(raw);
  }
  async function coords(direction) {
    return until(async()=>{
      const end=await done();
      assert.ok(!end,JSON.stringify(end));
      return evaluate(`(()=>{
        const canvas=document.querySelector('canvas[aria-label="Real caption"]'), desk=document.querySelector('#desk');
        const line=window.marks?.find(v=>v.startsWith("hit-${direction}:"));
        if(!canvas?.getClientRects().length || !line) return null;
        const [max,close,row]=line.slice(6).split(',').map(Number);
        const frame=canvas.closest('.execute-window'), area=desk.getBoundingClientRect();
        const x=area.left+desk.clientLeft-desk.scrollLeft,y=area.top+desk.clientTop-desk.scrollTop;
        const at=(a,b)=>document.elementFromPoint(a,b)?.closest('button[data-control]');
        const maxButton=at(x+max,y+row), closeButton=at(x+close,y+row);
        const box=canvas.getBoundingClientRect();
        return {at:[maxButton?.dataset.control,closeButton?.dataset.control],
          correctOwner:frame.contains(maxButton)&&frame.contains(closeButton),
          close:{x:x+close,y:y+row},canvas:{x:box.left+30,y:box.top+30}};
      })()`);
    });
  }
  async function click({x,y}) {
    for(const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
  }
  if(mode) {
    assert.deepEqual(await until(done),{code:25,marks:[],canvas:0});
    console.log("default/unselected DwmDefWindowProc unhandled with unchanged result",mode);
  } else {
    const l=await coords('L');
    assert.deepEqual(l.at,["maximize","close"]); assert.equal(l.correctOwner,true);
    await click(l.canvas);
    const r=await coords('R');
    assert.deepEqual(r.at,["maximize","close"]); assert.equal(r.correctOwner,true);
    assert.ok(l.close.x>r.close.x+100);
    await click(r.close);
    const result=await until(done);
    assert.equal(result.code,42);assert.equal(result.canvas,0);
    assert.deepEqual(result.marks.map(mark=>mark.replace(/^hit-[LR]:[\d,]+$/,"guest-hit")),
      [...(matrix?["matrix-owner-reason-"+matrix,"matrix-uncloak-restores-owned-caption"]:[]),
        "guest-hit","dwm-caption-awaiting-rtl","guest-hit","dwm-caption-ready-physical-close","physical-close-used-tested-caption"]);
    console.log("actual guest DwmDefWindowProc tracks confirmed browser chrome + physical close",result);
  }
} finally {
  socket?.close();
  if(chrome&&chrome.exitCode===null&&chrome.signalCode===null) {
    const closed=once(chrome,"close");chrome.kill();await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
