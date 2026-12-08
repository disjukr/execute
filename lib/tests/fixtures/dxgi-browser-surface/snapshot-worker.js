import {attachGraphicsWorkerEndpoint} from "./renderer-endpoint.js";
import {createWebGpuBackend} from "./webgpu.js";

const flags=new URL(self.location.href).searchParams;
let gpuReadCopies=0,gpuMapReads=0;

// Test instrumentation scoped to this renderer Worker; test assertions use
// a distinct main-thread 2D canvas. Prohibit accidental GPU→CPU snapshots.
for (const [proto,name] of [
  [GPUBuffer.prototype,"mapAsync"],
  [OffscreenCanvasRenderingContext2D.prototype,"getImageData"],
  [GPUCommandEncoder.prototype,"copyTextureToBuffer"],
]) {
  const original=proto[name];
  proto[name]=function(...args) {
    if (!flags.has("readback") || name==="getImageData")
      throw Error("Unexpected CPU bitmap readback: "+name);
    if (name==="mapAsync") ++gpuMapReads;
    else ++gpuReadCopies;
    return original.apply(this,args);
  };
}
let copies=0, bitmapTransfers=0;
const copy=GPUCommandEncoder.prototype.copyTextureToTexture;
GPUCommandEncoder.prototype.copyTextureToTexture=function(...args) {
  ++copies;
  return copy.apply(this,args);
};
const transfer=OffscreenCanvas.prototype.transferToImageBitmap;
OffscreenCanvas.prototype.transferToImageBitmap=function(...args) {
  ++bitmapTransfers;
  return transfer.apply(this,args);
};
let liveBackend;
self.addEventListener("message",event=>{
  if (event.data?.fixture==="device-destroy") {
    event.stopImmediatePropagation();
    liveBackend?.dispose();
  }
});
const installStages=flags.has("stages")
  ? (await import("./shader-module-fixture.js")).installShaderModuleFixture(self) : undefined;
// Deterministic fixture-only race gate. Stop exactly one already compiled
// triangle before endpoint generation checks, never a production queue.
let pauseTriangle;
if (flags.has("draw")) self.addEventListener("message",event=>{
  if (event.data?.fixture!=="pause-triangle" || !(event.data.port instanceof MessagePort)) return;
  event.stopImmediatePropagation();
  const port=event.data.port;
  if (pauseTriangle) { port.postMessage("occupied"); port.close(); return; }
  pauseTriangle=port;
  port.postMessage("armed");
});
const fixtureGpuDevices=new WeakMap();
attachGraphicsWorkerEndpoint(self,{
  ...(flags.has("draw") && installStages ? {async prepareFixtureTriangle(...args) {
    const barrier=pauseTriangle;
    pauseTriangle=undefined;
    try {
      const pipeline=await installStages.prepareTriangle(...args);
      if (barrier) {
        await new Promise(resolve=>{
          barrier.onmessage=resolve;
          barrier.postMessage("compiled");
        });
      }
      return pipeline;
    } finally { barrier?.close(); }
  }} : {}),
  ...(installStages ? {didCreateDevice(backend,token) {
    installStages(fixtureGpuDevices.get(backend),token);
  }} : {}),
  async createBackend({canvas,canvasFormat}) {
    const vertexBufferProbe=flags.has("vertex")
      ? (await import("./vertex-buffer-probe.js")).probeImmutableVertexBuffer : undefined;
    const clearEnabled=flags.has("rtv");
    let actualDevice;
    // In this fixture only, observe the exact GPUDevice requested by the
    // normal WebGPU backend. Neither a second renderer nor a second device.
    const gpu=installStages ? {async requestAdapter(options) {
      const adapter=await navigator.gpu?.requestAdapter(options);
      return adapter && {info:adapter.info,async requestDevice() {
        actualDevice=await adapter.requestDevice();
        return actualDevice;
      }};
    }} : undefined;
    const backend=await createWebGpuBackend({canvas,canvasFormat,renderTargetClear:clearEnabled,vertexBufferProbe,gpu,fixtureTriangle:flags.has("draw")});
    if (installStages) fixtureGpuDevices.set(backend,actualDevice);
    if (clearEnabled) {
      let passes=0;
      const beginPass=GPUCommandEncoder.prototype.beginRenderPass;
      GPUCommandEncoder.prototype.beginRenderPass=function(desc) {
        if (desc.colorAttachments.length===1 && desc.colorAttachments[0].loadOp==="clear") ++passes;
        return beginPass.call(this,desc);
      };
      const clear=backend.clearTexture2D;
      backend.clearTexture2D=(...args)=>{
        const before=passes;
        clear(...args);
        if (passes!==before+1) throw Error("Clear did not submit a real GPU render pass");
      };
    }
    liveBackend=backend;
    if (flags.has("readback")) {
      const read=backend.readTexture2D;
      backend.readTexture2D=async (...args)=>{
        const oldCopies=gpuReadCopies,oldMaps=gpuMapReads;
        const result=await read(...args);
        if (gpuReadCopies!==oldCopies+1 || gpuMapReads!==oldMaps+1)
          throw Error("Staging Map did not use a real GPU-copy and asynchronous GPUBuffer map");
        return result;
      };
    }
    const snapshot=backend.snapshotTexture2D;
    backend.snapshotTexture2D=async (resource,alphaMode)=>{
      const beforeCopies=copies,beforeTransfers=bitmapTransfers;
      const pending=snapshot(resource,alphaMode);
      const usesGpuCopy=copies===beforeCopies+1 && bitmapTransfers===beforeTransfers+1;
      const image=await pending;
      if (!usesGpuCopy) {
        image.close();
        throw Error("Snapshot did not submit a same-device GPU texture copy and bitmap transfer");
      }
      return image;
    };
    if (vertexBufferProbe) {
      const probe=backend.probeVertexBuffer;
      backend.probeVertexBuffer=async resource=>{
        const beforeCopies=copies,beforeTransfers=bitmapTransfers;
        const image=await probe(resource);
        if (copies!==beforeCopies+1 || bitmapTransfers!==beforeTransfers+1) {
          image.close();
          throw Error("Vertex-buffer probe skipped same-device GPU snapshot transfer");
        }
        return image;
      };
    }
    return backend;
  },
});

// The optional module fixture loads asynchronously. A test page should
// not post setup/hello until both registered message handlers exist.
if (installStages) self.postMessage({stageFixtureReady:true});
