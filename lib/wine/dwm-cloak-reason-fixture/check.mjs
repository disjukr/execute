import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const [root,mode,alternate]=process.argv.slice(2);
assert(root&&process.env.CHROME&&(!mode||mode==="--ordinary"||mode==="--combined-pe")&&
  (Boolean(alternate)===(mode==="--combined-pe")),
  "usage: CHROME=chromium node check.mjs OUTPUT [--ordinary|--combined-pe COMBINED_DWM_PE]");
const built=resolve(root),out=join(built,"runtime"),work=mkdtempSync(join(tmpdir(),"execute-cloak-reason-browser-"));
const pe=readFileSync(join(built,"probe.exe"));
const ordinary=mode==="--ordinary";
const dwm=readFileSync(alternate?resolve(alternate):join(built,ordinary?"ordinary.dll":"owner-reason.dll"));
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
      const path=["C:","ExecuteFixture","dwm-cloak-reason.exe"].join(String.fromCharCode(92));
      const files={[path]:await read("/probe.exe"),"dwmapi.dll":await read("/scoped-dwm.dll")};
      for(const name of ["user32.dll","gdi32.dll","kernelbase.dll"]) files[name]=await read("/assets/"+name);
      const baseURL=new URL("/assets/",location.href), wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const marks=window.marks=[];
      const code=await runProcessGroup(wasm,files,path,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim(); if(marker) marks.push(marker);
      },{baseURL,display});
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
    throw Error("Timed out awaiting real owner cloak state");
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
  async function scene(marker,visibility) {
    return until(async()=>{
      const end=await done();
      assert.ok(!end,JSON.stringify(end));
      return evaluate(`(()=>{
        if(!window.marks?.includes(${JSON.stringify(marker)})) return null;
        const named=["Cloak root","Cloak popup","Cloak grandpopup","Cloak independent"];
        const rgb=[[30,49,80,255],[90,111,23,255],[91,32,75,255],[35,74,56,255]];
        const visibility=${JSON.stringify(visibility)};
        if(document.querySelectorAll('#desk canvas').length!==visibility.filter(state=>state!=="absent").length) return null;
        let driver=null;
        for(let i=0;i<named.length;i++) {
          const node=document.querySelector('canvas[aria-label="'+named[i]+'"]');
          if(visibility[i]==="absent") {if(node) return null; continue;}
          if(!node) return null;
          const frame=node.closest('.execute-window'), rect=node.getBoundingClientRect();
          if(!rect.width || !rect.height || frame.hidden) return null;
          const x=rect.left+28,y=rect.top+28, visible=visibility[i]==="shown";
          const style=getComputedStyle(frame);
          if(frame.hasAttribute('data-dwm-cloaked')===visible ||
              (style.visibility==="visible")!==visible || (Number(style.opacity)===1)!==visible ||
              (document.elementFromPoint(x,y)===node)!==visible) return null;
          if(node.getContext("2d").getImageData(28,28,1,1).data.join(",")!==rgb[i].join(",")) return null;
          if(i===3) driver={x,y};
        }
        return driver;
      })()`);
    });
  }
  async function click({x,y}) {
    for(const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
  }
  const shown="shown",off="cloaked",missing="absent";
  const phases=[
    ["all-real-windows-visible",[shown,shown,shown,shown]],
    ["root-cloaks-own-chain",[off,off,off,shown]],
    ["root-chain-revealed",[shown,shown,shown,shown]],
    ["direct-popup-with-inherited-grandpopup",[shown,off,off,shown]],
    ["reparent-reveals-grandpopup",[shown,off,shown,shown]],
    ["same-owner-recloaks-live-grandpopup",[shown,off,off,shown]],
    ["retired-cloak-queries-stay-unhandled",[shown,missing,missing,shown]],
  ];
  for(const [marker,states] of phases) await click(await scene(marker,states));
  const marks=phases.map(([name])=>name);
  marks.splice(1,0,ordinary?"legacy-owner-reason-1":"pure-owner-reason-4");
  const result=await until(done);
  assert.deepEqual(result,{code:42,marks,canvas:0});
  console.log("Actual painted owner/popup cloak and reveal, live owner reassign, and stale query guard:",result);
} finally {
  socket?.close();
  if(chrome&&chrome.exitCode===null&&chrome.signalCode===null) {
    const closed=once(chrome,"close");chrome.kill();await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
