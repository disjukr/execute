import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createReadStream, existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {runCommand} from "../../../build-tools.js";

const [input, mode] = process.argv.slice(2);
assert(input && (mode === undefined || mode === "--expect-unavailable"),
  "Usage: node lib/tests/fixtures/d3d11-dcomp/check.mjs BUILD [--expect-unavailable]");
const build = resolve(input);
const fixture = import.meta.dirname;
const work = mkdtempSync(join(tmpdir(),"execute-d3d11-dcomp-"));
const unavailable = mode === "--expect-unavailable";
const stages = {
  101:"LoadLibraryW(d3d11.dll)",
  102:"GetProcAddress(D3D11CreateDevice)",
  103:"D3D11CreateDevice(WARP, BGRA, default feature levels)",
  104:"Returned feature level matches ID3D11Device",
  105:"D3D11 controlling IUnknown",
  106:"Same-device IDXGIDevice/IUnknown",
  107:"DCompositionCreateDevice3(non-null renderer, IDCompositionDesktopDevice)",
  108:"IDCompositionSurface::BeginDraw(IID_ID3D11Texture2D)",
  109:"Update texture QI(ID3D11Resource)",
  110:"Texture controlling IUnknown",
  111:"Resource controlling IUnknown",
  112:"Texture and resource identity match",
  113:"Texture::GetDevice yields a live ID3D11Device",
  114:"Texture::GetDevice yields the composition renderer's device",
  115:"GetImmediateContext yields a live immediate context",
  116:"Context::GetDevice yields a live ID3D11Device",
  117:"Context and texture share the renderer device",
  118:"BeginDraw offset is valid inside the native update texture",
  119:"Device remains active after UpdateSubresource",
  120:"IDCompositionSurface::EndDraw",
  121:"Public composition Commit",
  122:"Desktop device QI(IDCompositionDevice3)",
  123:"Device3 CreateSurface(BGRA8, 1×1)",
  124:"Register guest window class",
  125:"Attach and commit composition tree to guest HWND",
  126:"Guest message pump",
};

