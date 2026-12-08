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
import {buildD3D9Fixture} from "../../../wine/d3d9/build-fixture.mjs";
import {buildBuiltins,builtinExports} from "../../../process/builtins-pe.js";

assert(process.argv[2],"Usage: node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD");
const assets=join(resolve(process.argv[2]),"assets");
const repo=resolve(import.meta.dirname,"../../../.."), browser=join(repo,"lib/browser");
const work=await mkdtemp(join(tmpdir(),"execute-d3d9-gl-"));
try {
  const zig=process.env.ZIG ?? "zig";
  const run=(...args)=>runCommand([zig,...args],work);
  buildBuiltins(zig,process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine"),work);
  for(const dll of ["kernel32","ntdll"]) {
    await writeFile(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+builtinExports(dll).join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  await writeFile(join(work,"user32.def"),"LIBRARY user32.dll\nEXPORTS\nRegisterClassW\nCreateWindowExW\nDefWindowProcW\nIsWindow\nGetMessageW\nDispatchMessageW\nGetClientRect\n");
  run("dlltool","-m","i386:x86-64","-d","user32.def","-l","user32.lib");
  buildD3D9Fixture(zig,work);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:d3d9-webgl2.exe","probe.obj","guest-gui.obj","kernel32.lib","ntdll.lib","user32.lib","d3d9-fixture.lib");
} catch(error) {
  await rm(work,{recursive:true,force:true});
  throw error;
}
// Only these files are served from the current source; process.wasm and the
// remaining non-graphics assets come from the matching AMD64 build.
const files={
  "/":join(import.meta.dirname,"probe.html"),
  "/process-group.js":join(browser,"process-group.js"),
  "/legacy-renderer.js":join(import.meta.dirname,"renderer.js"),
  "/d3d9.dll":join(work,"d3d9.dll"),
  "/d3d9-webgl2.exe":join(work,"d3d9-webgl2.exe"),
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
const software = process.env.EXECUTE_WEBGL_SOFTWARE !== "0";
const chrome = spawn(process.env.CHROME || "google-chrome", [
  "--headless=new", "--remote-debugging-port=0", "--no-first-run", "--force-device-scale-factor=1",
  "--window-size=800,600", "--disable-features=WebGPU",
  "--user-data-dir=" + profile,
  ...(software ? ["--use-angle=swiftshader","--enable-unsafe-swiftshader"] : []),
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
  async function evaluate(expression,awaitPromise=false) {
    return (await cdp("Runtime.evaluate",{expression,awaitPromise,returnByValue:true})).result.value;
  }
  async function phase(name) {
    let state;
    for(let i=0;i<180;i++) {
      try { state=await evaluate("window.info"); }
      catch(error) {
        if (!/Cannot find default execution context|Execution context was destroyed/.test(error.message)) throw error;
      }
      if (state?.error) throw Error(JSON.stringify(state));
      if(state?.phase===name) return state;
      if(state?.phase==="done") throw Error("Premature guest exit: "+JSON.stringify(state));
      await sleep(100);
    }
    throw Error("D3D9 did not reach "+name+": "+JSON.stringify(state));
  }
  async function screenshot() {
    // Read the actual runProcessGroup HWND window surface, never the worker canvas.
    return evaluate(`[[.15,.15],[.7,.15],[.15,.8],[.8,.8]]
      .map(([x,y])=>window.sample(x,y)).concat([window.sample(.5,.5,true)])`);
  }
  async function pixels(expected) {
    let actual;
    for(let i=0;i<30;i++) {
      actual=await screenshot();
      if(JSON.stringify(actual)===JSON.stringify(expected)) return;
      await sleep(50);
    }
    assert.deepEqual(actual,expected);
  }
  const yellow=[255,255,0,255],blue=[0,0,255,255],red=[255,0,0,255],paint=[22,214,44,255];
  await phase("blue"); await pixels([blue,blue,blue,blue,yellow]);
  await evaluate("window.resizeMain(); window.proceed()");
  const clear=[0,0,0,0];
  await phase("staged"); await pixels([clear,clear,clear,clear,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:1,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0});
  await evaluate("window.proceed()");
  await phase("present-race");
  await evaluate("window.resizeBitmap(18); window.proceed()");
  await phase("present-rejected");
  await evaluate("window.resizeBitmap(19); window.proceed()");
  await phase("triangle"); await pixels([paint,red,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:1,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0});
  await evaluate("window.proceed()");
  await phase("reset-race"); await pixels([paint,red,red,red,yellow]);
  await evaluate("window.resizeBitmap(18); window.proceed()");
  await phase("reset-rejected");
  await evaluate("window.resizeBitmap(19); window.proceed()");
  await phase("old-after-reset");
  const oldSamples=await screenshot();
  assert.deepEqual(oldSamples[4],yellow);
  await evaluate("window.proceed()");
  const reset=await phase("reset-committed");
  assert.deepEqual(reset.frames,[[11,7],[11,7],[11,7]]);
  assert.deepEqual(await screenshot(),oldSamples);
  await evaluate("window.proceed()");
  await phase("new-after-reset"); await pixels([paint,red,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:3,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0});
  await evaluate("window.proceed()");
  const orange=[244,127,31,255],magenta=[240,40,155,255];
  await phase("vertex-reuse"); await pixels([orange,red,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:5,reads:0,retainedUploads:1,indexDraws:0,indexUploads:0});
  await evaluate("window.proceed()");
  await phase("vertex-update"); await pixels([magenta,red,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:2,indexDraws:0,indexUploads:0});
  await evaluate("window.proceed()");
  await phase("vertex-reset-committed"); await pixels([magenta,red,red,red,yellow]);
  await evaluate("window.proceed()");
  const cyan=[24,225,236,255];
  await phase("index-first"); await pixels([cyan,red,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:4,indexDraws:2,indexUploads:1});
  await evaluate("window.proceed()");
  await phase("index-replaced"); await pixels([red,cyan,red,red,yellow]);
  assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:4,indexDraws:3,indexUploads:2});
  await evaluate("window.proceed()");
  await phase("index-reset-committed"); await pixels([red,cyan,red,red,yellow]);
  assert.equal(await evaluate("window.lose()",true),true);
  await pixels([red,cyan,red,red,yellow]);
  await evaluate("window.proceed()");
  const result=await phase("done");
  assert.equal(result.plain,42);
  assert.equal(result.unassociated,42);
  assert.equal(result.exit,42,JSON.stringify(result));
  assert.deepEqual(result.serials.map(([op])=>op),[2,2,3,2,3,2,3,2,9,9,2,9,2,12,12,2,12]);
  assert(result.serials.every(([,serial],i)=>!i || serial>result.serials[i-1][1]));
  assert.deepEqual(result.frames,[[11,7],[11,7],[11,7],[19,13],[19,13],[19,13],[19,13],[19,13]]);
  assert.equal(result.trace.filter(cmd=>cmd===7).length,4);
  assert.equal(result.trace.filter(cmd=>cmd===8).length,4);
  assert.equal(result.trace.filter(cmd=>cmd===10).length,1);
  assert.equal(result.trace.filter(cmd=>cmd===11).length,3);
  assert.equal(result.trace.filter(cmd=>cmd===12).length,4); // one rejected actual out-of-range index
  assert.equal(result.trace.filter(cmd=>cmd===13).length,1);
  assert.equal(result.trace.filter(cmd=>cmd===1).length,1);
  assert.equal(result.trace.at(-1),6);
  assert.deepEqual(await evaluate("window.verifyRetainedBackend()",true),{
    counts:{draws:2,reads:0,retainedUploads:2,indexDraws:2,indexUploads:1},
    pixels:[paint,red],
  });
  console.log("WebGL2 retained vertex/index snapshots: actual indexed output, signed base, zero reuploads, and typed range/ownership/loss verified.");
  console.log("AMD64 D3D9 authenticated HWND, resize race, native Reset rollback/commit, SDK retained vertex/index stream WebGL2 window pixels and real loss verified.");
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
