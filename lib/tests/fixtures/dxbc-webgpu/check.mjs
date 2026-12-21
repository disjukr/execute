// Serve local DXBC fixtures and the same shader compiler as the browser device.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {pinnedWineDxbc} from "./wine-dxbc.mjs";
import {dxbcFiles} from "../../../wine/dxgi/build.js";
import {mkdtemp, readFile, rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const option=process.argv[2];
const workers=option==="--workers", stages=option==="--stages";
assert(!option || workers || stages, "Usage: node check.mjs [--workers|--stages]");
const dxbc=pinnedWineDxbc(await readFile(new URL("../../../../vendor/wine/dlls/d3d11/tests/d3d11.c",import.meta.url),"utf8"));
const paths={
  "/":["text/html",await readFile(new URL(stages ? "stages.html" : workers ? "workers.html" : "probe.html",import.meta.url))],
  "/depth-vs.dxbc":["application/octet-stream",dxbc("draw_quad_z_","vs_code")],
  "/uniform-ps.dxbc":["application/octet-stream",dxbc("draw_color_quad_","ps_color_code")],
  "/mrt-vs.dxbc":["application/octet-stream",dxbc("test_shader_stage_input_output_matching","vs_code")],
  "/mrt-ps.dxbc":["application/octet-stream",dxbc("test_shader_stage_input_output_matching","ps_code")],
};
for (const script of [...dxbcFiles,"stage-contract.js"]) {
  paths["/graphics/"+script]=["text/javascript",await readFile(new URL("../../../browser/graphics/"+script,import.meta.url))];
}
for (const script of ["pair.js","integer.js","readback.js","modules.js"]) {
  paths["/"+script]=["text/javascript",await readFile(new URL(script,import.meta.url))];
}
if (workers) {
  for (const script of ["worker-contract.js", "compiler-worker.js", "renderer-worker.js"]) {
    paths["/" + script] = ["text/javascript", await readFile(new URL(script, import.meta.url))];
  }
  for (const script of ["webgpu.js", "contract.js"]) {
    paths["/graphics/" + script] = ["text/javascript",
      await readFile(new URL("../../../browser/graphics/" + script, import.meta.url))];
  }
}
if (stages) {
  paths["/layout-vs.dxbc"]=["application/octet-stream",dxbc("test_create_input_layout","vs_code")];
  paths["/reuse-vs.dxbc"]=["application/octet-stream",dxbc("draw_quad_vs_","default_vs_code")];
  paths["/literal-ps.dxbc"]=["application/octet-stream",dxbc("test_render_a8","ps_code")];
  for (const script of ["stage-compiler-worker.js","worker-contract.js","shader-module-fixture.js"]) {
    paths["/graphics/" + script] = paths["/" + script] =
      ["text/javascript", await readFile(new URL(script, import.meta.url))];
  }
  for (const script of ["snapshot-worker.js","vertex-buffer-probe.js"]) {
    paths["/graphics/" + script] = ["text/javascript",
      await readFile(new URL("../dxgi-browser-surface/" + script, import.meta.url))];
  }
  for (const script of ["webgpu.js","contract.js","renderer-endpoint.js","renderer-client.js","renderer-protocol.js"]) {
    paths["/graphics/" + script] = ["text/javascript",
      await readFile(new URL("../../../browser/graphics/" + script, import.meta.url))];
  }
}
const server = createServer((req,res) => {
  const path = new URL(req.url, "http://127.0.0.1").pathname;
  const item = Object.hasOwn(paths, path) ? paths[path] : null;
  if (!item) { res.writeHead(404).end(); return; }
  res.writeHead(200,{"Content-Type":item[0]}).end(item[1]);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-dxbc-pixels-"));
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
      const timer=setTimeout(() => reject(new Error("DXBC browser graphics test timed out")),20000);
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
  assert.ok(ready,"Page did not launch the DXBC fixture");
  let result;
  try {
    ({result:{value:result}}=await cdp("Runtime.evaluate",{
      expression:"window.run",awaitPromise:true,returnByValue:true,
    }));
  } catch(error) {
    if (!stages) throw error;
    const phase=await cdp("Runtime.evaluate",{expression:"window.stageFixturePhase",returnByValue:true});
    throw Error("Stage fixture failed while "+phase.result.value,{cause:error});
  }
  if (software) assert.equal(workers ? result.adapter.isFallbackAdapter : result.adapter.software, true,"software WebGPU requested but no fallback was used");
  if (stages) {
    assert.equal(result.firstPipeline.validated, true);
    assert.equal(result.reuse.validated, true);
    assert.notEqual(result.firstPipeline.vertexDigest,result.reuse.vertexDigest);
    assert.equal(result.negatives.length,8);
  } else if (workers) {
    assert.deepEqual(result.counts, {copies: 4, transfers: 4, readbacks: 0});
    assert.deepEqual(result.mrt, [[0, 255, 0, 255], [255, 0, 0, 255]]);
  } else {
    assert.deepEqual(result.mrt, [[0,255,0,255],[255,0,0,255]]);
    assert.equal(result.words,31);
  }
  console.log(JSON.stringify(result));
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true});
}
