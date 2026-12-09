// Pure lifecycle controls. The simulated allocations do not represent GPU
// textures, a running Windows app, or successful browser rendering.
import assert from "node:assert/strict";
import {test} from "node:test";
import {reservePrivateD3D9WindowedX8Target} from "./d3d9-windowed-x8-target-reservation.js";
import {describeD3D9WindowedX8,resolveD3D9WindowedX8Create} from "./d3d9-windowed-x8.js";

const request={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:0,windowed:true,
  backBufferWidth:0,backBufferHeight:0,backBufferCount:0,behaviorFlags:0x820,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,enableAutoDepthStencil:false,
  autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0};
const profile=describeD3D9WindowedX8({generation:1,backend:"webgl2",
  displayMode:{width:640,height:480,format:22,refreshRate:0},limits:{maxWidth:32,maxHeight:32,maxBytes:4096},
  probe:{generation:1,width:11,height:7,backBufferFormat:22,storageFormat:"rgba8unorm",clear:"verified",present:"verified"}});

function fixture() {
  const owner={identity:{},hwnd:1,pid:2,tid:3}, allocations=[], releases=[];
  let surface={...owner,width:11,height:7,resizeEpoch:0};
  let live=true, current;
  const renderer={generation:1,isContextLive:()=>live,
    resolveCreate:(input,area)=>resolveD3D9WindowedX8Create(profile,1,input,area),
    createTexture2D(description) {
      return new Promise((finish,reject)=>allocations.push({description,finish,reject}));
    },
    destroyTexture:texture=>releases.push(texture),
  };
  current=renderer;
  const reservation=reservePrivateD3D9WindowedX8Target({renderer,owner,
    currentRenderer:()=>current,currentSurface:()=>surface});
  return {reservation,renderer,allocations,releases,
    lose(){live=false;},replaceRenderer(){current={...renderer};},replaceSurface(){surface={...surface,identity:{}};},
    disappear(){surface=null;},resize(width,height){surface={...surface,width,height,resizeEpoch:surface.resizeEpoch+1};},
    finish(texture={},index=allocations.length-1){allocations[index].finish(texture);return texture;},
  };
}

test("one transactional OPEN commits a target from the measured renderer once",async()=>{
  const f=fixture(), {reservation,allocations,releases}=f;
  const opening=reservation.open(request);
  assert.deepEqual(await reservation.open(request),{status:"busy"});
  assert.deepEqual(allocations.map(a=>a.description),[{width:11,height:7,format:"rgba8unorm",renderTarget:true}]);
  const texture=f.finish(), opened=await opening;
  assert.equal(opened.status,"opened");
  assert.equal(reservation.textureFor(opened.lease),texture);
  assert.equal(reservation.textureFor({...opened.lease}),null);
  assert.deepEqual([opened.width,opened.height],[11,7]);
  f.resize(19,13);
  assert.equal(reservation.textureFor(opened.lease),texture,"a post-OPEN resize is a separate Present concern");
  assert.equal(reservation.close({}),false);
  assert.equal(reservation.close(opened.lease),true);
  assert.equal(reservation.close(opened.lease),false);
  assert.equal(reservation.textureFor(opened.lease),null);
  assert.deepEqual(releases,[texture]);
});

test("empty extent, wrong owner, different renderer or unsupported profile cannot allocate",async()=>{
  for (const setup of [f=>f.resize(0,7),f=>f.replaceSurface(),f=>f.replaceRenderer(),f=>f.lose()]) {
    const f=fixture(); setup(f);
    assert.deepEqual(await f.reservation.open(request),{status:"stale"});
    assert.equal(f.allocations.length,0);
  }
  const f=fixture();
  assert.deepEqual(await f.reservation.open({...request,presentationInterval:0x80000000}),
    {status:"not-available"});
  assert.deepEqual(await f.reservation.open({...request,backBufferWidth:-1}),{status:"invalid-call"});
  assert.equal(f.allocations.length,0);
});

test("a geometry change during negotiation prevents allocation",async()=>{
  const f=fixture(), original=f.renderer.resolveCreate;
  f.renderer.resolveCreate=(...args)=>{
    f.resize(19,13);
    return original(...args);
  };
  assert.deepEqual(await f.reservation.open(request),{status:"stale"});
  assert.deepEqual(f.allocations,[]);
  assert.deepEqual(f.releases,[]);
});

test("resize and same-size resize-ABA invalidate the captured OPEN",async()=>{
  for (const restore of [false,true]) {
    const {reservation,...f}=fixture(), opening=reservation.open(request);
    f.resize(19,13);
    if (restore) f.resize(11,7);
    const texture=f.finish();
    assert.deepEqual(await opening,{status:"stale"});
    assert.deepEqual(f.releases,[texture]);
    const retry=reservation.open(request);
    const fresh=f.finish(), opened=await retry;
    assert.equal(reservation.textureFor(opened.lease),fresh);
    reservation.retire();
    assert.deepEqual(f.releases,[texture,fresh]);
  }
});

test("retaining the same numeric generation, losing the context or losing the surface can't adopt a late handle",async()=>{
  for (const change of [f=>f.replaceRenderer(),f=>f.lose(),f=>f.replaceSurface(),f=>f.disappear()]) {
    const {reservation,...f}=fixture(), opening=reservation.open(request);
    change(f);
    const texture=f.finish();
    assert.deepEqual(await opening,{status:"stale"});
    reservation.retire();
    assert.deepEqual(f.releases,[texture]);
  }
});

test("explicit retirement settles a pending call before allocation returns and disposes exactly once",async()=>{
  const {reservation,...f}=fixture(), opening=reservation.open(request);
  reservation.retire();
  assert.deepEqual(await opening,{status:"stale"});
  assert.deepEqual(f.releases,[]);
  const texture=f.finish();
  await Promise.resolve();
  reservation.retire();
  assert.deepEqual(f.releases,[texture]);
  assert.deepEqual(await reservation.open(request),{status:"stale"});
});

test("failure to allocate publishes nothing but does not leave OPEN busy",async()=>{
  const {reservation,...f}=fixture(), opening=reservation.open(request);
  f.allocations[0].reject(new Error("couldn't allocate an owned target"));
  assert.deepEqual(await opening,{status:"backend-failure"});
  const retry=reservation.open(request);
  f.finish();
  const result=await retry;
  assert.equal(result.status,"opened");
  reservation.close(result.lease);
  assert.equal(f.releases.length,1);
});
