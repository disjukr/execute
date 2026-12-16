import { createGraphicsDevice } from "../../browser/graphics/contract.js";
import { createWebGL2Renderer } from "../../browser/graphics/webgl2-textures.js";

import { createFixedPipeline } from "../../browser/graphics/webgl2-fixed.js";

function equal(actual, expected, message) {
  if (JSON.stringify(actual) !== JSON.stringify(expected)) {
    throw new Error(message + ": " + JSON.stringify(actual) + " != " + JSON.stringify(expected));
  }
}
function throws(operation, code) {
  try { operation(); }
  catch (error) { equal(error.code, code, "expected graphics diagnostic"); return; }
  throw new Error("operation unexpectedly succeeded: " + code);
}

async function checkFixedTargets(batchFixedDraws) {
  const canvas=new OffscreenCanvas(3,3);
  const renderer=createWebGL2Renderer(canvas,{d3d9Fixture:true,batchFixedDraws,
    d3d9ViewportFixture:true,d3d9ScissorFixture:true,d3d9ColorWriteFixture:true,createFixedPipeline});
  const dev=createGraphicsDevice(renderer);
  try {
    const target=dev.createTexture2D({width:3,height:3,format:"rgba8unorm"});
    const fixed=(...args)=>dev.legacy9Fixed(target,...args);
    fixed(24,1,21,5|(2<<16));
    dev.legacy9Viewport(target,{x:0,y:0,width:5,height:2});
    dev.legacy9Clear(target,0x80ff0000);
    throws(()=>fixed(22,1,0,0),"invalid-input");
    fixed(24,0,0,0);
    throws(()=>dev.legacy9Viewport(target,{x:0,y:0,width:5,height:2}),"invalid-input");
    dev.legacy9Clear(target,0xff0000ff);
    dev.legacy9Blend(target,true,5,6,1);
    const vertices=Float32Array.of(-1,-1,0,1,0,0, -1,9,0,1,0,1, 9,-1,0,1,1,0);
    const gl=canvas.getContext("webgl2"),getError=gl.getError;
    const bufferData=gl.bufferData,usage=[];
    gl.bufferData=function(...args) { usage.push(args[2]); return bufferData.apply(this,args); };
    try {
      fixed(21,2,1,0,new Uint8Array(vertices.buffer));
      fixed(21,2,1,0x200,new Uint8Array(vertices.buffer));
      fixed(21,3,2,0x200,new Uint8Array(6));
      throws(()=>fixed(21,2,1,0x201,new Uint8Array(vertices.buffer)),"invalid-input");
      equal(usage,[gl.STATIC_DRAW,gl.DYNAMIC_DRAW,gl.DYNAMIC_DRAW],"vertex and index buffer usage");
      fixed(22,3,0,0);
    } finally { delete gl.bufferData; }
    const draw=new Uint32Array(452);
    draw.set([2,0,0x104,24,0,4,0,3,0,3,0,0,1]);
    draw.set([1,3,3,1,1,0,0,2,2,1,2,2,1],308);
    fixed(23,0,0,0,new Uint8Array(draw.buffer));
    const pixel=await dev.readTexture2D(target,{x:1,y:1,width:1,height:1});
    equal([...pixel],[128,0,127,255],"render-to-texture preserves alpha across a target switch");
    let checks=0;
    gl.getError=function() { ++checks; return getError.call(this); };
    try {
      const submit=()=>fixed(23,0,0,0,new Uint8Array(draw.buffer));
      for (let i=0;i<64;i++) {
        dev.legacy9Blend(target,!!(i&1),5,6,1);
        submit();
      }
      equal(checks,batchFixedDraws ? 1 : 64,"fixed draws check driver errors in bounded groups");
      if (batchFixedDraws) {
        submit();
        draw[9]=12;
        throws(submit,"invalid-input");
        draw[9]=3;
        equal(checks,1,"malformed geometry is rejected before any driver query");
        // Simulate a driver-side error in a draw group. Drain it before
        // buffer mutation, then allow recovery after the error is consumed.
        gl.enable(0xffffffff);
        throws(()=>fixed(25,2,1,0,new Uint8Array(4)),"backend-failure");
        equal(checks,2,"pending draw errors are visible before a buffer update");
        submit();
        const count=checks;
        await dev.readTexture2D(target,{x:1,y:1,width:1,height:1});
        equal(checks>count,true,"readback drains a partial draw group");
      }
    } finally { delete gl.getError; }
    // Mutate the same command buffer between draws. Every draw still runs,
    // only a changed matrix should be uploaded again inside a pass.
    // Cross a driver error check and a streamed vertex update.
    const calls={uniformMatrix4fv:0,drawArrays:0,vertexAttribPointer:0};
    for (const name of Object.keys(calls)) {
      const call=gl[name];
      gl[name]=function(...args) { ++calls[name]; return call.apply(this,args); };
    }
    const repeat=draw.slice(),bytes=new Uint8Array(repeat.buffer);
    repeat[316]=6; // D3DTA_CONSTANT
    repeat[325]=0xff1ac570;
    dev.legacy9Blend(target,false,5,6,1);
    try {
      for (let i=0;i<40;i++) {
        dev.legacy9Blend(target,i%2===0,2,1,1);
        dev.legacy9Scissor(target,{enabled:i%2===0,left:0,top:0,right:1,bottom:1});
        dev.legacy9ColorWrite(target,2,i%2===0?1:15);
        if (i===2) fixed(25,2,1,0,new Uint8Array(vertices.buffer));
        if (i===3) repeat[48]=0x3f800000;
        if (i===5) {
          repeat[22]=0xff112244;
          repeat[361]=0xffaabbcc;
        }
        fixed(23,0,0,0,bytes);
      }
      equal(calls.drawArrays,40,"all repeated fixed draws reach WebGL");
      equal(calls.uniformMatrix4fv,batchFixedDraws ? 6 : 160,"reuse unchanged matrices");
      equal(calls.vertexAttribPointer,batchFixedDraws ? 2 : 80,"reuse unchanged vertex layout");
    } finally { for (const name of Object.keys(calls)) delete gl[name]; }
    // State changes that don't call GL directly must still take effect.
    dev.legacy9Viewport(target,{x:0,y:0,width:1,height:1});
    repeat[325]=0xff8134eb;
    fixed(23,0,0,0,bytes);
    equal([...await dev.readTexture2D(target,{x:1,y:1,width:1,height:1})],
      [26,197,112,255],"first stage constant survives a factor and later stage change");
    equal([...await dev.readTexture2D(target,{x:0,y:0,width:1,height:1})],
      [129,52,235,255],"new viewport bounds a subsequent draw");
    dev.legacy9Viewport(target,{x:0,y:0,width:3,height:3});
    // Change the red channel inside a scissor, preserve that change
    // with the destination blend, then replace blue across the surface.
    const clip={left:0,top:0,right:1,bottom:1};
    repeat[325]=0xff224466;
    fixed(23,0,0,0,bytes);
    dev.legacy9Scissor(target,{enabled:true,...clip});
    dev.legacy9ColorWrite(target,2,1);
    repeat[325]=0xff99aacc;
    fixed(23,0,0,0,bytes);
    dev.legacy9Scissor(target,{enabled:false,...clip});
    dev.legacy9ColorWrite(target,2,15);
    dev.legacy9Blend(target,true,1,2,1);
    fixed(23,0,0,0,bytes);
    dev.legacy9Blend(target,false,1,2,1);
    dev.legacy9ColorWrite(target,2,4);
    fixed(23,0,0,0,bytes);
    dev.legacy9ColorWrite(target,2,15);
    equal([...await dev.readTexture2D(target,{x:0,y:0,width:2,height:1})],
      [153,68,204,255,34,68,204,255],"raster changes within a fixed pass");
    const ext=gl.getExtension("EXT_texture_filter_anisotropic");
    if (ext) {
      const bind=gl.bindSampler, observed=[];
      gl.bindSampler=function(unit,sampler) {
        if (!unit && sampler) observed.push(gl.getSamplerParameter(sampler,ext.TEXTURE_MAX_ANISOTROPY_EXT));
        return bind.call(this,unit,sampler);
      };
      const limit=Math.min(16,Math.floor(gl.getParameter(ext.MAX_TEXTURE_MAX_ANISOTROPY_EXT)));
      try {
        for (const [mag,min,degree] of [[2,3,1],[2,3,2],[3,2,65535],[2,2,65535]]) {
          repeat[311]=mag; repeat[312]=min; repeat[314]=degree;
          fixed(23,0,0,0,bytes);
        }
      } finally { delete gl.bindSampler; }
      equal(observed,[1,Math.min(2,limit),limit,1],"anisotropy uses the device limit and the selected filter");
    }
    // Position and diffuse use distinct buffers, offsets and strides.
    const split=new Uint32Array(476);
    split.set([2,0,0x44,0,0,4,0,3,0,3,0,0,1]);
    split.set([0,3,3,1,1,0,0,2,0,1,2,0,1],308);
    const colors=new Uint32Array([0,0xff00ff44,0,0xff00ff44,0,0xff00ff44]);
    fixed(21,4,1,0,new Uint8Array(colors.buffer));
    split.set([2,0,24,0,0,0,4,4,8],452);
    fixed(23,0,0,0,new Uint8Array(split.buffer));
    equal([...await dev.readTexture2D(target,{x:1,y:1,width:1,height:1})],[0,255,68,255],"separate diffuse stream");
    // Update the color in each vertex without replacing the allocation.
    const orange=new Uint8Array(Uint32Array.of(0xfffe7021).buffer);
    for (const offset of [4,12,20]) fixed(25,4,1,offset,orange);
    throws(()=>fixed(25,4,1,21,orange),"invalid-input");
    throws(()=>fixed(25,4,1,24,orange),"invalid-input");
    throws(()=>fixed(25,4,3,4,orange),"invalid-input");
    throws(()=>fixed(25,1,1,0,orange),"invalid-input");
    fixed(23,0,0,0,new Uint8Array(split.buffer));
    equal([...await dev.readTexture2D(target,{x:1,y:1,width:1,height:1})],[254,112,33,255],"partial vertex writes");
    // Indexed bounds must track GPU writes, including 16-bit offsets.
    split[1]=5;
    fixed(21,5,2,0,new Uint8Array(Uint16Array.of(0,1,2).buffer));
    fixed(23,0,0,0,new Uint8Array(split.buffer));
    fixed(25,5,2,2,new Uint8Array(Uint16Array.of(2).buffer));
    fixed(23,0,0,0,new Uint8Array(split.buffer));
    fixed(25,5,2,2,new Uint8Array(Uint16Array.of(4).buffer));
    throws(()=>fixed(23,0,0,0,new Uint8Array(split.buffer)),"invalid-input");
    fixed(25,5,2,2,new Uint8Array(Uint16Array.of(1).buffer));
    fixed(23,0,0,0,new Uint8Array(split.buffer));
    fixed(22,5,0,0);
    throws(()=>fixed(25,5,2,2,new Uint8Array(2)),"invalid-input");
    split[1]=0;
    split[459]=8;
    throws(()=>fixed(23,0,0,0,new Uint8Array(split.buffer)),"invalid-input");
    split[459]=4;
    fixed(22,4,0,0);
    throws(()=>fixed(23,0,0,0,new Uint8Array(split.buffer)),"invalid-input");
    // A red base with a green 2x2 level and a blue 1x1 level.
    // Large derivatives force sampling of the last supplied level.
    const mipDraw=draw.slice(),mipVertices=vertices.slice();
    mipVertices[11]=mipVertices[16]=64;
    mipDraw[0]=7; mipDraw[308]=6; mipDraw[313]=1;
    fixed(21,7,1,0,new Uint8Array(mipVertices.buffer));
    const levels=new Uint32Array(21);
    levels.fill(0xffff0000,0,16);
    levels.fill(0xff00ff00,16,20);
    levels[20]=0xff0000ff;
    for (const [n,color] of [[21,[0,0,255,255]],[20,[0,255,0,255]],[16,[255,0,0,255]]]) {
      fixed(21,6,21,4|(4<<16),new Uint8Array(levels.buffer,0,n*4));
      fixed(23,0,0,0,new Uint8Array(mipDraw.buffer));
      equal([...await dev.readTexture2D(target,{x:1,y:1,width:1,height:1})],color,"explicit D3D9 mip "+n);
    }
    throws(()=>fixed(21,6,21,4|(4<<16),new Uint8Array(76)),"invalid-input");
    fixed(22,6,0,0);
    fixed(22,7,0,0);
    if (canvas.getContext("webgl2").getExtension("WEBGL_compressed_texture_s3tc")) {
      const chain=new Uint8Array(24);
      for (let i=0;i<3;i++) chain.set([0xe0,0x07],8*i);
      fixed(21,3,0x31545844,4|(4<<16),chain);
      draw[308]=3;
      fixed(23,0,0,0,new Uint8Array(draw.buffer));
      const green=await dev.readTexture2D(target,{x:1,y:1,width:1,height:1});
      equal([...green],[0,255,0,255],"sample native DXT1 texture with complete mip chain");
      fixed(22,3,0,0);
      draw[308]=1;
    }
    fixed(22,1,0,0);
    throws(()=>fixed(23,0,0,0,new Uint8Array(draw.buffer)),"invalid-input");
    fixed(22,2,0,0);
    const before=dev.legacy9Clear(target,0xff234567);
    const pending=dev.snapshotTexture2D(target,before);
    const after=dev.legacy9Clear(target,0xffcdefab);
    const {bitmap,throughSerial}=await pending;
    bitmap.close();
    equal([throughSerial,dev.completedSerial],[before,before],"snapshot fence covers only older draws");
    let extra=0;
    const fence=gl.fenceSync;
    gl.fenceSync=function(...args) { extra++; return fence.apply(this,args); };
    try {
      await dev.waitForSerial(before);
      equal(extra,0,"no second fence for a completed frame");
      await dev.waitForSerial(after);
      equal(extra,1,"new work still requires a fence");
    } finally { delete gl.fenceSync; }
    const clear={flags:7,depth:1,stencil:0};
    const spare=dev.createTexture2D({width:3,height:3,format:"rgba8unorm"});
    const cleared=dev.legacy9Clear(target,0xff234567,clear);
    const swap=dev.legacy9Flip(target,spare,false);
    equal(dev.completedSerial,after,"a swap alone cannot signal the preceding clear");
    const frame=await dev.snapshotTexture2D(target,swap);
    frame.bitmap.close();
    equal(dev.completedSerial,cleared+1,"presentation fence covers the swap");
    const invalidate=gl.invalidateFramebuffer;
    let discarded=0;
    gl.invalidateFramebuffer=function(...args) {discarded++;return invalidate.apply(this,args);};
    try {
      const flipped=dev.legacy9Flip(target,spare,true);
      equal([dev.completedSerial,discarded],[flipped,0],"flip after presentation is CPU-only");
      dev.legacy9Clear(target,0xff000000,clear);
      dev.legacy9Clear(target,0xff000000,clear);
      equal(discarded,1,"discard once on next depth use");
    } finally { delete gl.invalidateFramebuffer; }
    dev.destroyTexture(spare);
  } finally { dev.dispose(); }
}

