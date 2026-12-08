// Run the guest proof with a matching built core and checked-in browser workers.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createReadStream} from "node:fs";
import {access, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {windowsPath} from "../../../browser/windows-path.ts";
import {runCommand} from "../../../build-tools.js";
import {buildBuiltins,builtinExports} from "../../../process/builtins-pe.js";

assert(process.argv[2],"Usage: node lib/tests/fixtures/guest-graphics-transfer/check.mjs BUILD");
const assets=join(resolve(process.argv[2]),"assets");
const repo=resolve(import.meta.dirname,"../../../.."), browser=join(repo,"lib/browser");
const work=await mkdtemp(join(tmpdir(),"execute-guest-gpu-"));
try {
  const zig=process.env.ZIG ?? "zig";
  const run=(...args)=>runCommand([zig,...args],work);
  buildBuiltins(zig,process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine"),work);
  for(const dll of ["kernel32","ntdll"]) {
    await writeFile(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+builtinExports(dll).join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:guest-graphics-transfer.exe","probe.obj","guest-gui.obj","kernel32.lib","ntdll.lib");
} catch(error) {
  await rm(work,{recursive:true,force:true});
  throw error;
}
// Only these files are served from the current source; process.wasm and the
// remaining non-graphics assets come from the matching AMD64 build.
const files={
  "/":join(import.meta.dirname,"probe.html"),
  "/process-group.js":join(browser,"process-group.js"),
  "/guest-graphics-transfer.exe":join(work,"guest-graphics-transfer.exe"),
  "/assets/run.js":join(browser,"run.js"),
  "/assets/process-worker.js":join(browser,"process-worker.js"),
};
for(const file of ["renderer-client.js","renderer-protocol.js","renderer-endpoint.js","renderer-worker.js",
                   "contract.js","webgpu.js","webgl2-textures.js"])
  files["/graphics/"+file]=join(browser,"graphics",file);
const serverWorker=windowsPath.toString()+"\n"+await readFile(join(browser,"server-worker.js"),"utf8");
const server = createServer(async (req,res) => {
  if(req.url==="/assets/server-worker.js") {
    res.writeHead(200,{"Content-Type":"text/javascript","Cross-Origin-Embedder-Policy":"require-corp"}).end(serverWorker);
    return;
  }
  const file=Object.hasOwn(files,req.url) ? files[req.url]
    : req.url?.startsWith("/assets/") && join(assets,basename(req.url));
  try { if(!file) throw Error("Missing"); await access(file); }
  catch { res.writeHead(404).end(); return; }
  const types={".js":"text/javascript",".html":"text/html",".wasm":"application/wasm"};
  res.writeHead(200,{"Content-Type":types[extname(file)]??"application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"});
  createReadStream(file).pipe(res);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-guest-graphics-browser-"));
const software = process.env.EXECUTE_WEBGPU_SOFTWARE === "1";
const chrome = spawn(process.env.CHROME || "google-chrome", [
  "--headless=new", "--remote-debugging-port=0", "--no-first-run",
  "--user-data-dir=" + profile,
  ...(software ? [
    "--enable-unsafe-webgpu", "--use-angle=swiftshader", "--enable-unsafe-swiftshader",
    "--enable-features=Vulkan", "--use-vulkan=swiftshader",
  ] : []),
  "about:blank",
], {stdio:"ignore"});
let socket, launchError;
chrome.on("error", error => { launchError = error; });
try {
  let port;
  for (let i=0; i<100 && !port; i++) {
    if (launchError) throw launchError;
    if (chrome.exitCode !== null) throw new Error("Chromium exited: " + chrome.exitCode);
    try { [port] = (await readFile(join(profile,"DevToolsActivePort"),"utf8")).split("\n"); }
    catch (error) { if (error.code !== "ENOENT") throw error; }
    if (!port) await sleep(100);
  }
  assert.ok(port,"No browser debugging endpoint");
  const pages = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
  socket = new WebSocket(pages.find(p => p.type === "page").webSocketDebuggerUrl);
  await new Promise((resolve,reject) => { socket.onopen=resolve; socket.onerror=reject; });
  let nextId=0;
  function cdp(method,params={}) {
    return new Promise((resolve,reject) => {
      const id=++nextId;
      const timer=setTimeout(() => reject(new Error("Guest graphics browser test timed out")),20000);
      socket.onmessage=({data})=>{
        const reply=JSON.parse(data);
        if(reply.id!==id) return;
        clearTimeout(timer);
        const error=reply.error?.message || reply.result?.exceptionDetails?.exception?.description;
        if(error) reject(new Error(error));
        else resolve(reply.result);
      };
      socket.send(JSON.stringify({id,method,params}));
    });
  }
  await cdp("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/`});
  let ready=false;
  for (let i=0; !ready && i<100; i++) {
    try {
      ready=(await cdp("Runtime.evaluate",{expression:"!!window.run",returnByValue:true})).result.value;
    } catch(error) {
      if (!/Cannot find default execution context|Execution context was destroyed/.test(error.message)) throw error;
    }
    if(!ready) await sleep(100);
  }
  assert.ok(ready,"Page did not launch the guest graphics test");
  const {result:{value:result}}=await cdp("Runtime.evaluate",{
    expression:"window.run",awaitPromise:true,returnByValue:true,
  });
  assert.equal(result.plain,42,"ordinary launch must deny graphics without reading a pointer");
  assert.equal(result.enabled,42,JSON.stringify(result));
  assert.equal(result.starts,1,"only the opted-in root can start the fixture renderer");
  assert.equal(result.transfers,1,"only the readable bounded cross-page upload may reach the host");
  assert.deepEqual(result.report.serials,[1,2,3,4]);
  assert.equal(result.report.complete,4);
  assert.deepEqual(result.report.rendered,[255,0,0,255,0,255,0,255,0,0,255,255,255,255,0,255]);
  console.log("AMD64 guest >4 GiB cross-page BGRA upload, ownership/permission checks, renderer fence and real canvas pixels passed ("+
    (software ? "SwiftShader flags" : "browser-selected adapter")+")");
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true});
  await rm(work,{recursive:true,force:true});
}
