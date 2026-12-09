// Unit controls never synthesize a successful clear, presentation or proof.
import assert from "node:assert/strict";
import {test} from "node:test";
import {createWebGL2Renderer} from "../../../browser/graphics/webgl2-textures.js";

let allocations=0;
class ProbeCanvas extends EventTarget {
  constructor(width,height,enabled=true) { super(); Object.assign(this,{width,height,enabled}); }
  transferToImageBitmap() { assert.fail("negative controls must not publish an image"); }
  getContext(renderer) {
    assert.equal(renderer,"webgl2","WebGL2 probe cannot try another backend");
    if (!this.enabled) return null;
    return {
      createFramebuffer:()=>({}), deleteFramebuffer(){},
      getParameter:()=>1024, isContextLost:()=>false,
      createTexture(){ allocations++; assert.fail("negative controls must not allocate"); },
    };
  }
}
globalThis.OffscreenCanvas=ProbeCanvas;
const both={d3d9Fixture:true,d3d9WindowedX8Probe:true};
test("the probe is absent without both opt-ins and a genuine offscreen canvas",()=>{
  for (const options of [{},{d3d9Fixture:true},{d3d9WindowedX8Probe:true},both]) {
    const canvas=options===both ? new EventTarget() : new ProbeCanvas(11,7);
    if (options===both) Object.assign(canvas,{
      getContext:ProbeCanvas.prototype.getContext,enabled:true,transferToImageBitmap(){},
    });
    const renderer=createWebGL2Renderer(canvas,options);
    try { assert.equal(renderer.probeD3D9WindowedX8,undefined); }
    finally { renderer.dispose(); }
  }
  assert.throws(()=>createWebGL2Renderer(new ProbeCanvas(11,7,false),both),{code:"unsupported"});
  assert.equal(allocations,0);
});

test("oversize or lost private renderers never allocate or publish",async()=>{
  const renderer=createWebGL2Renderer(new ProbeCanvas(33,7),both);
  try { await assert.rejects(renderer.probeD3D9WindowedX8,{code:"unsupported"}); }
  finally { renderer.dispose(); }
  await assert.rejects(renderer.probeD3D9WindowedX8,{code:"device-lost"});
  assert.equal(allocations,0);
});
