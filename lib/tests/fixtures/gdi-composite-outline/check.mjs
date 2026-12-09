import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {extname,join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runCommand} from "../../../build-tools.js";

const [runtime,gdi]=process.argv.slice(2);
assert(runtime && gdi,"usage: node check.mjs WEB_BUILD OPT_IN_GDI_BUILD");
const here=import.meta.dirname,temp=mkdtempSync(join(tmpdir(),"execute-translated-outline-"));
const run=(...args)=>runCommand([process.env.ZIG ?? "zig",...args],temp);
let server,chrome,chromeExit,socket;
try {
  for (const [dll,names] of Object.entries({
    kernel32:"CreateFileW ReadFile CloseHandle ExitProcess",
    gdi32:"CreateCompatibleDC CreateDIBSection SelectObject CreateSolidBrush PatBlt DeleteObject "+
      "GetPixel DeleteDC AddFontMemResourceEx RemoveFontMemResourceEx CreateFontIndirectW "+
      "SetTextColor SetBkMode GetTextMetricsW GetTextExtentPoint32W TextOutW ExtTextOutW",
    user32:"RegisterClassW CreateWindowExW BeginPaint EndPaint DefWindowProcW DestroyWindow "+
      "PostQuitMessage GetMessageW DispatchMessageW",
  })) {
    writeFileSync(join(temp,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.replaceAll(" ","\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  for (const [name,define] of [["disabled","EXPECT_DISABLED"],["memory",null],["window","PROBE_WINDOW"]]) {
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      ...(define ? ["-D"+define] : []),"-c",join(here,"probe.c"),"-o",name+".obj");
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+name+".exe",name+".obj","kernel32.lib","gdi32.lib","user32.lib");
  }
  const files=new Map();
  for (const name of ["disabled","memory","window"])
    files.set("/"+name+".exe",readFileSync(join(temp,name+".exe")));
  files.set("/",readFileSync(join(here,"check.html")));
  files.set("/fixture.ttf",readFileSync(join(here,"fixture.ttf")));
  files.set("/process-group.js",readFileSync(join(here,"../../../browser/process-group.js")));
  const ordinary=readFileSync(join(runtime,"assets","gdi32.dll"));
  const builtDefault=readFileSync(join(gdi,"gdi32.dll"));
  function noLinkTimestamp(bytes) {
    const normalized=Buffer.from(bytes),pe=normalized.readUInt32LE(0x3c);
    assert.equal(normalized.toString("ascii",pe,pe+4),"PE\0\0");
    normalized.writeUInt32LE(0,pe+8);
    return normalized;
  }
  assert.ok(noLinkTimestamp(builtDefault).equals(noLinkTimestamp(ordinary)),
    "Standalone fixture build must not change the normal GDI PE except for link time");
  const variant=readFileSync(join(gdi,"gdi32-translated.dll"));
  assert.ok(!noLinkTimestamp(variant).equals(noLinkTimestamp(ordinary)),"Fixture wasn't enabled");
  files.set("/normal-gdi32.dll",ordinary);
  files.set("/translated-gdi32.dll",variant);
  for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js",
    "run.js","process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll","user32.dll"])
    files.set("/assets/"+name,readFileSync(join(runtime,"assets",name)));
  server=createServer((request,response)=>{
    const path=new URL(request.url,"http://localhost").pathname;
    if (!files.has(path)) return response.writeHead(404).end();
    return response.writeHead(200,{
      "Content-Type":({"/":"text/html",".js":"text/javascript",".wasm":"application/wasm"})[
        path==="/" ? path : extname(path)] ?? "application/octet-stream",
      "Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp",
    }).end(files.get(path));
  });
  await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
  const url="http://127.0.0.1:"+server.address().port+"/";
  const profile=join(temp,"chrome"),portFile=join(profile,"DevToolsActivePort");
  chrome=spawn(process.env.CHROME ?? "google-chrome",[
    "--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"about:blank",
  ],{stdio:"ignore"});
  let launchError;
  chromeExit=new Promise(ok=>{
    chrome.once("exit",ok);
    chrome.once("error",error=>{launchError=error;ok();});
  });
  async function waitFor(probe) {
    for (let retry=0;retry<250;retry++){
      if (launchError) throw launchError;
      if (chrome.exitCode!==null) throw Error("Chromium exited: "+chrome.exitCode);
      const value=await probe();
      if (value) return value;
      await delay(100);
    }
    throw Error("Timed out waiting for Chromium composite outline");
  }
  const port=await waitFor(()=>existsSync(portFile) && readFileSync(portFile,"utf8").split("\n")[0]);
  const targets=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(targets.find(target=>target.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let seq=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const p=pending.get(message.id);
    if (!p) return;
    pending.delete(message.id);
    if (message.error || message.result?.exceptionDetails) return p.reject(Error(JSON.stringify(message)));
    p.resolve(message.result);
  };
  socket.onclose=()=>{for(const {reject} of pending.values()) reject(Error("Chromium disconnected"));};
  function call(method,params) {
    const id=++seq,response=new Promise((resolve,reject)=>pending.set(id,{resolve,reject}));
    socket.send(JSON.stringify({id,method,params}));
    return response;
  }
  const evaluate=async expression=>(await call("Runtime.evaluate",{expression,returnByValue:true})).result.value;
  async function start(mode) {
    // Use a query for a new full document, since changing only the hash would
    // preserve the previous guest and receipt.
    await call("Page.navigate",{url:url+"?"+mode+"#"+mode});
    await waitFor(async()=>await evaluate("location.hash") === "#"+mode);
  }
  async function successfulExit() {
    assert.deepEqual(await waitFor(()=>evaluate("window.receipt")),{exit:42},
      "See the AMD64 probe.c assertion exit codes");
  }
  await start("disabled");
  await successfulExit();
  console.log("Ordinary AMD64 GDI still rejects C and preserves all destination pixels");
  await start("memory");
  await successfulExit();
  console.log("Opt-in AMD64 DIB matches flattened glyph at every sampled pixel and preserves failed draws");
  await start("window");
  const samples=[[7,10],[12,22],[9,13],[21,22],[33,10],[38,22],[12,42],[7,30],[60,20]];
  const actual=await waitFor(async()=>{
    const receipt=await evaluate("window.receipt");
    if (receipt) throw Error("Unexpected guest exit before window pixel check: "+JSON.stringify(receipt));
    const result=await evaluate(`(()=>{
      const c=document.querySelector("canvas[aria-label='Composite TrueType Guest']");
      return c && ${JSON.stringify(samples)}.map(([x,y])=>Array.from(c.getContext("2d").getImageData(x,y,1,1).data));
    })()`);
    if (result?.[0]?.[3]===255) return result;
  });
  const ink=[183,43,87,255],background=[35,59,83,255];
  assert.deepEqual(actual,[ink,ink,background,background,ink,ink,ink,background,background]);
  assert.ok(await evaluate(`(()=>{
    const c=document.querySelector("canvas[aria-label='Composite TrueType Guest']");
    const close=c?.parentElement?.querySelector("[data-control=close]");
    if (!close) return false;
    close.click();
    return true;
  })()`));
  await successfulExit();
  console.log("Opt-in real AMD64 window Chromium RGBA:",JSON.stringify(actual));
} finally {
  socket?.close();
  if (chrome?.exitCode===null) chrome.kill();
  await chromeExit;
  if (server) await new Promise(ok=>server.close(ok));
  rmSync(temp,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
