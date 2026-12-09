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

const testMode=process.argv[3];
const mode={"--index32":"on","--index32-disabled":"off","--index32-no-capability":"nocap"}[testMode];
const stripMode={"--strip":"on","--strip32":"wide","--strip-disabled":"off","--strip-no-capability":"nocap"}[testMode];
const scissorMode={"--scissor":"on","--scissor-disabled":"off","--scissor-no-capability":"nocap"}[testMode];
const viewportMode={"--viewport":"on","--viewport-disabled":"off","--viewport-no-capability":"nocap"}[testMode];
const colorWriteMode={"--color-write":"on","--color-write-disabled":"off","--color-write-no-capability":"nocap"}[testMode];
assert(process.argv[2] && (!testMode || mode || stripMode || scissorMode || viewportMode || colorWriteMode),
  "Usage: node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD [--index32|--index32-disabled|--index32-no-capability|--strip|--strip32|--strip-disabled|--strip-no-capability|--scissor|--scissor-disabled|--scissor-no-capability|--viewport|--viewport-disabled|--viewport-no-capability|--color-write|--color-write-disabled|--color-write-no-capability]");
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
  const pathname=new URL(req.url,"http://localhost").pathname;
  const file=Object.hasOwn(files,pathname) ? files[pathname]
    : pathname.startsWith("/assets/") && join(assets,basename(pathname));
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
  await cdp("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/${colorWriteMode ? "?color-write="+colorWriteMode : viewportMode ? "?viewport="+viewportMode : scissorMode ? "?scissor="+scissorMode : stripMode ? "?strip="+stripMode : mode ? "?index32="+mode : ""}`});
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
  if (colorWriteMode) {
    const plain=[10,20,30,255],drawn=[190,140,90,255],masked=[190,20,90,255],cleared=[17,34,51,255];
    async function colorWritePixels(expected) {
      let actual;
      for (let i=0;i<30;i++) {
        actual=await evaluate("[window.sample(.15,.15),window.sample(.8,.8),window.sample(.5,.5,true)]");
        if(JSON.stringify(actual)===JSON.stringify(expected)) return;
        await sleep(50);
      }
      assert.deepEqual(actual,expected);
    }
    if (colorWriteMode==="on") {
      await phase("color-write-rb"); await colorWritePixels([masked,plain,yellow]);
      assert.deepEqual(await evaluate("window.verifyColorWriteIsolation()",true),[drawn,plain]);
      await evaluate("window.proceed()");
      await phase("color-write-alpha"); await colorWritePixels([plain,plain,yellow]);
      await evaluate("window.proceed()");
      await phase("color-write-clear"); await colorWritePixels([cleared,cleared,yellow]);
      await evaluate("window.proceed()");
      await phase("color-write-reset");
      await evaluate("window.proceed()");
      await phase("color-write-default"); await colorWritePixels([drawn,plain,yellow]);
      assert.deepEqual(await evaluate("window.counters()",true),
        {draws:5,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0,index32Draws:0});
      assert.deepEqual(await evaluate("window.loseBeforeNotice()",true),{contextLost:true,clientLost:false});
      await evaluate("window.proceed()");
      assert.equal((await phase("color-write-before-notice")).colorWriteEarlyLoss,true);
      await colorWritePixels([drawn,plain,yellow]);
      assert.equal(await evaluate("window.releaseLossNotice()",true),true);
    } else {
      await phase("color-write-unavailable"); await colorWritePixels([drawn,plain,yellow]);
    }
    await evaluate("window.proceed()");
    const result=await phase("done");
    assert.equal(result.plain,42);
    assert.equal(result.unassociated,42);
    assert.equal(result.exit,42,JSON.stringify(result));
    if (colorWriteMode==="on") {
      assert.deepEqual(result.frames,Array.from({length:4},()=>[11,7]));
      assert.deepEqual(result.colorWrite,[
        [1,1,0],[2,1,5],[1,1,0],[2,1,8],[1,1,0],[2,1,0],[1,1,0],[1,2,0],[1,2,0],[1,2,0],[2,2,5],
      ]);
    } else assert.deepEqual(result.colorWrite??[],colorWriteMode==="nocap" ? [[1,1,0],[2,1,5]] : []);
    console.log("AMD64 D3D9 color-write ("+colorWriteMode+"): opaque X8 pixels, independent admission and device lifecycle verified.");
  } else if (viewportMode) {
    if (viewportMode==="on") {
      const cyan=[24,225,236,255], green=[0,255,0,255];
      async function nativePixels(points,expected,width=11,height=7) {
        const sample=`(${JSON.stringify(points)}).map(([x,y])=>window.sample((x+.25)/${width},(y+.25)/${height}))`;
        let actual;
        for(let i=0;i<30;i++) {
          actual=await evaluate(sample);
          if(JSON.stringify(actual)===JSON.stringify(expected)) return actual;
          await sleep(50);
        }
        assert.deepEqual(actual,expected);
      }
      await phase("viewport-list");
      await nativePixels([[0,0],[4,3],[4,4],[7,1],[8,1],[4,0]], [red,cyan,red,cyan,red,red]);
      assert.deepEqual(await evaluate("window.verifyScissorIsolation(true)",true),
        {other:[yellow,yellow,yellow],copy:[red,blue,red]});
      await evaluate("window.proceed()");
      await phase("viewport-clear-strip");
      await nativePixels([[6,1],[4,3],[6,3],[8,1],[6,0],[4,5]], [blue,cyan,red,red,red,red]);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:2,
        indexUploads:1,index32Draws:0});
      assert.deepEqual(await evaluate("window.stripCalls()",true),{stripCalls:[{elements:4,width:2,offset:0}]});
      await evaluate("window.resizeMain(); window.proceed()");
      const resized=await phase("viewport-resized-strip");
      assert.deepEqual(await evaluate("window.mainCanvasSize()"),[19,13],"the actual HWND now has a different aspect");
      assert.deepEqual(resized.frames,[[11,7],[11,7],[11,7]],"the non-Reset draw presented the original backbuffer");
      // Sample the interior of uniform zones after the intended browser
      // scaling (linear at boundaries), not the Worker or old 11x7 canvas.
      const resizedPixels=await nativePixels([[8,7],[11,7],[8,10],[11,3],[0,0]], [green,red,red,blue,red],19,13);
      console.log("D3D9 resized HWND 19×13 from retained 11×7 indexed backbuffer:",JSON.stringify(resizedPixels));
      assert.deepEqual(await evaluate("window.sample(.5,.5,true)"),yellow);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:3,
        indexUploads:1,index32Draws:0});
      assert.deepEqual(await evaluate("window.stripCalls()",true),
        {stripCalls:[{elements:4,width:2,offset:0},{elements:4,width:2,offset:0}]});
      await evaluate("window.proceed()");
      await phase("viewport-reset-committed");
      await evaluate("window.proceed()");
      const resetFrame=await phase("viewport-after-reset");
      assert.deepEqual(resetFrame.frames,[[11,7],[11,7],[11,7],[19,13]]);
      const resetPoints=[[16,8],[17,10],[12,10],[2,2]];
      const resetExpected=[[255,0,255,255],[255,0,255,255],cyan,cyan];
      const resetPixels=await nativePixels(resetPoints,resetExpected,19,13);
      assert.deepEqual(await evaluate("window.sample(.5,.5,true)"),yellow);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:1,reads:0,retainedUploads:1,indexDraws:3,
        indexUploads:1,index32Draws:0});
      console.log("D3D9 new 19×13 backbuffer after Reset (newly exposed draw and unchanged background):",JSON.stringify(resetPixels));
      assert.equal(await evaluate("window.lose()",true),true);
      await nativePixels(resetPoints,resetExpected,19,13);
      assert.deepEqual(await evaluate("window.sample(.5,.5,true)"),yellow);
      await evaluate("window.proceed()");
    } else {
      await phase("viewport-unavailable"); await pixels([blue,blue,blue,blue,yellow]);
      await evaluate("window.proceed()");
    }
    const result=await phase("done");
    assert.equal(result.plain,42);
    assert.equal(result.unassociated,42);
    assert.equal(result.exit,42,JSON.stringify(result));
    assert.equal(result.trace.filter(command=>command===17).length,viewportMode==="on" ? 5 : viewportMode==="nocap" ? 2 : 0);
    if (viewportMode==="on") assert.deepEqual(result.frames,[[11,7],[11,7],[11,7],[19,13]]);
    console.log("AMD64 D3D9 viewport ("+viewportMode+"): unchanged XYZRHW pixels, Clear/scissor, HWND resize vs Reset and capability controls passed.");
  } else if (scissorMode) {
    if (scissorMode==="on") {
      const cyan=[24,225,236,255];
      await phase("scissor-list"); await pixels([cyan,red,red,red,yellow]);
      assert.deepEqual(await evaluate("window.verifyScissorIsolation()",true),
        {other:[yellow,yellow,yellow],copy:[red,blue,red]});
      assert.deepEqual(await evaluate("window.sample(.37,.28)"),red); // exact exclusive right edge, within triangle
      await evaluate("window.proceed()");
      await phase("scissor-strip"); await pixels([red,red,red,cyan,yellow]);
      assert.deepEqual(await evaluate("window.sample(.8,.42)"),red); // row immediately above clip
      await evaluate("window.proceed()");
      await phase("scissor-clear"); await pixels([red,blue,red,red,yellow]);
      assert.deepEqual(await evaluate("window.sample(.5,.5)"),blue);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:2,
        indexUploads:1,index32Draws:0});
      await evaluate("window.proceed()");
      await phase("scissor-reset-committed"); await pixels([red,blue,red,red,yellow]);
      await evaluate("window.proceed()");
      await phase("scissor-after-reset"); await pixels([cyan,cyan,cyan,cyan,yellow]);
      assert.equal(await evaluate("window.lose()",true),true);
      await pixels([cyan,cyan,cyan,cyan,yellow]);
      await evaluate("window.proceed()");
    } else {
      await phase("scissor-unavailable"); await pixels([blue,blue,blue,blue,yellow]);
      await evaluate("window.proceed()");
    }
    const result=await phase("done");
    assert.equal(result.plain,42);
    assert.equal(result.unassociated,42);
    assert.equal(result.exit,42,JSON.stringify(result));
    const num=result.trace.filter(command=>command===16).length;
    if (scissorMode==="on") {
      assert.equal(num,11); // nine typed updates, plus a query per backbuffer generation
      assert.deepEqual(result.frames,[[11,7],[11,7],[11,7],[13,9]]);
    } else assert.equal(num,scissorMode==="nocap" ? 4 : 0);
    console.log("AMD64 D3D9 authenticated scissor ("+scissorMode+"): clip rules, HWND presentation and capability/reset controls passed.");
  } else if (stripMode) {
    const stripEnabled=stripMode==="on" || stripMode==="wide";
    if (stripEnabled) {
      const cyan=[24,225,236,255], expected=[cyan,cyan,cyan,cyan,yellow];
      const width=stripMode==="wide" ? 4 : 2;
      await phase("strip-first"); await pixels(expected);
      assert.deepEqual(await evaluate("window.sample(.96,.55)"),red);
      assert.deepEqual(await evaluate("window.stripCalls()",true),{stripCalls:[
        {elements:4,width,offset:width},{elements:4,width,offset:width},
      ]});
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:2,
        indexUploads:1,index32Draws:width===4 ? 2 : 0});
      await evaluate("window.proceed()");
      await phase("strip-reset-committed"); await pixels(expected);
      assert.equal(await evaluate("window.lose()",true),true);
      await pixels(expected);
      await evaluate("window.proceed()");
    }
    const result=await phase("done");
    assert.equal(result.plain,42);
    assert.equal(result.unassociated,42);
    assert.equal(result.exit,42,JSON.stringify(result));
    assert.equal(result.trace.filter(cmd=>cmd===15).length,stripEnabled ? 4 : stripMode==="nocap" ? 1 : 0);
    assert.equal(result.trace.filter(cmd=>cmd===12).length,stripEnabled ? 0 : 1);
    if (stripEnabled) assert.deepEqual(result.frames,[[11,7]]);
    console.log(stripEnabled ?
      "AMD64 D3D9 indexed strip: both triangles visible, true TRIANGLE_STRIP, signed base, exact count and bounds, and retained device loss ("+stripMode+")." :
      "AMD64 D3D9 indexed strip denied without guest flag or renderer attestation; retained list still submits ("+stripMode+").");
  } else if (mode) {
    if (mode==="on") {
      const wideColor=[24,225,236,255];
      await phase("index32-first"); await pixels([wideColor,red,red,red,yellow]);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:2,indexUploads:2,index32Draws:2});
      await evaluate("window.proceed()");
      await phase("index32-second"); await pixels([red,wideColor,red,red,yellow]);
      assert.deepEqual(await evaluate("window.counters()",true),{draws:0,reads:0,retainedUploads:1,indexDraws:3,indexUploads:3,index32Draws:3});
      await evaluate("window.proceed()");
      await phase("index32-reset-committed"); await pixels([red,wideColor,red,red,yellow]);
      assert.equal(await evaluate("window.lose()",true),true);
      await evaluate("window.proceed()");
    }
    const result=await phase("done");
    assert.equal(result.plain,42);
    assert.equal(result.unassociated,42);
    assert.equal(result.exit,42,JSON.stringify(result));
    assert.equal(result.trace.filter(cmd=>cmd===14).length,mode==="on" ? 4 : mode==="nocap" ? 1 : 0);
    if (mode==="on") {
      assert.deepEqual(result.frames,[[11,7],[11,7]]);
      assert.equal(result.trace.filter(cmd=>cmd===12).length,5); // 2 high-bit/sentinel rejects, 3 genuine UINT draws
    }
    console.log(mode==="on" ?
      "AMD64 D3D9 INDEX32: genuine retained WebGL2 UNSIGNED_INT signed-base HWND pixels; high bits, typed owner, Reset and device loss verified." :
      "AMD64 D3D9: INDEX32 rejected without explicit guest and actual renderer capability; INDEX16 remains available ("+mode+").");
  } else {

    await phase("blue"); await pixels([blue,blue,blue,blue,yellow]);
    await evaluate("window.resizeMain(); window.proceed()");
    const clear=[0,0,0,0];
    await phase("staged"); await pixels([clear,clear,clear,clear,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:1,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0,index32Draws:0});
    await evaluate("window.proceed()");
    await phase("present-race");
    await evaluate("window.resizeBitmap(18); window.proceed()");
    await phase("present-rejected");
    await evaluate("window.resizeBitmap(19); window.proceed()");
    await phase("triangle"); await pixels([paint,red,red,red,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:1,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0,index32Draws:0});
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
    assert.deepEqual(await evaluate("window.counters()",true),{draws:3,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0,index32Draws:0});
    await evaluate("window.proceed()");
    const orange=[244,127,31,255],magenta=[240,40,155,255];
    await phase("vertex-reuse"); await pixels([orange,red,red,red,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:5,reads:0,retainedUploads:1,indexDraws:0,indexUploads:0,index32Draws:0});
    await evaluate("window.proceed()");
    await phase("vertex-update"); await pixels([magenta,red,red,red,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:2,indexDraws:0,indexUploads:0,index32Draws:0});
    await evaluate("window.proceed()");
    await phase("vertex-reset-committed"); await pixels([magenta,red,red,red,yellow]);
    await evaluate("window.proceed()");
    const cyan=[24,225,236,255];
    await phase("index-first"); await pixels([cyan,red,red,red,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:4,indexDraws:2,indexUploads:1,index32Draws:0});
    await evaluate("window.proceed()");
    await phase("index-replaced"); await pixels([red,cyan,red,red,yellow]);
    assert.deepEqual(await evaluate("window.counters()",true),{draws:6,reads:0,retainedUploads:4,indexDraws:3,indexUploads:2,index32Draws:0});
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
      counts:{draws:2,reads:0,retainedUploads:2,indexDraws:2,indexUploads:1,index32Draws:0},
      pixels:[paint,red],
    });
    console.log("WebGL2 retained vertex/index snapshots: actual indexed output, signed base, zero reuploads, and typed range/ownership/loss verified.");
    console.log("AMD64 D3D9 authenticated HWND, resize race, native Reset rollback/commit, SDK retained vertex/index stream WebGL2 window pixels and real loss verified.");
  }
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
