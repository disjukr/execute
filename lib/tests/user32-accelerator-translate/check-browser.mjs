import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname,join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, ,runtime,fixture]=process.argv;
assert.ok(runtime&&fixture,"usage: node lib/tests/user32-accelerator-translate/check-browser.mjs RUNTIME_BUILD FIXTURE_BUILD");
const files=new Map([
  ["/",join(import.meta.dirname,"browser.html")],
  ["/process-group.js",join(runtime,"process-group.js")],
  ["/openal.js",join(runtime,"openal.js")],
  ["/stream-stretch.js",join(runtime,"stream-stretch.js")],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js","run.js",
                    "process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll","user32.dll","gdi32.dll"])
  files.set("/assets/"+name,join(runtime,"assets",name));
for (const name of ["user32-accelerator-translate.exe"])
  files.set("/fixture/"+name,join(fixture,name));
const server=createServer((req,res)=>{
  const file=files.get(new URL(req.url,"http://localhost").pathname);
  if (!file) return res.writeHead(404).end();
  res.writeHead(200,{
    "Content-Type":({".html":"text/html",".js":"text/javascript",".wasm":"application/wasm"})[extname(file)]||
      "application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
  }).end(readFileSync(file));
});
await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
const profile=mkdtempSync(join(tmpdir(),"execute-accel-chrome-"));
const chrome=spawn(process.env.CHROME||"google-chrome",[
  "--headless","--disable-background-networking","--remote-debugging-port=0","--user-data-dir="+profile,
  "http://127.0.0.1:"+server.address().port+"/",
],{stdio:"ignore"});
let launchError,socket;
chrome.on("error",err=>{launchError=err;});
async function waitFor(check,diagnosis) {
  for (let i=0;i<150;++i) {
    if (launchError) throw launchError;
    const result=await check();
    if (result) return result;
    await delay(100);
  }
  throw Error("Timed out waiting for Chromium USER32 accelerator fixture"+(diagnosis ? ": "+await diagnosis() : ""));
}
try {
  const active=join(profile,"DevToolsActivePort");
  const port=await waitFor(()=>existsSync(active) && readFileSync(active,"utf8").split("\n")[0]);
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let id=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const receive=pending.get(message.id);
    if (receive) {
      pending.delete(message.id);
      receive(message);
    }
  };
  async function call(method,params) {
    const tag=++id;
    const response=new Promise(ok=>pending.set(tag,ok));
    socket.send(JSON.stringify({id:tag,method,params}));
    const message=await response;
    if (method==="Runtime.evaluate" && message.error?.message==="Cannot find default execution context")
      return undefined; // navigation started but the first document context is not ready
    assert.ok(!message.error,JSON.stringify(message.error));
    return message.result;
  }
  async function evaluate(expression) {
    return (await call("Runtime.evaluate",{expression,returnByValue:true}))?.result.value;
  }
  const status=()=>evaluate('document.querySelector("#status")?.textContent');
  const stdout=()=>evaluate('document.querySelector("#stdout")?.textContent');
  const ready=await waitFor(async ()=>{
    if ((await stdout())?.includes("accelerator ready")) return "ready";
    const answer=await status();
    return answer && answer!=="Running" && answer;
  },()=>evaluate('JSON.stringify({status:document.querySelector("#status")?.textContent,stdout:document.querySelector("#stdout")?.textContent,url:location.href,windows:document.querySelectorAll("canvas").length})'));
  assert.equal(ready,"ready");
  const focus=await evaluate(`(() => {
    const canvas=[...document.querySelectorAll("canvas")].find(x=>x.parentElement.textContent.includes("Accel plain"));
    canvas?.focus();
    return Boolean(canvas && document.activeElement===canvas);
  })()`);
  assert.equal(focus,true);
  async function key(type,key,code,windowsVirtualKeyCode,mods) {
    await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode,modifiers:mods});
  }
  const down="rawKeyDown",up="keyUp";
  const k=async mods=>{
    await key(down,mods&8?"K":"k","KeyK",75,mods);
    await key(up,mods&8?"K":"k","KeyK",75,mods);
  };
  await k(0);
  await key(down,"Control","ControlLeft",17,2);
  await k(2);
  await key(down,"Shift","ShiftLeft",16,10);
  await k(10);
  await key(up,"Control","ControlLeft",17,8);
  await k(8);
  await key(up,"Shift","ShiftLeft",16,0);
  await key(down,"Alt","AltLeft",18,1);
  await k(1);
  await key(down,"Shift","ShiftLeft",16,9);
  await k(9);
  await key(up,"Alt","AltLeft",18,8);
  await key(up,"Shift","ShiftLeft",16,0);
  await key(down,"u","KeyU",85,0);
  await key(up,"u","KeyU",85,0);
  const answer=await waitFor(async ()=>{
    const value=await status();
    return value && value!=="Running" && value;
  });
  const result=JSON.parse(answer);
  assert.deepEqual(result,{exit:42},"The guest must route real virtual-key accelerators: "+answer);
  assert.match(await stdout(),/accelerator complete/);
  console.log("Chromium hardware CTRL/SHIFT/ALT states drive real synchronous guest WM_COMMAND without menu bypass");
} finally {
  socket?.close();
  const closed=new Promise(ok=>chrome.once("exit",ok));
  if (chrome.exitCode===null && chrome.kill()) await closed;
  await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
