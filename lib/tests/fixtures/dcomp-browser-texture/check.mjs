// Run the guest proof with a matching built core and checked-in browser workers.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createReadStream,existsSync,readFileSync} from "node:fs";
import {access, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {windowsPath} from "../../../browser/windows-path.ts";
import {runCommand} from "../../../build-tools.js";
import {buildDxgiFactory} from "../../../wine/dxgi/build.js";
import {pinnedWineDxbc} from "../iridia-webgpu/wine-dxbc.mjs";
import {builtinExports} from "../../../process/builtins-pe.js";

assert(process.argv[2],"Usage: node lib/tests/fixtures/dcomp-browser-texture/check.mjs BUILD");
const assets=join(resolve(process.argv[2]),"assets");
const opaqueAlpha=process.argv[3]==="--opaque-alpha";
const d3d11DrawFixture=process.argv[3]==="--draw-fixture";
const d3d11BindingFixture=process.argv[3]==="--binding-fixture";
const d3d11ShaderFixture=d3d11DrawFixture || d3d11BindingFixture || process.argv[3]==="--shader-fixture";
const d3d11IoFixture=process.argv[3]==="--io-fixture";
const d3d11VertexFixture=d3d11DrawFixture || d3d11IoFixture || process.argv[3]==="--vertex-fixture";
if (d3d11ShaderFixture) assert(process.argv[4],"Supply the explicit local capped Iridia --stages Wasm");
const dxgiReadbackPair=process.argv[3]==="--swapchain-readback-fixture";
const dxgiHwndFixture=dxgiReadbackPair || process.argv[3]==="--swapchain-fixture";
const d3d11ReadbackFixture=dxgiReadbackPair || process.argv[3]==="--readback-fixture";
const d3d11CopyRegionFixture=process.argv[3]==="--copy-region-fixture";
const d3d11CopyFixture=d3d11CopyRegionFixture || process.argv[3]==="--copy-fixture";
const d3d11RtvFixture=d3d11ShaderFixture || d3d11VertexFixture || d3d11CopyFixture || dxgiHwndFixture || d3d11ReadbackFixture || process.argv[3]==="--rtv-fixture";
const d3d11ComFixture=opaqueAlpha || d3d11RtvFixture || process.argv[3]==="--com-fixture";
const typedTexture2D=d3d11ComFixture || process.argv[3]==="--typed-texture";
const shaderCalls=d3d11ShaderFixture ? [13,13,14,13,13,13,14,14,13,13,13,14,13] : [];
assert(!process.argv[3] || typedTexture2D, "Unknown fixture option");
const repo=resolve(import.meta.dirname,"../../../.."), browser=join(repo,"lib/browser");
const work=await mkdtemp(join(tmpdir(),"execute-guest-gpu-"));
try {
  const zig=process.env.ZIG ?? "zig";
  const run=(...args)=>runCommand([zig,...args],work);
  const wineSource=process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine");
  buildDxgiFactory(zig,wineSource,work,join(work,"dxgi.dll"),{
    browserSurface:true,typedTexture2D,d3d11ComFixture,d3d11RtvFixture,d3d11VertexFixture,d3d11ShaderFixture,d3d11BindingFixture:d3d11BindingFixture || d3d11DrawFixture,d3d11IoFixture:d3d11IoFixture || d3d11DrawFixture,d3d11DrawFixture,d3d11ReadbackFixture,dxgiHwndFixture,
  });
  if (d3d11ShaderFixture) {
    const dxbc=pinnedWineDxbc(await readFile(join(wineSource,"dlls/d3d11/tests/d3d11.c"),"utf8"));
    const rows=[
      ["vs_a","test_create_input_layout","vs_code"],
      ["vs_b","draw_quad_vs_","default_vs_code"],
      ["literal_ps","test_render_a8","ps_code"],
    ].map(([name,fn,array])=>"static const unsigned char "+name+"[]={"+
      [...dxbc(fn,array)].join(",")+"};");
    await writeFile(join(work,"shader-fixture-code.h"),
      "/* Test-only generated from pinned Wine D3D11 fixtures; see source notices. */\n"+rows.join("\n")+"\n");
  }
  const coreImports=builtinExports("kernel32");
  for(const [dll,exports] of Object.entries({kernel32:coreImports,msvcrt:["_cputs"],
    ...(d3d11ReadbackFixture ? {ntdll:builtinExports("ntdll")} : {}),
    user32:["RegisterClassW","CreateWindowExW","DefWindowProcW","GetMessageW","DispatchMessageW",
      "BeginPaint","EndPaint","FillRect","InvalidateRect","PostQuitMessage",
      ...(dxgiHwndFixture ? ["DestroyWindow"] : [])],
    gdi32:["CreateSolidBrush","DeleteObject"]})) {
    await writeFile(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  const cc=["-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector","-Werror"];
  run("cc",...cc,"-DEXECUTE_TEST_DCOMP_BROWSER_TEXTURE",...(d3d11ComFixture ? ["-DEXECUTE_TEST_DCOMP_D3D11_COM"] : []),
    ...(d3d11RtvFixture ? ["-DEXECUTE_TEST_DCOMP_D3D11_RTV"] : []),"-c",join(repo,"lib/wine/dlls/dcomp.c"),"-o","dcomp.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:dcomp.dll","/implib:dcomp.lib",
    "/def:"+join(repo,"lib/wine/dlls/dcomp.def"),"dcomp.obj","guest-gui.obj","dxgi-factory.lib","kernel32.lib");
  run("c++",...cc,"-fno-exceptions","-fno-rtti",...(opaqueAlpha ? ["-DEXECUTE_TEST_DCOMP_ALPHA"] : []),...(typedTexture2D ? ["-DEXECUTE_TEST_D3D11_TEXTURE"] : []),...(d3d11ComFixture ? ["-DEXECUTE_TEST_D3D11_COM"] : []),
    ...(d3d11RtvFixture ? ["-DEXECUTE_TEST_D3D11_RTV"] : []),
    ...(d3d11ReadbackFixture ? ["-DEXECUTE_TEST_D3D11_READBACK"] : []),
    ...(dxgiHwndFixture ? ["-DEXECUTE_TEST_DXGI_HWND"] : []),
    ...(d3d11VertexFixture ? ["-DEXECUTE_TEST_D3D11_VERTEX"] : []),
    ...(d3d11ShaderFixture ? ["-DEXECUTE_TEST_D3D11_SHADER","-I",work] : []),
    ...(d3d11BindingFixture ? ["-DEXECUTE_TEST_D3D11_BINDINGS"] : []),
    ...(d3d11IoFixture ? ["-DEXECUTE_TEST_D3D11_IO"] : []),
    ...(d3d11DrawFixture ? ["-DEXECUTE_TEST_D3D11_DRAW"] : []),"-c",join(import.meta.dirname,"probe.cpp"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/out:dcomp-browser-texture.exe","probe.obj","dxgi-factory.lib","dcomp.lib","kernel32.lib","msvcrt.lib",
    "user32.lib","gdi32.lib",...(d3d11RtvFixture || opaqueAlpha ? ["guest-gui.obj"] : []),
    ...(d3d11ReadbackFixture ? ["ntdll.lib"] : []));
} catch(error) {
  await rm(work,{recursive:true,force:true});
  throw error;
}
// Only these files are served from the current source; process.wasm and the
// remaining non-graphics assets come from the matching AMD64 build.
const files={
  "/":join(import.meta.dirname,"probe.html"),
  "/process-group.js":join(browser,"process-group.js"),
  "/dcomp-browser-texture.exe":join(work,"dcomp-browser-texture.exe"),
  "/dxgi.dll":join(work,"dxgi.dll"),
  "/dcomp.dll":join(work,"dcomp.dll"),
  "/style.css":join(resolve(process.argv[2]),"style.css"),
  "/graphics/snapshot-worker.js":join(import.meta.dirname,"../dxgi-browser-surface/snapshot-worker.js"),
  "/graphics/vertex-buffer-probe.js":join(import.meta.dirname,"../dxgi-browser-surface/vertex-buffer-probe.js"),
  "/assets/run.js":join(browser,"run.js"),
  "/assets/process-worker.js":join(browser,"process-worker.js"),
};
for(const file of ["renderer-client.js","renderer-protocol.js","renderer-endpoint.js","renderer-worker.js",
                   "contract.js","webgpu.js","webgl2-textures.js","dxgi-test-device.js","dxgi-snapshot-registry.js"])
  files["/graphics/"+file]=join(browser,"graphics",file);
if (d3d11ShaderFixture) {
  files["/iridia-stages.wasm"]=resolve(process.argv[4]);
  for (const file of ["shader-module-fixture.js","stage-contract.js","stage-compiler-worker.js",
                     "worker-contract.js","sdk-stage-client.js"])
    files["/graphics/"+file]=join(import.meta.dirname,file==="stage-contract.js" ? "../../../browser/graphics" : "../iridia-webgpu",file);
}
const serverWorker=windowsPath.toString()+"\n"+await readFile(join(browser,"server-worker.js"),"utf8");
const serviceSource=await readFile(join(assets,"process-services.js"),"utf8");
const service=serviceSource.includes("const DCOMP_SOURCE_BROWSER_SNAPSHOT") ? serviceSource
  : serviceSource+"\nconst DCOMP_SOURCE_BROWSER_SNAPSHOT=27;\n";
const server = createServer(async (req,res) => {
  const path=new URL(req.url,"http://localhost").pathname;
  if(path==="/assets/process-services.js") {
    res.writeHead(200,{"Content-Type":"text/javascript"}).end(service);
    return;
  }
  if(path==="/assets/server-worker.js") {
    res.writeHead(200,{"Content-Type":"text/javascript","Cross-Origin-Embedder-Policy":"require-corp"}).end(serverWorker);
    return;
  }
  const file=Object.hasOwn(files,path) ? files[path]
    : path.startsWith("/assets/") && join(assets,basename(path));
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
  const active=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(active),"Chromium port");
  const port=readFileSync(active,"utf8").split("\n")[0];
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(p=>p.type==="page").webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  let nextId=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data),req=pending.get(reply.id);
    if(!req) return;
    pending.delete(reply.id);
    clearTimeout(req.timer);
    if(reply.error) req.reject(Error(reply.error.message)); else req.resolve(reply.result);
  };
  function call(method,params={}) {
    const id=++nextId;
    const result=new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>{pending.delete(id);reject(Error("CDP command timed out"));},15000);
      pending.set(id,{resolve,reject,timer});
    });
    socket.send(JSON.stringify({id,method,params}));
    return result;
  }
  async function evalPage(expression,awaitPromise=false) {
    try {
      const reply=await call("Runtime.evaluate",{expression,awaitPromise,returnByValue:true});
      if(reply.exceptionDetails) throw Error(reply.exceptionDetails.exception.description || expression);
      return reply.result.value;
    } catch(error) {
      if(!/execution context/i.test(error.message)) throw error;
    }
  }
  async function key(name) {
    await evalPage("document.querySelector('canvas').focus()");
    for(const type of ["keyDown","keyUp"]) await call("Input.dispatchKeyEvent",
      {type,key:name,code:"Key"+name,windowsVirtualKeyCode:name.charCodeAt(0)});
  }
  async function until(fn,label) {
    for(let i=0;i<180;i++) {
      if(launchError) throw launchError;
      if(chrome.exitCode!==null || chrome.signalCode) throw Error("Chromium stopped");
      const result=await fn();
      if(result) return result;
      await sleep(100);
    }
    throw Error("Timed out: "+label);
  }

  const blue=[0,0,255,255],red=[255,0,0,255],green=[0,255,0,255];
  async function frame(marker,color,closes) {
    let state;
    await until(async()=>{
      state=await evalPage("window.checkState?.()");
      if(state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
      return state?.log.includes(marker+"\n") && state?.closes===closes && !state.duplicateCloses &&
        JSON.stringify(state.pixels)===JSON.stringify([blue,color,color,blue]);
    },marker).catch(error=>{throw Error(error.message+" "+JSON.stringify(state));});
    console.log(marker,state.pixels,state.closes);
  }
  const url="http://127.0.0.1:"+server.address().port+"/";
  if (d3d11ReadbackFixture) {
    for (const [mode,flags] of [
      ["readback-disabled",""], ["readback","&readback"], ["readback-loss","&readback"],
      ...(dxgiReadbackPair ? [["readback-disabled","&dxgi-hwnd"]] : []),
    ]) {
      await call("Page.navigate",{url:url+"?rtv&mode="+mode+flags});
      if (mode==="readback-loss") {
        await until(async()=>{
          const state=await evalPage("window.checkState?.()");
          if (state?.error || (state?.mode===mode && !state.pending)) throw Error(JSON.stringify(state));
          return state?.mode===mode && state.waitingReadback;
        },"actual GPU bytes waiting before loss");
        assert(await evalPage("window.allowLostReadback()",true));
      }
      const state=await until(async()=>{
        const result=await evalPage("window.checkState?.()");
        return result?.mode===mode && !result.pending ? result : undefined;
      },mode);
      assert.equal(state.exit,42,JSON.stringify(state));
      assert.equal(state.error,undefined);
      assert.equal(state.pixels,null);
      assert.equal(state.commands.at(-1),6);
      const recorded=state.commands.filter(op=>op===17 || op===19 || op===20);
      if (mode==="readback-disabled") assert.deepEqual(recorded,[]);
      else if (mode==="readback") {
        assert.deepEqual(recorded,[19,17,20,17,20,19,17,20],"no copy while mapped or across color formats");
        assert.match(state.log,/odd-pitch staging pixels verified/);
        assert.match(state.log,/RGBA8 render target bytes verified/);
      } else {
        assert.deepEqual(recorded,[19,17,20,20]);
        assert.match(state.log,/lost readback withheld/);
      }
      console.log("AMD64 D3D11",mode,recorded);
    }
  }
  if (dxgiHwndFixture) {
    const disabled="swapchain-disabled";
    for (const flags of dxgiReadbackPair ? ["","&readback"] : [""]) {
      await call("Page.navigate",{url:url+"?rtv&mode="+disabled+flags});
      const denied=await until(async()=>{
        const state=await evalPage("window.checkState?.()");
        return state?.mode===disabled && !state.pending ? state : false;
      },"disabled swapchain"+flags);
      assert.equal(denied.exit,42,JSON.stringify(denied));
      assert.deepEqual(denied.commands,[1,11,9,4,6],"disabled fixture allocates no usable HWND binding");
    }
    async function solid(marker,color,closes) {
      let state;
      await until(async()=>{
        state=await evalPage("window.checkState?.()");
        if (state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
        return state?.log.includes(marker+"\n") && state.closes===closes && !state.duplicateCloses &&
          JSON.stringify(state.pixels)===JSON.stringify([color,color,color,color]);
      },marker).catch(error=>{throw Error(error.message+" "+JSON.stringify(state));});
    }
    for (const mode of ["swapchain","swapchain-loss",...(dxgiReadbackPair ? ["swapchain-both"] : [])]) {
      const both=mode==="swapchain-both";
      await call("Page.navigate",{url:url+"?rtv&dxgi-hwnd&mode="+mode+(both ? "&readback" : "")});
      await solid("window ready",blue,0);
      await key("A"); await solid("window staged red",blue,0);
      await key("B"); await solid("window present red",red,1);
      await key("C"); await solid("window staged green",red,1);
      await key("D"); await solid("window present green",green,2);
      if (mode!=="swapchain-loss") {
        await key("F"); await solid("hidden present withheld",green,2);
      } else {
        await key("A");
        await until(async()=>((await evalPage("window.checkState?.()"))?.log.match(/window staged red/g)?.length===2),
          "second staged red on retained green window");
        await key("L");
        await until(async()=>{
          const state=await evalPage("window.checkState?.()");
          if(state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
          return state?.waitingSwapchainFrame;
        },"real GPU snapshot held before device loss");
        assert(await evalPage("window.allowLostSwapchainFrame()",true));
        await solid("lost frame withheld",green,3);
      }
      await key("X");
      const state=await until(async()=>{
        const out=await evalPage("window.checkState?.()");
        return out && !out.pending ? out : false;
      },"retired swapchain "+mode);
      assert.equal(state.exit,42,JSON.stringify(state));
      assert.equal(state.duplicateCloses,0);
      assert.equal(state.closes,mode==="swapchain-loss" ? 3 : 2);
      assert.equal(state.commands.at(-1),6,"final GPU/device ownership retired");
      assert.match(state.log,mode==="swapchain-loss" ? /lost swapchain released/ : /retired HWND independently rejected/);
      const maps=state.commands.filter(op=>[17,19,20].includes(op));
      if (both) {
        assert.deepEqual(maps,[19,17,20,19,17,20,19,17,20]);
        assert.equal(state.log.match(/owned swapchain buffer staged and mapped/g)?.length,3);
        console.log("DXGI HWND-owned buffer copied and Map(READ) before Present and after final chain Release");
      } else assert.deepEqual(maps,[], "HWND-only publication never uses CPU staging");
      console.log("Real AMD64 IDXGISwapChain owns one browser HWND: staged/Presented pixels, held buffer, hidden/gone HWND and owning GPU loss",mode);
    }
  }
  if (opaqueAlpha) {
    await call("Page.navigate",{url:url+"?mode=opaque-alpha-disabled"});
    const denied=await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      return state?.mode==="opaque-alpha-disabled" && !state.pending ? state : undefined;
    },"opaque scope disabled");
    assert.equal(denied.error,undefined,JSON.stringify(denied));
    assert.equal(denied.exit,42);
    assert.deepEqual(denied.commands,[],"disabled mode must not reach the provider");
    await call("Page.navigate",{url:url+"?mode=opaque-alpha"});
    await frame("ready",blue,0);
    await key("A"); await frame("red staged",blue,0);
    const blended=[128,0,127,255], solidGreen=[0,200,0,255];
    await key("B"); await frame("red commit",blended,0);
    await key("H"); await frame("ignore staged",blended,0);
    await key("B"); await frame("red commit",red,1);
    await key("J"); await frame("unspecified staged",red,1);
    await key("B"); await frame("red commit",solidGreen,2);
    await key("W"); await frame("premultiplied staged",solidGreen,2);
    await key("B"); await frame("red commit",blended,3);
    await key("H"); await frame("ignore staged",blended,3);
    await key("B"); await frame("red commit",red,4);
    assert.deepEqual(await evalPage("window.state.freezeModes"),[0,1,1,0,1]);
    assert(await evalPage("window.forceLoss()",true));
    await key("K"); await frame("owning device removed",red,4);
    await key("L"); await frame("lost commit refused",red,4);
    await key("X"); await frame("released",red,4);
    await key("F"); await frame("cleared",blue,5);
    await key("Q");
    const final=await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      return state && !state.pending ? state : false;
    },"opaque DComp fixture cleanup");
    assert.equal(final.exit,42,JSON.stringify(final));
    assert.equal(final.closes,5);
    assert.equal(final.duplicateCloses,0);
    assert.equal(final.commands.at(-1),6);
    console.log("Real AMD64 DComp pixels: transparent until Commit, ignored zero/partial alpha, preserved premultiplied blending, frozen snapshots and GPU loss");
  }
  if (!opaqueAlpha && !d3d11ReadbackFixture && !dxgiHwndFixture) {
  if (d3d11ComFixture) {
    for (const [mode,code,commands] of [
      ["dxgi-only",42,[1,6]],
      ["feature",0xe001d311,[1,11]],
      ["pitch",0xe001d311,[1,11,2]],
      ["resource",0xe001d311,[1,11,2]],
      ...(d3d11RtvFixture ? [
        ["invalid-clear",0xe001d311,[1,11,9,10]],
        ["wire-scope",42,[1,11,9,4,6]],
        ...(d3d11DrawFixture ? [["draw-invalid",0xe001d311,[1,11,11]]] : []),
      ] : []),
    ]) {
      await call("Page.navigate",{url:url+"?mode="+mode+(d3d11RtvFixture ? "&rtv" : "")});
      const denied=await until(async()=>{
        const state=await evalPage("window.checkState?.()");
        return state?.mode===mode && !state.pending ? state : undefined;
      },"unsupported "+mode);
      assert.equal(denied.error,undefined,JSON.stringify(denied));
      assert.equal(denied.exit>>>0,code);
      assert.deepEqual(denied.commands,commands);
      assert.equal(denied.pixels,null,"invalid draw never started a native window");
    }
  }
  await call("Page.navigate",{url:url+(d3d11DrawFixture ? "?rtv&shader&vertex&draw" : d3d11BindingFixture ? "?rtv&shader&bindings" : d3d11ShaderFixture ? "?rtv&shader" :
    d3d11VertexFixture ? "?rtv&vertex" : d3d11CopyRegionFixture ? "?rtv&mode=copy-region" :
    d3d11RtvFixture ? "?rtv" : "")});
  await frame("ready",blue,0);
  if(typedTexture2D) assert.deepEqual(await evalPage("window.state.commands"),
    d3d11RtvFixture ? [1,11,2,3,4,9,4,...(d3d11VertexFixture ? [12] : []),
      ...shaderCalls] : d3d11ComFixture ? [1,11,2,3,4] : [1,2,3,4],
    "only the real typed texture creation, initial upload and release are sent, never validation");
  if (d3d11CopyFixture) {
    await key("R");
    await frame("copy staged",blue,0);
    const copies=d3d11CopyRegionFixture ? [9,9,3,18,3,18,18,9,3,18,4,4,9,9,10,17,18,4,4,7,9,3] :
      [9,9,3,17,9,9,4,4,4,7,9,3];
    assert.deepEqual(await evalPage("window.state.commands.slice(7)"),copies,
      "only planned SDK copies and direct rejection probes are forwarded; source textures retire before freeze");
    await key("S");
    const yellow=[255,255,0,255],untouched=[32,64,96,255],magenta=[255,0,255,255];
    const expected=d3d11CopyRegionFixture ? [magenta,green,untouched,yellow] : [red,green,blue,yellow];
    const checkCopyPixels=async marker=>{
      await until(async()=>{
        const state=await evalPage("window.checkState?.()");
        if(state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
        if (!state?.log.includes(marker+"\n")) return false;
        return JSON.stringify(await evalPage("window.drawPixels()"))===JSON.stringify(expected);
      },marker);
    };
    await checkCopyPixels("copy committed");
    assert(await evalPage("window.forceLoss()",true));
    await key("E");
    await checkCopyPixels("lost copy ignored");
    const command=d3d11CopyRegionFixture ? 18 : 17;
    assert.equal((await evalPage("window.state.commands")).filter(op=>op===command).length,
      d3d11CopyRegionFixture ? 6 : 2,
      "post-loss request traverses the owner without publishing or disturbing the committed copy");
    await key("X"); await key("F"); await key("Q");
    const result=await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      return state && !state.pending ? state : false;
    },"copy fixture cleanup");
    assert.equal(result.exit,42,JSON.stringify(result));
    assert.equal(result.closes,1);
    assert.equal(result.duplicateCloses,0);
    assert.equal(result.commands.at(-1),6,"final COM owner closes after its copied and source textures retire");
    console.log(d3d11CopyRegionFixture ?
      "AMD64 SDK CopySubresourceRegion: offset region, whole null box, and far corner of a 2048-by-2048 GPU copy, verified in HWND pixels" :
      "AMD64 SDK CopyResource: exact scoped GPU-only copy, source retirement before DComp freeze, four HWND pixels",expected);
  } else {
  if (d3d11VertexFixture) {
    assert.deepEqual(await evalPage("window.verifyVertexProbe()",true),[red,red,blue,blue],
      "GPU read the original asymmetric vertex data after the guest changed its staging bytes");
    if (d3d11IoFixture) {
      await key("I"); await frame("bound native I/O",blue,0);
      assert.deepEqual(await evalPage("window.verifyVertexProbe()",true),[red,red,blue,blue],
        "The preexisting GPU probe can still use the buffer after all native external refs dropped");
      await key("O"); await frame("rebound native I/O",blue,0);
      assert.deepEqual(await evalPage("window.verifyVertexProbe()",true),[red,red,blue,blue]);
      assert.equal((await evalPage("window.state.commands")).filter(op=>op===4).length,2,
        "No bound resources are retired during valid unbind/rebind with external refs");
    } else if (!d3d11DrawFixture) {
      await key("V"); await frame("vertex retired",blue,0);
      assert.equal(await evalPage("window.verifyStaleBuffer()",true),true);
    }
  }
  if (d3d11ShaderFixture) {
    assert.equal(await evalPage("window.verifyGuestShaders()",true),true);
    if (d3d11BindingFixture) {
      await key("T"); await frame("bound native shaders",blue,0);
      await key("U"); await frame("replaced native shaders",blue,0);
      await key("W"); await frame("cleared native bindings",blue,0);
      assert.equal(await evalPage("window.verifyNativeBindings()",true),true);
    } else if (!d3d11DrawFixture) {
      await key("J"); await frame("shader retired",blue,0);
      assert.equal(await evalPage("window.verifyReleasedShader()",true),true);
    }
  }
  if (d3d11DrawFixture) {
    const shaderColor=[0,64,128,255];
    assert.equal(await evalPage("window.prepareDrawControl()",true),true);
    await key("G"); await frame("triangle staged",blue,0);
    const commands=await evalPage("window.state.commands");
    assert.deepEqual(await evalPage("window.state.drawRanges"),[[16,1,6]],
      "the guest's exact byte offset, startVertex and vertexCount reach the broker unchanged");
    const draw=commands.indexOf(16);
    assert(draw>0 && commands.lastIndexOf(16)===draw && commands[draw+1]===7 &&
      commands[draw+2]===10,"one native triangle-list draw is snapshotted before later staged texture mutation");
    await key("H");
    let measured;
    await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      if(state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
      if (!state?.log.includes("triangle commit\n")) return false;
      measured=await evalPage("window.drawPixels()");
      return measured && JSON.stringify(measured)===JSON.stringify([shaderColor,red,red,shaderColor]);
    },"native DXBC triangle pixels").catch(error=>{throw Error(error.message+" "+JSON.stringify(measured));});
    console.log("actual AMD64 SDK Draw(6,1), offset 16 / two compiled Wine DXBC triangles",measured);
    assert.equal(await evalPage("window.verifyDrawRaceAndUntouched()",true),true,
      "same-device independent texture and recycled target preserved across actual in-flight stale Draw");
    await key("J"); await key("V"); // no persistent bind ownership needed by later clear regressions
  }
  const baseCloses=d3d11DrawFixture ? 1 : 0;
  if (d3d11DrawFixture) {
    await key("A");
    await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      return state?.log.includes("red staged\n") && !state.duplicateCloses;
    },"red pending after triangle");
  } else { await key("A"); await frame("red staged",blue,0); }
  await key("B"); await frame("red commit",red,baseCloses);
  await key("C"); await frame("green staged",red,baseCloses);
  await key("D"); await frame("green commit",green,baseCloses+1);
  if (d3d11RtvFixture) {
    assert.equal(await evalPage("window.checkRendererScopes()",true),true);
    if (!d3d11BindingFixture && !d3d11IoFixture && !d3d11DrawFixture) assert.deepEqual(await evalPage("window.state.commands"),[1,11,2,3,4,9,4,...(d3d11VertexFixture ? [12,4] : []),
      ...shaderCalls,...(d3d11ShaderFixture ? [4] : []),9,10,7,10,4,9,10,7,8,10,4],
      "the window draw used an actual render clear, not texture upload");
  }
  assert(await evalPage(d3d11DrawFixture ? "window.verifyDrawLossRace()" : "window.forceLoss()",true));
  if (d3d11RtvFixture) assert.equal(await evalPage("window.clearLostTarget()",true),"device-lost");
  if (d3d11VertexFixture && !d3d11IoFixture && !d3d11DrawFixture) assert.equal(await evalPage("window.probeLostVertex()",true),"device-lost");
  if (d3d11IoFixture) {
    await key("N"); await frame("lost native I/O unchanged",green,1);
  }
  if (d3d11BindingFixture) {
    await key("Y"); await frame("lost native bindings unchanged",green,1);
  }
  if (d3d11DrawFixture) {
    await key("M"); await frame("lost draw ignored",green,baseCloses+1);
    assert.equal((await evalPage("window.state.commands")).filter(op=>op===16).length,1);
  }
  if (d3d11ComFixture) {
    await key("K"); await frame("owning device removed",green,baseCloses+1);
    assert.equal(await evalPage("window.createReplacement()",true),true,"renderer created a fresh device token");
    if (d3d11ShaderFixture) assert.equal(await evalPage("window.verifyForeignShader()",true),true);
    await key("K");
    await until(async()=>{
      const state=await evalPage("window.checkState?.()");
      if(state?.error || (state && !state.pending)) throw Error(JSON.stringify(state));
      return state?.log.split("owning device removed\n").length===3;
    },"old native device does not resurrect after a new GPU device is created");
  }
  await key("L"); await frame("lost commit refused",green,baseCloses+1);
  await key("X"); await frame("released",green,baseCloses+1);
  await key("F"); await frame("cleared",blue,baseCloses+2);
  await key("Q");
  const final=await until(async()=>{
    const state=await evalPage("window.checkState?.()");
    return state && !state.pending ? state : undefined;
  },"guest exit");
  assert.equal(final.exit,42,JSON.stringify(final));
  assert.equal(final.duplicateCloses,0);
  assert.equal(final.closes,baseCloses+2);
  if(d3d11BindingFixture) {
    assert.deepEqual(await evalPage("window.state.commands.slice(-4)"),[4,4,4,6],
      "Bound children, even on loss, are destroyed before the final device close");
    console.log("Native D3D11 bound-state pin/COM lifetime, strict replacement and owning pipeline validation verified");
  }
  if(d3d11IoFixture) {
    assert.deepEqual(await evalPage("window.state.commands.slice(-3)"),[4,4,6],
      "Bound vertex and render-target resources are destroyed before the final device close");
    console.log("Native typed IA/OM bindings, acyclic resource retention, exact slot/range and loss behavior verified");
  }
  if (d3d11DrawFixture) {
    for (const [keyCode,label] of [["P","startVertex UINT_MAX"],["Z","vertexCount UINT_MAX"]]) {
      await call("Page.navigate",{url:url+"?rtv&shader&vertex&draw&mode="+keyCode});
      await until(async()=>{
        const state=await evalPage("window.checkState?.()");
        return state?.mode===keyCode && state.pending && state.log.includes("ready\n");
      },"guest ready for "+label);
      await key(keyCode);
      const denied=await until(async()=>{
        const state=await evalPage("window.checkState?.()");
        return state?.mode===keyCode && !state.pending ? state : false;
      },"overflow refused: "+label);
      assert.equal(denied.error,undefined,JSON.stringify(denied));
      assert.equal(denied.exit>>>0,0xe001d311,label);
      assert.deepEqual(denied.drawRanges,[],label+" did not submit to any host");
      assert(!denied.commands.includes(16) && !denied.commands.includes(7),label+" did not mutate the HWND");
    }
    console.log("AMD64 rejects overflowing start/count before submitting a producer; renderer rejects malformed triangle ranges");
  }
  if(d3d11ShaderFixture) console.log("Native SDK shader/layout DeviceChild ownership and validated persistent modules verified");
  if(d3d11VertexFixture) console.log("Wine SDK immutable vertex buffer: genuine retained GPU data pixels and type/scope/lifetime verified");
  if(d3d11RtvFixture) console.log("Wine SDK RTV lifetime and real WebGPU attachment clears, stale/foreign/lost rejection verified");
  if(d3d11ComFixture) {
    assert.deepEqual(final.commands.slice(-1),[6],"device closes after final COM release");
    console.log("AMD64 ID3D11Device/Context/Texture2D identity, private-data lifetime, rejected profile and pitch, and real DComp pixels verified");
  } else if(typedTexture2D) console.log("D3D11 SDK Texture2D descriptor, no-submission validation and pitched initial/update upload verified; no D3D11 IIDs advertised");
  console.log("Public opt-in DComp browser scene: same DXGI device, frozen EndDraw, atomic HWND Commit and loss/lease retirement verified");
  }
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