let chrome, socket, server;
try {
  const run = (...args) => runCommand([process.env.ZIG ?? "zig",...args],work);
  const imports = {
    kernel32:["ExitProcess","LoadLibraryW","GetProcAddress"],
    user32:["RegisterClassW","CreateWindowExW","GetMessageW","DispatchMessageW","DefWindowProcW",
      "BeginPaint","EndPaint","FillRect","InvalidateRect","PostQuitMessage"],
    gdi32:["CreateSolidBrush","DeleteObject"],
    msvcrt:["_cputs"],
  };
  for (const [dll,names] of Object.entries(imports)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("c++","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-fno-exceptions","-fno-rtti","-Werror","-c",join(fixture,"probe.cpp"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/out:d3d11-dcomp-probe.exe","probe.obj",...Object.keys(imports).map(dll=>dll+".lib"));

  server = createServer((req,res) => {
    const url = new URL(req.url,"http://localhost");
    const name = basename(url.pathname);
    const path = name === "probe.html" ? join(fixture,name)
      : name === "d3d11-dcomp-probe.exe" ? join(work,name)
      : url.pathname.startsWith("/assets/") ? join(build,"assets",name) : join(build,name);
    if (!name || !existsSync(path)) { res.writeHead(404).end(); return; }
    const types = {".js":"text/javascript",".css":"text/css",".html":"text/html",".wasm":"application/wasm"};
    res.writeHead(200,{
      "Content-Type":types[extname(path)] ?? "application/octet-stream",
      "Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp",
    });
    createReadStream(path).pipe(res);
  });
  await new Promise(r => server.listen(0,"127.0.0.1",r));
  const profile = join(work,"browser");
  chrome = spawn(process.env.CHROME ?? "google-chrome",[
    "--headless=new","--remote-debugging-port=0","--no-first-run","--user-data-dir="+profile,
    "about:blank",
  ],{stdio:"ignore"});
  let launchError;
  chrome.on("error",error => { launchError = error; });
  async function until(check, label) {
    for (let i=0; i<160; i++) {
      if (launchError) throw launchError;
      if (chrome.exitCode !== null || chrome.signalCode) throw Error("Chromium exited early");
      const result = await check();
      if (result) return result;
      await sleep(100);
    }
    throw Error("Timed out: " + label);
  }
  const active = join(profile,"DevToolsActivePort");
  await until(() => existsSync(active),"Chromium port");
  const [port] = readFileSync(active,"utf8").split("\n");
  const pages = await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket = new WebSocket(pages.find(p=>p.type==="page").webSocketDebuggerUrl);
  await new Promise((r,reject) => { socket.onopen=r; socket.onerror=reject; });
  let id=0;
  const pending = new Map();
  socket.onmessage = ({data}) => {
    const envelope = JSON.parse(data);
    const reply = pending.get(envelope.id);
    if (!reply) return;
    pending.delete(envelope.id);
    if (envelope.error) reply.reject(Error(envelope.error.message));
    else reply.resolve(envelope.result);
  };
  function call(method,params={}) {
    const key = ++id;
    const reply = new Promise((resolve,reject) => pending.set(key,{resolve,reject}));
    socket.send(JSON.stringify({id:key,method,params}));
    return reply;
  }
  async function evaluate(expression) {
    let reply;
    try { reply = await call("Runtime.evaluate",{expression,returnByValue:true}); }
    catch (error) {
      if (/Cannot find default execution context|Execution context was destroyed/.test(error.message)) return;
      throw error;
    }
    if (reply.exceptionDetails) throw Error(reply.exceptionDetails.exception.description || expression);
    return reply.result.value;
  }
  async function key(name) {
    await evaluate('document.querySelector("#workarea canvas").focus()');
    for (const type of ["keyDown","keyUp"]) await call("Input.dispatchKeyEvent",
      {type,key:name,code:"Key"+name,windowsVirtualKeyCode:name.charCodeAt(0)});
  }
  const sample = String.raw`(() => {
    const canvas = document.querySelector("#workarea canvas");
    let pixels;
    if (canvas) {
      const context = canvas.getContext("2d");
      pixels = [[4,3],[5,3]].map(([x,y])=>[...context.getImageData(x,y,1,1).data]);
    }
    return {status:document.querySelector("#status")?.textContent,
      log:document.querySelector("#stdout")?.textContent,pixels};
  })()`;
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/probe.html"});
  function failure(result) {
    const code = Number(result.status?.match(/^Exit code (\d+)$/)?.[1]);
    return new Error("Public D3D11 texture fixture: "+result.status+
      (stages[code] ? " at "+stages[code] : "")+"; output "+JSON.stringify(result.log));
  }
  if (unavailable) {
    const result = await until(async()=>{
      const state = await evaluate(sample);
      if (!state?.status || state.status === "Running") return;
      return state;
    },"missing public D3D11 provider");
    assert.equal(result.status,"Exit code 101",failure(result).message);
    assert.equal(result.pixels,undefined,"The missing-provider result must not present a window");
    console.log("Expected red baseline: AMD64 guest cannot load d3d11.dll; no window or pixels.");
  } else {
    const blue = [0,0,255,255], brush = [170,17,68,255];
    async function frame(marker, expected) {
      let last;
      await until(async()=>{
        last = await evaluate(sample);
        if (last?.status && last.status !== "Running") throw failure(last);
        return last?.log?.includes(marker+"\n") && expected.every((color,i)=>
          color.every((channel,c)=>last.pixels?.[i]?.[c]===channel));
      },marker).catch(error => { throw Error(error.message+" "+JSON.stringify(last)); });
    }
    await frame("public-ready",[blue,blue]);
    await key("K"); await frame("public-update",[blue,blue]);
    await key("E"); await frame("public-end",[blue,blue]);
    await key("C"); await frame("public-commit",[brush,blue]);
    await key("Q");
    await until(async()=>{
      const state = await evaluate(sample);
      if (state?.status === "Exit code 42") return true;
      if (state?.status && state.status !== "Running") throw failure(state);
    },"guest exit 42");
    console.log("Public D3D11 WARP/DirectComposition texture identity, update, and actual brush pixels verified");
  }
} finally {
  socket?.close();
  if (chrome?.pid && chrome.exitCode===null && !chrome.signalCode) {
    const done = new Promise(r=>chrome.once("exit",r));
    chrome.kill();
    await done;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true});
}
