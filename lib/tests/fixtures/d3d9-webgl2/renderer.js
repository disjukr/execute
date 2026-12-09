import {attachGraphicsWorkerEndpoint} from "/graphics/renderer-endpoint.js";
import {createWebGL2Renderer} from "/graphics/webgl2-textures.js";

let canvas;
const counts={draws:0,reads:0,retainedUploads:0,indexDraws:0,indexUploads:0,index32Draws:0};
const stripCalls=[];
let holdLoss=false, pendingLoss;
const postPacket=self.postMessage;
self.postMessage=function(packet,...args) {
  // The GL context is genuinely lost. Delay only the notification to make
  // the renderer-before-client liveness window deterministic in this test.
  if (holdLoss && packet?.type==="device-lost") {
    pendingLoss=()=>postPacket.call(this,packet,...args);
    return;
  }
  return postPacket.call(this,packet,...args);
};
const glProto=WebGL2RenderingContext.prototype;
const draw=glProto.drawArrays;
glProto.drawArrays=function(...args) { ++counts.draws; return draw.apply(this,args); };
const upload=glProto.bufferData;
glProto.bufferData=function(...args) {
  if (args[0]===this.ARRAY_BUFFER && args[2]===this.STATIC_DRAW) ++counts.retainedUploads;
  if (args[0]===this.ELEMENT_ARRAY_BUFFER && args[2]===this.STATIC_DRAW) ++counts.indexUploads;
  return upload.apply(this,args);
};
const indexed=glProto.drawElements;
glProto.drawElements=function(...args) {
  ++counts.indexDraws;
  if (args[2]===this.UNSIGNED_INT) ++counts.index32Draws;
  if (args[0]===this.TRIANGLE_STRIP) stripCalls.push({
    elements:args[1],width:args[2]===this.UNSIGNED_INT ? 4 : 2,offset:args[3],
  });
  return indexed.apply(this,args);
};
glProto.readPixels=()=>{++counts.reads;throw Error("Rendering must not call GL readPixels");};
self.addEventListener("message",event=>{
  if (event.data?.fixture!=="lose-webgl" && event.data?.fixture!=="webgl-counts" &&
      event.data?.fixture!=="webgl-strip-calls" && event.data?.fixture!=="lose-webgl-before-notice" &&
      event.data?.fixture!=="release-webgl-notice") return;
  event.stopImmediatePropagation();
  const port=event.data.port;
  if (event.data.fixture==="webgl-counts") port.postMessage({...counts});
  else if (event.data.fixture==="webgl-strip-calls") port.postMessage({stripCalls});
  else if (event.data.fixture==="release-webgl-notice") {
    holdLoss=false;
    if (!pendingLoss) port.postMessage({error:"Missing held renderer loss notification"});
    else { pendingLoss(); pendingLoss=undefined; port.postMessage({ok:true}); }
  } else {
    const gl=canvas?.getContext("webgl2"),extension=gl?.getExtension("WEBGL_lose_context");
    if (!extension) port.postMessage({error:"Actual WebGL context loss extension unavailable"});
    else if (event.data.fixture==="lose-webgl-before-notice") {
      holdLoss=true;
      extension.loseContext();
      port.postMessage({contextLost:gl.isContextLost()});
    } else { extension.loseContext(); port.postMessage({ok:true}); }
  }
  port.close();
});
attachGraphicsWorkerEndpoint(self,{
  createBackend({backend,canvas:target}) {
    if (backend!=="webgl2") throw Error("Private D3D9 only supports its WebGL2 renderer");
    canvas=target;
    return createWebGL2Renderer(canvas,{d3d9Fixture:true,
      d3d9Index32Fixture:new URL(self.location.href).searchParams.has("index32"),
      d3d9IndexStripFixture:new URL(self.location.href).searchParams.has("strip"),
      d3d9ScissorFixture:new URL(self.location.href).searchParams.has("scissor"),
      d3d9ViewportFixture:new URL(self.location.href).searchParams.has("viewport"),
      d3d9ColorWriteFixture:new URL(self.location.href).searchParams.has("color-write")});
  },
});
