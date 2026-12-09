// Synthetic tests for admission/lifecycle only; these do not render pixels or
// measure a GPU. The separate browser fixture proves the private renderer.
import assert from "node:assert/strict";
import {test} from "node:test";
import {bindD3D9WindowedX8Admission} from "./d3d9-windowed-x8-admission.js";

const type={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:0,windowed:true};
const create={...type,backBufferWidth:0,backBufferHeight:0,backBufferCount:0,behaviorFlags:0x820,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,enableAutoDepthStencil:false,
  autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0};
const client={width:17,height:11};
const unavailable={status:"not-available"};

function fixture() {
  const owner={}, scope={owner,backend:"webgl2",generation:1,
    displayMode:{width:640,height:480,format:22,refreshRate:0},
    limits:{maxWidth:32,maxHeight:32,maxBytes:4096}};
  let active=owner, alive=true, count=0, finish;
  let observe=()=>new Promise(resolve=>{finish=resolve;});
  Object.assign(scope,{
    currentOwner:()=>active,
    isContextLive:()=>alive,
    observe:()=>{count++; return observe();},
  });
  const receipt={owner,kind:"windowed-x8-presentation",generation:1,width:11,height:7,
    backBufferFormat:22,storageFormat:"rgba8unorm",clear:"verified",present:"verified"};
  return {scope,receipt,owner,
    setOwner(value){active=value;},lose(){alive=false;},setObserver(value){observe=value;},
    seen(){return count;},complete(value=receipt){finish(value);}};
}

test("an exact owner observation, not a request, opens the windowed X8 profile",async()=>{
  const f=fixture(), gate=bindD3D9WindowedX8Admission(f.scope);
  assert.deepEqual(gate.checkType(type),unavailable);
  assert.deepEqual(gate.resolveCreate(create,client),unavailable);
  const pending=gate.verify();
  assert.equal(gate.verify(),pending);
  assert.equal(f.seen(),1);
  assert.deepEqual(gate.checkType(type),unavailable);
  f.scope.displayMode.format=21;
  f.scope.limits.maxWidth=1;
  f.complete();
  assert.equal(await pending,true);
  assert.deepEqual(gate.checkType(type),{status:"admitted",backBufferFormat:22});
  assert.deepEqual(gate.resolveCreate(create,client),{status:"admitted",generation:1,adapter:0,
    backBufferWidth:17,backBufferHeight:11,backBufferCount:1,backBufferFormat:22,
    storageFormat:"rgba8unorm",targetBytes:748});
  assert.deepEqual(gate.resolveCreate({...create,backBufferWidth:33},client),unavailable);
  assert.deepEqual(gate.resolveCreate({...create,presentationInterval:0x80000000},client),unavailable);
  assert.equal(await gate.verify(),true);
  assert.equal(f.seen(),1);
});

test("only a small correctly typed receipt from this session is accepted",async()=>{
  for (const patch of [{owner:{}},{kind:"generic-webgl2"},{generation:2},{generation:"1"},{width:33},
    {backBufferFormat:21},{storageFormat:"bgra8unorm"},{clear:true},{present:"submitted"}]) {
    const f=fixture(), gate=bindD3D9WindowedX8Admission(f.scope);
    const pending=gate.verify();
    f.complete({...f.receipt,...patch});
    assert.equal(await pending,false);
    assert.deepEqual(gate.checkType(type),unavailable);
    assert.equal(await gate.verify(),false);
    assert.equal(f.seen(),1);
  }
});

test("an equally numbered but different owner cannot reuse a successful decision",async()=>{
  const f=fixture(), old=bindD3D9WindowedX8Admission(f.scope);
  const oldProof=old.verify();
  f.complete();
  assert.equal(await oldProof,true);
  const next=fixture(), current=bindD3D9WindowedX8Admission(next.scope);
  f.setOwner(next.owner);
  assert.deepEqual(old.checkType(type),unavailable);
  assert.deepEqual(current.checkType(type),unavailable);
  const proof=current.verify();
  next.complete(f.receipt);
  assert.equal(await proof,false);
  assert.deepEqual(current.resolveCreate(create,client),unavailable);
  f.setOwner(f.owner);
  assert.equal(await old.verify(),false,"an old owner never comes back");
});

test("context loss both before notification and during observation invalidates admission",async()=>{
  const f=fixture(), ready=bindD3D9WindowedX8Admission(f.scope);
  const confirmed=ready.verify();
  f.complete();
  assert.equal(await confirmed,true);
  f.lose();
  assert.deepEqual(ready.resolveCreate(create,client),unavailable);
  assert.equal(await ready.verify(),false);
  assert.equal(f.seen(),1);

  const mid=fixture(), notYet=bindD3D9WindowedX8Admission(mid.scope);
  const neverAdmitted=notYet.verify();
  mid.lose();
  assert.deepEqual(notYet.checkType(type),unavailable);
  assert.equal(await neverAdmitted,false);
  mid.complete();
  await Promise.resolve();
  assert.deepEqual(notYet.checkType(type),unavailable);

  const canceled=fixture(), waiting=bindD3D9WindowedX8Admission(canceled.scope);
  const pending=waiting.verify();
  waiting.retire();
  assert.equal(await pending,false,"settles even before the observer replies");
  canceled.complete();
  await Promise.resolve();
  assert.deepEqual(waiting.checkType(type),unavailable);
  assert.equal(await waiting.verify(),false);
});

test("unsupported renderer, failed observation and unavailable owner don't fall back",async()=>{
  for (const backend of ["webgpu","unknown"]) {
    const f=fixture(), gate=bindD3D9WindowedX8Admission({...f.scope,backend});
    assert.equal(await gate.verify(),false);
    assert.deepEqual(gate.checkType(type),unavailable);
    assert.equal(f.seen(),0);
  }
  const f=fixture(), gate=bindD3D9WindowedX8Admission(f.scope);
  f.setObserver(()=>Promise.reject(new Error("no fenced image")));
  assert.equal(await gate.verify(),false);
  assert.equal(await gate.verify(),false);
  assert.equal(f.seen(),1);
  assert.deepEqual(gate.checkType(type),unavailable);

  const other=fixture(), reason=new Error("owner unavailable");
  const closed=bindD3D9WindowedX8Admission({...other.scope,currentOwner(){throw reason;}});
  assert.deepEqual(closed.resolveCreate(create,client),unavailable);
  assert.equal(await closed.verify(),false);
  assert.equal(other.seen(),0);
});