self.onmessage = async ({data: canvas}) => {
  try {
    await checkFixedTargets(false);
    await checkFixedTargets(true);
    let reads = 0, waits = 0, finishes = 0, blits = 0;
    const proto = WebGL2RenderingContext.prototype;
    for (const [name, count] of [
      ["readPixels", () => reads++],
      ["clientWaitSync", () => waits++],
      ["finish", () => finishes++],
      ["blitFramebuffer", () => blits++],
    ]) {
      const original = proto[name];
      proto[name] = function (...args) { count(); return original.apply(this, args); };
    }

    const colors = [[211,68,47,255], [36,170,74,255], [61,87,210,255], [228,193,48,255]];
    const renderer = createWebGL2Renderer(canvas);
    const device = createGraphicsDevice(renderer);
    const desc = (width, height) => ({width, height, format: "rgba8unorm"});
    const rect = (x, y, width, height) => ({x, y, width, height});
    const src = device.createTexture2D(desc(4, 3)), dst = device.createTexture2D(desc(2, 2));
    const raw = new Uint8Array(20).fill(0xaa);
    const staging = raw.subarray(3);
    staging.set(colors[0], 0);
    staging.set(colors[1], 4);
    staging.set(colors[2], 9);
    staging.set(colors[3], 13);
    const region = rect(1, 0, 2, 2);
    device.uploadTexture2D(src, region, {data: staging, bytesPerRow: 9});
    const alt = new Uint8Array(20).fill(0xbb);
    alt.set([9,16,23,37], 0);
    alt.set([38,44,51,67], 8);
    alt.set([72,81,93,106], 16);
    device.uploadTexture2D(src, rect(3, 0, 1, 3), {data: alt, bytesPerRow: 8});
    equal(Array.from(await device.readTexture2D(src, rect(3, 0, 1, 3))),
      [9,16,23,37,38,44,51,67,72,81,93,106], "whole-texel pitch and raw alpha");
    equal(Array.from(await device.readTexture2D(src, rect(0, 0, 1, 3))),
      Array(12).fill(0), "upload must not touch its adjacent column");

    throws(() => device.uploadTexture2D(src, region, {data: staging.subarray(1), bytesPerRow: 9}), "invalid-input");
    throws(() => device.uploadTexture2D(src, region, {data: staging, bytesPerRow: 7}), "invalid-input");
    throws(() => device.copyTexture2D(src, dst, region, {x: 1, y: 0}), "invalid-input");
    throws(() => device.copyTexture2D(src, src, region, {x: 0, y: 0}), "unsupported");
    throws(() => device.createTexture2D({width: 1, height: 1, format: "bgra8unorm"}), "unsupported");
    device.copyTexture2D(src, dst, region, {x: 0, y: 0});
    device.destroyTexture(src); // Ordered behind the copy, before the destination is presented.
    const recycled = device.createTexture2D(desc(1, 1));
    equal([recycled.slot, recycled.generation], [src.slot, src.generation + 1], "generation after reuse");
    throws(() => device.presentTexture2D(src), "invalid-resource");

    const statsBefore = {reads, waits, finishes, blits};
    const serial = device.presentTexture2D(dst);
    equal({reads, waits, finishes, blits}, {...statsBefore, blits: statsBefore.blits + 1},
      "present submits one GPU blit with no readback or wait");
    await device.waitForSerial(serial);
    equal(device.completedSerial, serial, "present serial completed by real fence");
    if (waits <= statsBefore.waits) throw new Error("no GPU fence was polled");
    equal(Array.from(await device.readTexture2D(dst, rect(0, 0, 2, 2))),
      colors.flat(), "GPU copy preserves odd-pitch source and top-left rows");

    const isolatedCanvas = new OffscreenCanvas(1, 1);
    const isolatedRenderer = createWebGL2Renderer(isolatedCanvas);
    const isolated = createGraphicsDevice(isolatedRenderer);
    throws(() => isolated.presentTexture2D(dst), "invalid-resource");
    const fresh = isolated.createTexture2D(desc(1, 1));
    const ext = isolatedCanvas.getContext("webgl2").getExtension("WEBGL_lose_context");
    if (!ext) throw new Error("WebGL loss extension is unavailable");
    ext.loseContext();
    const loss = await isolatedRenderer.lost;
    equal(loss.code, "device-lost", "explicit browser graphics reset");
    throws(() => isolated.presentTexture2D(fresh), "device-lost");
    isolated.dispose();

    const transient = createWebGL2Renderer(new OffscreenCanvas(1, 1));
    const waitFailure = transient.waitForIdle().then(() => "completed", (error) => error.code);
    transient.dispose();
    transient.dispose();
    equal(await waitFailure, "device-lost", "dispose cancels pending GPU fence");
    self.postMessage({colors, reads, waits, finishes, blits});
  } catch (error) {
    self.postMessage({error: error.stack ?? String(error)});
  }
};
