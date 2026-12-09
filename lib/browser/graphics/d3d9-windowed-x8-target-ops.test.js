// Controlled private lifetime checks. They produce no simulated proof image;
// only the genuine browser fixture can validate a fenced X8 bitmap.
import assert from "node:assert/strict";
import {test} from "node:test";
import {bindMeasuredX8TargetOps} from "./d3d9-windowed-x8-target-ops.js";
import {managePrivateD3D9X8Probes} from "./d3d9-windowed-x8-owner.js";
import {createGraphicsDevice} from "./contract.js";

const desc={width:11,height:7,format:"rgba8unorm",renderTarget:true};
const limits={maxWidth:32,maxHeight:32,maxBytes:4096};
function setup(generation=1) {
  let alive=true,sequence=0,finishSnapshot;
  const events=[];
  const device={
    createTexture2D(shape){const handle={};events.push({op:"create",shape,handle});return handle;},
    destroyTexture(handle){events.push({op:"destroy",handle});},
    legacy9Clear(handle,color){events.push({op:"clear",handle,color});return ++sequence;},
    snapshotTexture2D(handle,serial){
      events.push({op:"snapshot",handle,serial});
      return new Promise(resolve=>{finishSnapshot=resolve;});
    },
  };
  return {events,device,
    ...bindMeasuredX8TargetOps({generation,limits,ownerLive:()=>alive,device,
      admission:{resolveCreate:()=>({status:"admitted",generation})}}),
    lose(){alive=false;},reply(value){finishSnapshot(value);},
  };
}

test("private operations never expose raw handles and reject another owner's texture",()=>{
  const a=setup(),b=setup();
  const opaque=a.operations.createTexture2D(desc), raw=a.events[0].handle;
  assert.equal(a.operations.generation,1);
  assert.notEqual(opaque,raw);
  assert.throws(()=>b.operations.clear(opaque,0),{code:"invalid-resource"});
  assert.throws(()=>a.operations.clear({...opaque},0),{code:"invalid-resource"});
  assert.throws(()=>a.operations.createTexture2D(desc),{code:"unsupported"});
  assert.deepEqual(b.events,[]);
  assert.equal(a.operations.clear(opaque,0xff112233),1);
  a.operations.destroyTexture(opaque);
  a.retire();
  assert.deepEqual(a.events,[
    {op:"create",shape:{width:11,height:7,format:"rgba8unorm"},handle:raw},{op:"clear",handle:raw,color:0xff112233},{op:"destroy",handle:raw},
  ]);
});

test("dimensions, format and byte budget are checked before allocating a texture",()=>{
  const a=setup();
  for (const change of [{width:0},{height:-1},{format:"bgra8unorm"},{renderTarget:false}])
    assert.throws(()=>a.operations.createTexture2D({...desc,...change}),{code:"invalid-input"});
  assert.throws(()=>a.operations.createTexture2D({...desc,width:33}),{code:"unsupported"});
  assert.deepEqual(a.events,[]);
});

test("snapshot requires the current clear serial and cannot fabricate a bitmap",async()=>{
  const a=setup();
  const target=a.operations.createTexture2D(desc);
  assert.throws(()=>a.operations.snapshotTexture2D(target,1),{code:"invalid-input"});
  const first=a.operations.clear(target,0);
  const latest=a.operations.clear(target,0xff010203);
  assert.throws(()=>a.operations.snapshotTexture2D(target,first),{code:"invalid-input"});
  const pending=a.operations.snapshotTexture2D(target,latest);
  assert.throws(()=>a.operations.clear(target,0),{code:"unsupported"});
  assert.throws(()=>a.operations.snapshotTexture2D(target,latest),{code:"unsupported"});
  a.reply({throughSerial:latest}); // no ImageBitmap, therefore a required negative
  await assert.rejects(pending,{code:"backend-failure"});
  a.retire();
});

test("destroy and before-notice context loss cancel pending snapshots without adopting late results",async()=>{
  for (const loss of [false,true]) {
    const a=setup(), replacement=setup(2);
    const target=a.operations.createTexture2D(desc);
    const serial=a.operations.clear(target,0);
    const pending=a.operations.snapshotTexture2D(target,serial);
    const rejected=assert.rejects(pending,{code:loss ? "device-lost" : "invalid-resource"});
    if (loss) {
      a.lose();
      assert.equal(a.operations.isContextLive(),false);
    } else a.operations.destroyTexture(target);
    await rejected; // no need to wait for the old backend
    const fresh=replacement.operations.createTexture2D(desc);
    a.reply(undefined);
    await Promise.resolve();
    assert.throws(()=>replacement.operations.clear(target,0),{code:"invalid-resource"});
    assert.equal(replacement.operations.clear(fresh,0xff123456),1);
    a.retire();
    replacement.retire();
    assert.equal(a.events.filter(event=>event.op==="destroy").length,1);
    assert.equal(replacement.events.filter(event=>event.op==="destroy").length,1);
  }
});

test("a target returned just as its owner loses the context is disposed and never exported",()=>{
  const a=setup(), create=a.device.createTexture2D;
  a.device.createTexture2D=shape=>{
    const result=create(shape);
    a.lose();
    return result;
  };
  assert.throws(()=>a.operations.createTexture2D(desc),{code:"device-lost"});
  a.retire();
  assert.equal(a.events[0].handle,a.events[1].handle);
  assert.deepEqual(a.events.map(event=>event.op),["create","destroy"]);
});

test("the owner never captures target operations after a failed real-observation request",async()=>{
  let captures=0;
  const manager=managePrivateD3D9X8Probes(()=>({
    lost:new Promise(()=>{}),
    live:()=>true,
    async sample(){throw new Error("no fenced bitmap");},
    targetDevice(){captures++;throw new Error("must not capture");},
    dispose(){},
  }));
  const session=manager.open({displayMode:{width:11,height:7,format:22,refreshRate:0},limits});
  assert.equal(await session.takeTargetOps(),null);
  assert.equal(captures,0);
  session.close();
});

test("the shared WebGL2 contract grants legacy X8 Clear without a generic render-target flag",()=>{
  const events=[];
  const renderer={
    backend:"webgl2",maxTextureDimension2D:32,textureFormats:["rgba8unorm"],
    createTexture2D(shape){const handle={};events.push(["create",shape,handle]);return handle;},
    destroyTexture(handle){events.push(["destroy",handle]);},
    legacy9Clear(handle,color){events.push(["clear",handle,color]);},
    uploadTexture2D(){},copyTexture2D(){},readTexture2D(){},
  };
  const device=createGraphicsDevice(renderer);
  // This flag is deliberately unsupported by the real shared WebGL2
  // contract. The private owner must not weaken that capability boundary.
  assert.throws(()=>device.createTexture2D(desc),{code:"unsupported"});
  assert.deepEqual(events,[]);
  const lease=bindMeasuredX8TargetOps({generation:1,limits,ownerLive:()=>true,device,
    admission:{resolveCreate:()=>({status:"admitted",generation:1})}});
  const token=lease.operations.createTexture2D(desc);
  assert.equal(lease.operations.clear(token,0xff123456),1);
  lease.operations.destroyTexture(token);
  const physical=events[0][2];
  assert.deepEqual(events,[
    ["create",{width:11,height:7,format:"rgba8unorm"},physical],
    ["clear",physical,0xff123456],["destroy",physical],
  ]);
  lease.retire();
  device.dispose();
});
