// Serve pinned source-derived DXBC and explicit local compiler Wasm to Chromium.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createHash} from "node:crypto";
import {mkdtemp, readFile, rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

assert(process.argv[2] && process.argv[3],"Usage: node check.mjs COMPILER.wasm PINNED_WINE_D3D11_C [--workers|--stages]");
const workers = process.argv[4] === "--workers";
const stages = process.argv[4] === "--stages";
assert(!process.argv[4] || workers || stages, "Unknown browser fixture option");
const wine=await readFile(process.argv[3],"utf8");
assert.equal(createHash("sha256").update(wine).digest("hex"),
  "0464fefd5e8b4de7597f6b2cf291d6fba5f96947dad4b2aa21d8323686dbd1d7","Fixture provenance must match pinned Wine 11.23");
function dxbc(functionName,arrayName) {
  const start=wine.indexOf("static void "+functionName+"(");
  assert(start>=0,functionName+" missing in the pinned source");
  const end=wine.indexOf("\nstatic ",start+12);
  const block=wine.slice(start,end).replace(/#if 0[\s\S]*?#endif/g,"");
  const match=block.match(new RegExp("static const DWORD "+arrayName+"\\[\\]\\s*=\\s*\\{([^}]+)\\}"));
  assert(match,arrayName+" missing in "+functionName);
  const words=Array.from(match[1].matchAll(/0x[0-9a-f]{8}/gi),m=>Number.parseInt(m[0],16));
  const out=Buffer.alloc(words.length*4);
  words.forEach((word,i)=>out.writeUInt32LE(word,i*4));
  assert.equal(out.subarray(0,4).toString(),"DXBC");
  assert.equal(out.readUInt32LE(24),out.length,"malformed embedded container");
  return out;
}
const paths={
  "/":["text/html",await readFile(new URL(stages ? "stages.html" : workers ? "workers.html" : "probe.html",import.meta.url))],
  "/compiler.wasm":["application/wasm",await readFile(process.argv[2])],
  "/depth-vs.dxbc":["application/octet-stream",dxbc("draw_quad_z_","vs_code")],
  "/uniform-ps.dxbc":["application/octet-stream",dxbc("draw_color_quad_","ps_color_code")],
  "/mrt-vs.dxbc":["application/octet-stream",dxbc("test_shader_stage_input_output_matching","vs_code")],
  "/mrt-ps.dxbc":["application/octet-stream",dxbc("test_shader_stage_input_output_matching","ps_code")],
};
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
  for (const script of ["stage-contract.js","stage-compiler-worker.js","worker-contract.js","shader-module-fixture.js"]) {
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
const profile = await mkdtemp(join(tmpdir(),"execute-iridia-pixels-"));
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
      const timer=setTimeout(() => reject(new Error("Iridia browser graphics test timed out")),20000);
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
  assert.ok(ready,"Page did not launch the Iridia fixture");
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
    assert.deepEqual(result.mrt.map(test=>test.pixels),[
      [[255,0,0,255],[0,255,0,255]], result.wineExpected,
    ],"pinned Iridia semantic linking differs from the Wine DXBC register-order differential");
    assert.deepEqual(result.matchesWine,[false,true]);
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
