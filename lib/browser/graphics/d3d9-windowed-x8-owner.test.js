// Pure coordinator checks with simulated measurements: no WebGL or GPU claim.
import assert from "node:assert/strict";
import {test} from "node:test";
import {managePrivateD3D9X8Probes} from "./d3d9-windowed-x8-owner.js";

const options={displayMode:{width:11,height:7,format:22,refreshRate:0},
  limits:{maxWidth:32,maxHeight:32,maxBytes:4096}};
const type={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:0,windowed:true};
const create={...type,backBufferWidth:0,backBufferHeight:0,backBufferCount:0,behaviorFlags:0x820,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,enableAutoDepthStencil:false,
  autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0};
const sample={width:11,height:7,backBufferFormat:22,storageFormat:"rgba8unorm",rgba:[92,57,162,255]};

function fakeProbe() {
  let complete,lose,active=true,calls=0,closed=0;
  const lost=new Promise(resolve=>{lose=resolve;});
  return {
    lost,live:()=>active,
    dispose(){closed++; active=false;},
    sample(){calls++; return new Promise(resolve=>{complete=resolve;});},
    shut(){active=false;},
    notifyLoss(){lose();},
    emit(value){complete(value);},
    counts(){return {calls,closed};},
  };
}

test("one observed X8 sample is stamped by its exact current owner",async()=>{
  const probe=fakeProbe(), manager=managePrivateD3D9X8Probes(()=>probe);
  const session=manager.open(options);
  assert.equal(manager.open(options),null);
  assert.deepEqual(session.checkType(type),{status:"not-available"});
  const first=session.verify(), second=session.verify();
  assert.deepEqual(probe.counts(),{calls:1,closed:0});
  probe.emit(sample);
  const result=await first;
  assert.equal(await second,result);
  assert.deepEqual(result,{generation:1,rgba:[92,57,162,255]});
  assert.ok(Object.isFrozen(result) && Object.isFrozen(result.rgba));
  assert.equal(session.resolveCreate(create,{width:11,height:7}).backBufferFormat,22);
  session.close();
  session.close();
  assert.deepEqual(probe.counts(),{calls:1,closed:1});
  assert.equal(await session.verify(),null);
});

test("wrong or absent physical sample cannot advertise the X8 profile",async()=>{
  for (const value of [null,{...sample,width:32},{...sample,backBufferFormat:21},
    {...sample,storageFormat:"bgra8unorm"},{...sample,rgba:[92,57,162,0]},
    {...sample,rgba:[91,57,162,255]},{...sample,rgba:[92,57,162]}]) {
    const probe=fakeProbe(), manager=managePrivateD3D9X8Probes(()=>probe);
    const session=manager.open(options), result=session.verify();
    probe.emit(value);
    assert.equal(await result,null);
    assert.equal(await session.verify(),null);
    assert.deepEqual(session.checkType(type),{status:"not-available"});
    assert.deepEqual(probe.counts(),{calls:1,closed:0});
    session.close();
  }
});

test("before-notice loss rejects pending proof; a late result cannot enter the replacement",async()=>{
  const first=fakeProbe(), next=fakeProbe(), list=[first,next];
  const manager=managePrivateD3D9X8Probes(()=>list.shift());
  const original=manager.open(options), waiting=original.verify();
  first.shut();
  assert.deepEqual(original.checkType(type),{status:"not-available"});
  assert.equal(await waiting,null);
  first.notifyLoss();
  await first.lost;
  const replacement=manager.open(options);
  assert.equal(replacement.generation,2);
  assert.deepEqual(replacement.checkType(type),{status:"not-available"});
  first.emit(sample);
  await Promise.resolve();
  assert.deepEqual(replacement.checkType(type),{status:"not-available"});
  const fresh=replacement.verify();
  next.emit(sample);
  assert.deepEqual(await fresh,{generation:2,rgba:[92,57,162,255]});
  original.close();
  assert.deepEqual(next.counts(),{calls:1,closed:0});
  replacement.close();
});

test("unsupported opening stays unavailable without another backend",()=>{
  let tries=0;
  const manager=managePrivateD3D9X8Probes(()=>{tries++; throw new Error("no WebGL2");});
  assert.equal(manager.open(options),null);
  assert.equal(tries,1);
});

test("a reentrant open or incomplete private probe can't bind a second owner",()=>{
  let closes=0, nested;
  const manager=managePrivateD3D9X8Probes(()=>{
    nested=manager.open(options);
    return {live:()=>true,dispose(){closes++;}};
  });
  assert.equal(manager.open(options),null);
  assert.equal(nested,null);
  assert.equal(closes,1);
});
