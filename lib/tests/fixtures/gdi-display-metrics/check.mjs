import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {extname,join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runCommand} from "../../../build-tools.js";

const [runtime,gdi,mode]=process.argv.slice(2);
assert(runtime && gdi && (!mode || mode==="--expect-missing" || mode==="--screen"),
  "usage: node check.mjs WEB_BUILD GDI32_DLL [--expect-missing|--screen]");
const screen=mode==="--screen";
const here=import.meta.dirname;
const temp=mkdtempSync(join(tmpdir(),"execute-gdi-display-metrics-"));
const zig=process.env.ZIG ?? "zig";
const run=(...args)=>runCommand([zig,...args],temp);
let server,chrome,chromeExit,socket;
try {
  for (const [dll,names] of Object.entries({
    kernel32:"ExitProcess"+(screen ? " CreateThread ResumeThread WaitForSingleObject GetExitCodeThread CloseHandle SetLastError GetLastError GetCurrentThreadId" : ""),
    gdi32:"CreateDCW CreateCompatibleDC CreateDIBSection SelectObject DeleteObject GetDeviceCaps "+
      "GetClipBox GetPixel SetPixel DeleteDC",
    ...(screen ? {user32:"GetDC ReleaseDC GetSystemMetrics GetSystemMetricsForDpi RegisterClassW DefWindowProcW CreateWindowExW GetWindowRect DestroyWindow GetDesktopWindow GetThreadDesktop SetThreadDesktop"} : {}),
  })) {
    writeFileSync(join(temp,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.replaceAll(" ","\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  const files = new Map([
    ["/",readFileSync(join(here,"browser.html"))],
    ["/process-group.js",readFileSync(join(runtime,"process-group.js"))],
    ["/assets/gdi32.dll",readFileSync(gdi)],
  ]);
  if (screen) files.set("/assets/user32.dll",readFileSync(join(runtime,"assets","user32.dll")));
  for (const [scenario,width,height] of [["base",617,339],["alternate",433,263],["empty",0,0]]) {
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      "-DEXPECT_WIDTH="+width,"-DEXPECT_HEIGHT="+height,
      ...(screen ? ["-DSCREEN_DC=1"] : []),
      ...(mode==="--expect-missing" ? ["-DEXPECT_CREATE_DISPLAY_UNAVAILABLE=1"] : []),
      "-c",join(here,"probe.c"),"-o","probe.obj");
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:probe.exe","probe.obj","kernel32.lib","gdi32.lib",...(screen ? ["user32.lib"] : []));
    files.set("/"+scenario+".exe",readFileSync(join(temp,"probe.exe")));
  }
  for (const name of ["process.wasm","process-server.wasm","process-worker.js","server-worker.js",
    "run.js","process-services.js","api-set-schema.js","pe.js","threads.js","kernelbase.dll"])
    files.set("/assets/"+name,readFileSync(join(runtime,"assets",name)));
  server=createServer((request,response)=>{
    const path=new URL(request.url,"http://localhost").pathname;
    if (!files.has(path)) return response.writeHead(404).end();
    const mime=({"/":"text/html",".js":"text/javascript",".wasm":"application/wasm"})[path==="/" ? path : extname(path)];
    return response.writeHead(200,{
      "Content-Type":mime ?? "application/octet-stream",
      "Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp",
    }).end(files.get(path));
  });
  await new Promise(ok=>server.listen(0,"127.0.0.1",ok));
  const profile=join(temp,"chrome"),portFile=join(profile,"DevToolsActivePort");
  chrome=spawn(process.env.CHROME ?? "google-chrome",[
    "--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"+(screen ? "?screen" : ""),
  ],{stdio:"ignore"});
  let launchError;
  chromeExit=new Promise(ok=>{
    chrome.once("exit",ok);
    chrome.once("error",error=>{launchError=error;ok();});
  });
  async function waitFor(probe) {
    for (let retry=0;retry<250;retry++){
      if (launchError) throw launchError;
      if (chrome.exitCode!==null || chrome.signalCode)
        throw Error("Chromium exited: "+(chrome.signalCode || chrome.exitCode));
      const value=await probe();
      if (value) return value;
      await delay(100);
    }
    throw Error("Timed out waiting for Chromium GDI display metrics");
  }
  const port=await waitFor(()=>{
    try { return existsSync(portFile) && readFileSync(portFile,"utf8").split("\n")[0]; }
    catch (error) { if (error.code!=="EBUSY" && error.code!=="ENOENT") throw error; }
  });
  const targets=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(targets.find(target=>target.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let tag=0;
  const receipt=await waitFor(()=>new Promise((ok,fail)=>{
    const id=++tag;
    socket.onmessage=({data})=>{
      const message=JSON.parse(data);
      if (message.id!==id) return;
      if (message.error || message.result?.exceptionDetails)
        return fail(Error(JSON.stringify(message)));
      ok(message.result?.result?.value);
    };
    socket.send(JSON.stringify({id,method:"Runtime.evaluate",params:{
      expression:"window.receipt",returnByValue:true,
    }}));
  }));
  assert.deepEqual(receipt,{results:{base:42,alternate:42,empty:42}},
    "The AMD64 guest assertion exit code identifies the failing probe.c check");
  console.log(mode==="--expect-missing" ? "Ordinary GDI rejects direct CreateDCW display requests" :
    "AMD64 Chromium guest verified two display sizes, zero-size rejection, raster rejection, compatible DCs, and release"+
    (screen ? ", plus USER32 edge metrics, padded borders, and thread desktop handles" : ""));
} finally {
  socket?.close();
  if (chrome?.exitCode===null) chrome.kill();
  await chromeExit;
  if (server) await new Promise(ok=>server.close(ok));
  rmSync(temp,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
