// Run with Node 22+ and Chromium: CHROME=/path/to/chromium node lib/tests/webgpu-renderer.mjs.
// In a GPU-less CI environment, set EXECUTE_WEBGPU_SOFTWARE=1 to opt in to SwiftShader.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdtemp, readFile, rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const width = 4, height = 3;
const worker = `
import {createWebGpuBackend} from "/webgpu.js";
import {createGraphicsDevice} from "/contract.js";
const pixel = (r, g, b) => [r, g, b, 255];
const same = (actual, expected, label) => {
  if (String(actual) !== String(expected)) throw new Error(label + ": " + String(actual));
};
const fails = (fn, code) => {
  try { fn(); }
  catch (error) { if (error.code === code) return; throw error; }
  throw new Error("Expected " + code);
};
let backend, graphics;
onmessage = async ({data}) => {
  try {
    if (data === "cleanup") {
      const texture = graphics.createTexture2D({width:32,height:32,format:"rgba8unorm"});
      const pendingRead = graphics.readTexture2D(texture,{x:0,y:0,width:32,height:32})
        .then(() => "resolved", error => error.code);
      graphics.dispose();
      same(await pendingRead, "device-lost", "pending read after device loss");
      same((await backend.lost).code, "device-lost", "device loss");
      fails(() => graphics.createTexture2D({width:1,height:1,format:"rgba8unorm"}), "device-lost");
      postMessage({done: true});
      return;
    }
    // Unsupported must be distinguishable from a broken driver or a blank canvas.
    try {
      await createWebGpuBackend({gpu: null});
      throw new Error("missing WebGPU unexpectedly accepted");
    } catch (error) {
      same(error.code, "unsupported", "missing API");
    }
    try {
      await createWebGpuBackend({gpu: {requestAdapter:async () => null}});
      throw new Error("missing adapter unexpectedly accepted");
    } catch (error) {
      same(error.code, "unsupported", "missing adapter");
    }
    backend = await createWebGpuBackend({canvas: data});
    graphics = createGraphicsDevice(backend);
    const src = graphics.createTexture2D({width:3,height:2,format:"rgba8unorm"});
    const dst = graphics.createTexture2D({width:4,height:3,format:"rgba8unorm"});
    const short = graphics.createTexture2D({width:2,height:2,format:"rgba8unorm"});
    const bgra = graphics.createTexture2D({width:4,height:3,format:"bgra8unorm"});
    fails(() => graphics.presentTexture2D(short), "invalid-input");
    fails(() => graphics.presentTexture2D(bgra), "unsupported");
    graphics.destroyTexture(short);
    fails(() => graphics.presentTexture2D(short), "invalid-resource");
    fails(() => graphics.uploadTexture2D(src,{x:0,y:0,width:3,height:2},{
      data:new Uint8Array(26),bytesPerRow:15,
    }), "invalid-input");
    const red = pixel(255,0,0), green = pixel(0,255,0), blue = pixel(0,0,255);
    const yellow = pixel(255,255,0), cyan = pixel(0,255,255), white = pixel(255,255,255);
    const base = pixel(34,56,78);
    const storage = new Uint8Array(40).fill(19);
    const input = storage.subarray(5,32); // 15-byte row pitch, omit last row's trailing pad.
    input.set([...red,...green,...blue],0);
    input.set([...yellow,...cyan,...white],15);
    graphics.uploadTexture2D(src,{x:0,y:0,width:3,height:2},{data:input,bytesPerRow:15});
    input.fill(33); // queue must consume the view at submission, not later in a draw.
    graphics.uploadTexture2D(dst,{x:0,y:0,width:4,height:3},{
      data:new Uint8Array(Array(12).fill(base).flat()),bytesPerRow:16,
    });
    graphics.copyTexture2D(src,dst,{x:1,y:0,width:2,height:2},{x:1,y:1});
    graphics.destroyTexture(src); // submitted copy must keep its input alive.
    const expected = [
      base,base,base,base,
      base,green,blue,base,
      base,cyan,white,base,
    ].flat();
    same(await graphics.readTexture2D(dst,{x:0,y:0,width:4,height:3}),expected,"RGBA readback");
    same(await graphics.readTexture2D(dst,{x:1,y:1,width:2,height:2}),[
      ...green,...blue,...cyan,...white,
    ],"sub-rectangle readback");
    const rawBGRA = new Uint8Array([18,50,230,255,3,40,160,255]);
    const bgraCopy = graphics.createTexture2D({width:4,height:3,format:"bgra8unorm"});
    graphics.uploadTexture2D(bgra,{x:1,y:2,width:2,height:1},{data:rawBGRA,bytesPerRow:8});
    graphics.copyTexture2D(bgra,bgraCopy,{x:1,y:2,width:2,height:1},{x:0,y:0});
    same(await graphics.readTexture2D(bgraCopy,{x:0,y:0,width:2,height:1}),rawBGRA,"BGRA bytes");
    const exactAlphaBytes=new Uint8Array([0,0,255,0, 0,200,0,128]);
    const alphaRegion={x:0,y:0,width:2,height:1};
    const alphaTexture=graphics.createTexture2D({width:2,height:1,format:"bgra8unorm"});
    const alphaSerial=graphics.uploadTexture2D(alphaTexture,alphaRegion,{data:exactAlphaBytes,bytesPerRow:8});
    same(await graphics.snapshotTexture2D(alphaTexture,alphaSerial,"straight").then(
      ()=>"accepted", error=>error.code),"invalid-input","reject unknown snapshot mode");
    const {bitmap}=await graphics.snapshotTexture2D(alphaTexture,alphaSerial,"opaque");
    try {
      const ctx=new OffscreenCanvas(2,1).getContext("2d");
      ctx.drawImage(bitmap,0,0);
      same(ctx.getImageData(0,0,2,1).data,[255,0,0,255,0,200,0,255],"opaque snapshot RGB");
      // Test-only readback: the conversion must not modify the source or
      // similarly clear its alpha for other consumers.
      same(await graphics.readTexture2D(alphaTexture,alphaRegion),exactAlphaBytes,
        "opaque snapshot preserves original source alpha");
    } finally { bitmap.close(); }
    graphics.destroyTexture(alphaTexture);
    graphics.destroyTexture(bgra);
    graphics.destroyTexture(bgraCopy);
    const presentSerial = graphics.presentTexture2D(dst);
    if (graphics.completedSerial >= presentSerial) throw new Error("Present was reported as already complete");
    await graphics.waitForSerial(presentSerial);
    same(graphics.completedSerial, presentSerial, "present fence");
    graphics.destroyTexture(dst);
    postMessage({expected, adapter:backend.adapterInfo});
  } catch (error) {
    postMessage({error: error.stack || String(error), code: error.code});
  }
};`;
const page = `<!doctype html><html><meta charset="utf-8"><body>
<canvas width="${width}" height="${height}"></canvas>
<script type="module">
const worker = new Worker("/worker.js",{type:"module"});
window.run = new Promise((resolve,reject) => {
  let drawn;
  worker.onmessage = async ({data}) => {
    if (data.error) { reject(new Error((data.code || "error") + ": " + data.error)); return; }
    if (data.done) { worker.terminate(); resolve(drawn); return; }
    const canvas = document.querySelector("canvas");
    await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
    const verify = document.createElement("canvas");
    verify.width = canvas.width;
    verify.height = canvas.height;
    const ctx = verify.getContext("2d",{willReadFrequently:true});
    ctx.drawImage(canvas,0,0);
    const present = Array.from(ctx.getImageData(0,0,canvas.width,canvas.height).data);
    drawn = {...data,present};
    worker.postMessage("cleanup");
  };
  worker.onerror = (event) => reject(event.error || new Error(event.message));
  const canvas = document.querySelector("canvas").transferControlToOffscreen();
  worker.postMessage(canvas,[canvas]);
});
</script>`;
const paths = {
  "/": ["text/html", page],
  "/worker.js": ["text/javascript", worker],
  "/webgpu.js": ["text/javascript", await readFile(new URL("../browser/graphics/webgpu.js", import.meta.url))],
  "/contract.js": ["text/javascript", await readFile(new URL("../browser/graphics/contract.js", import.meta.url))],
};
const server = createServer((req,res) => {
  const item = Object.hasOwn(paths, req.url) ? paths[req.url] : null;
  if (!item) { res.writeHead(404).end(); return; }
  res.writeHead(200,{"Content-Type":item[0]}).end(item[1]);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-webgpu-"));
const software = process.env.EXECUTE_WEBGPU_SOFTWARE === "1";
const chrome = spawn(process.env.CHROME || "google-chrome", [
  "--headless=new", "--remote-debugging-port=0", "--no-first-run",
  "--user-data-dir=" + profile,
  ...(software ? [
    "--enable-unsafe-webgpu", "--use-angle=swiftshader", "--enable-unsafe-swiftshader",
    "--enable-features=Vulkan", "--use-vulkan=swiftshader",
  ] : []),
  `http://127.0.0.1:${server.address().port}/`,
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
  const result = await new Promise((resolve,reject) => {
    const timer = setTimeout(() => reject(new Error("WebGPU browser test timed out")),20_000);
    socket.onmessage = ({data}) => {
      const reply = JSON.parse(data);
      if (reply.id !== 1) return;
      clearTimeout(timer);
      const error = reply.error?.message || reply.result?.exceptionDetails?.exception?.description;
      if (error) reject(new Error(error));
      else resolve(reply.result.result.value);
    };
    socket.send(JSON.stringify({
      id:1, method:"Runtime.evaluate", params:{
        expression:"(async()=>{while (!window.run) await new Promise(r=>setTimeout(r,10));return window.run})()",
        awaitPromise:true, returnByValue:true,
      },
    }));
  });
  assert.deepEqual(result.present,result.expected,"browser canvas pixels differ from submitted texture");
  if (software) assert.ok(
    result.adapter.isFallbackAdapter && /swiftshader/i.test(result.adapter.architecture),
    "software mode did not actually use Chromium's SwiftShader WebGPU adapter",
  );
  console.log("WebGPU Chromium worker: odd-pitch RGBA upload, BGRA region copy, explicit readback, GPU canvas presentation and device loss verified.");
  console.log("Adapter (" + (software ? "SwiftShader requested" : "default browser selection") + "):", result.adapter);
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true});
}
