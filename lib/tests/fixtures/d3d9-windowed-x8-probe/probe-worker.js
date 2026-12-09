import {createWebGL2Renderer} from "/graphics/webgl2-textures.js";
import {describeD3D9WindowedX8,resolveD3D9WindowedX8Create} from "/graphics/d3d9-windowed-x8.js";

const assert=(condition,message)=>{if(!condition) throw new Error(message);};
const assertRejects=async(fn,code)=>{
  try { await fn(); } catch (error) {
    assert(error.code===code,`expected ${code}, got ${error.code}: ${error.message}`);
    return;
  }
  throw new Error(`expected rejection: ${code}`);
};
const request={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:0,windowed:true,
  backBufferWidth:0,backBufferHeight:0,backBufferCount:0,behaviorFlags:0x820,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,
  enableAutoDepthStencil:false,autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0};
const clientArea={width:11,height:7};
const opts={d3d9Fixture:true,d3d9WindowedX8Probe:true};
const counted={glReads:0};
const original=WebGL2RenderingContext.prototype.readPixels;
WebGL2RenderingContext.prototype.readPixels=function(...args){
  counted.glReads++; return original.apply(this,args);
};

async function verifyFencedPixels(renderer,generation) {
  const result=await renderer.probeD3D9WindowedX8();
  const {bitmap,width,height,backBufferFormat,storageFormat}=result;
  try {
    assert(bitmap.width===width && bitmap.height===height &&
      width===clientArea.width && height===clientArea.height,"probe produced the wrong image size");
    const output=new OffscreenCanvas(width,height);
    const sink=output.getContext("2d",{willReadFrequently:true});
    sink.drawImage(bitmap,0,0);
    const rgba=Array.from(sink.getImageData(5,3,1,1).data);
    assert(rgba.join(",")==="92,57,162,255",`actual opaque X8 pixel: ${rgba}`);
    const descriptor=describeD3D9WindowedX8({
      backend:renderer.backend,generation,displayMode:{...clientArea,format:22,refreshRate:0},
      limits:{maxWidth:32,maxHeight:32,maxBytes:4096},
      probe:{generation,width,height,backBufferFormat,storageFormat,clear:"verified",present:"verified"},
    });
    assert(descriptor?.generation===generation,"expected verified X8 descriptor");
    const admission=resolveD3D9WindowedX8Create(descriptor,generation,request,clientArea);
    assert(admission.status==="admitted" && admission.backBufferWidth===width &&
      admission.backBufferHeight===height && admission.backBufferCount===1 &&
      admission.backBufferFormat===22,"expected measured windowed X8 admission");
    return {descriptor,rgba};
  } finally { bitmap.close(); }
}

try {
  const stock=createWebGL2Renderer(new OffscreenCanvas(11,7));
  const legacy=createWebGL2Renderer(new OffscreenCanvas(11,7),{d3d9Fixture:true});
  const missing=createWebGL2Renderer(new OffscreenCanvas(11,7),{d3d9WindowedX8Probe:true});
  try {
    assert(!stock.probeD3D9WindowedX8 && !legacy.probeD3D9WindowedX8 && !missing.probeD3D9WindowedX8,
      "stock, non-opted legacy and missing legacy profiles must not expose the probe");
  } finally { stock.dispose(); legacy.dispose(); missing.dispose(); }
  const noWebGL=new OffscreenCanvas(11,7);
  assert(!!noWebGL.getContext("2d"),"expected 2D-only control canvas");
  await assertRejects(()=>createWebGL2Renderer(noWebGL,opts),"unsupported");

  const canvas=new OffscreenCanvas(11,7);
  const first=createWebGL2Renderer(canvas,opts);
  const held=first.createTexture2D({width:1,height:1,format:"rgba8unorm"});
  try { await assertRejects(()=>first.probeD3D9WindowedX8(),"unsupported"); }
  finally { first.destroyTexture(held); }
  const {descriptor,rgba}=await verifyFencedPixels(first,1);
  const pending=first.probeD3D9WindowedX8();
  await assertRejects(()=>first.probeD3D9WindowedX8(),"unsupported");
  // Do not consume renderer.lost before asking again. The synchronous
  // liveness check must work even before a client sees a loss notification.
  const extension=canvas.getContext("webgl2").getExtension("WEBGL_lose_context");
  assert(!!extension,"test requires genuine WebGL2 context loss");
  extension.loseContext();
  assert(canvas.getContext("webgl2").isContextLost(),"context must be genuinely lost");
  await assertRejects(()=>first.probeD3D9WindowedX8(),"device-lost");
  await assertRejects(()=>pending,"device-lost");
  first.dispose();

  const second=createWebGL2Renderer(new OffscreenCanvas(11,7),opts);
  try {
    assert(resolveD3D9WindowedX8Create(descriptor,2,request,clientArea).status==="not-available",
      "old generation cannot transfer its proof");
    const secondProof=await verifyFencedPixels(second,2);
    assert(secondProof.rgba.join(",")===rgba.join(","),"fresh generation needs a new real measurement");
  } finally { second.dispose(); }
  assert(counted.glReads===0,"presentation must not read back WebGL pixels");
  postMessage({rgba,positiveGenerations:[1,2],stockProbe:false,nonOptedProbe:false,missingProfileProbe:false,
    noWebGLFallback:false,liveResourcesRejected:true,inFlightRejected:true,earlyAndPendingLossRejected:true,
    staleGenerationRejected:true,glReadbacks:counted.glReads});
} catch (error) {
  postMessage({error:error.stack??String(error)});
}
