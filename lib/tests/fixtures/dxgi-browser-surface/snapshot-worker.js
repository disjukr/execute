import {attachGraphicsWorkerEndpoint} from "./renderer-endpoint.js";
import {createWebGpuBackend} from "./webgpu.js";

// Test instrumentation scoped to this renderer Worker; test assertions use
// a distinct main-thread 2D canvas. Prohibit accidental GPU→CPU snapshots.
for (const [proto,name] of [
  [GPUBuffer.prototype,"mapAsync"],
  [OffscreenCanvasRenderingContext2D.prototype,"getImageData"],
  [GPUCommandEncoder.prototype,"copyTextureToBuffer"],
]) {
  proto[name]=()=>{throw Error("Unexpected CPU bitmap readback: "+name);};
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
attachGraphicsWorkerEndpoint(self,{
  async createBackend({canvas,canvasFormat}) {
    const vertexBufferProbe=new URL(self.location.href).searchParams.has("vertex")
      ? (await import("./vertex-buffer-probe.js")).probeImmutableVertexBuffer : undefined;
    const clearEnabled=new URL(self.location.href).searchParams.has("rtv");
    const backend=await createWebGpuBackend({canvas,canvasFormat,renderTargetClear:clearEnabled,vertexBufferProbe});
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
    const snapshot=backend.snapshotTexture2D;
    backend.snapshotTexture2D=async resource=>{
      const beforeCopies=copies,beforeTransfers=bitmapTransfers;
      const pending=snapshot(resource);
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
