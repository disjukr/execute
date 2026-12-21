import assert from "node:assert/strict";
import {test} from "node:test";
import {fixtureTriangleRange, legacy9VertexSpan, legacy9IndexSpan, legacy9StripSpan, createGraphicsDevice, GraphicsError, GraphicsErrorCode as E, GRAPHICS_CONTRACT_VERSION} from "./contract.js";

const textureDescription = (width=3, height=2, format="rgba8unorm") => ({width,height,format});
const rect = (width=3,height=2,x=0,y=0) => ({x,y,width,height});
const origin = (x=0,y=0) => ({x,y});
const upload = (length=24,bytesPerRow=12) => ({data:new Uint8Array(length),bytesPerRow});
const error = code => ({name:"GraphicsError",code});
const tick = () => new Promise(resolve => setImmediate(resolve));
function fixture(overrides={}) {
  const calls=[], fences=[], readbacks=[];
  let reportLoss;
  const renderer = {
    backend:"webgpu",
    maxTextureDimension2D:8,
    textureFormats:["rgba8unorm","bgra8unorm"],
    presentTextureFormat:"rgba8unorm",
    createTexture2D(desc) {
      const handle={desc};
      calls.push(["create",handle]);
      return handle;
    },
    destroyTexture(...args) { calls.push(["destroy",...args]); },
    uploadTexture2D(...args) { calls.push(["upload",...args]); },
    copyTexture2D(...args) { calls.push(["copy",...args]); },
    presentTexture2D(...args) { calls.push(["present",...args]); },
    readTexture2D(...args) {
      calls.push(["read",...args]);
      return new Promise((resolve,reject)=>readbacks.push({resolve,reject}));
    },
    waitForIdle() {
      calls.push(["wait"]);
      return new Promise((resolve,reject)=>fences.push({resolve,reject}));
    },
    lost:new Promise(resolve=>{ reportLoss=resolve; }),
    ...overrides,
  };
  const device=createGraphicsDevice(renderer);
  return {device,renderer,calls,fences,readbacks,reportLoss};
}

test("BC sampling accounts for row padding, partial edge blocks and one-texel mips",async()=>{
  const format="bc1-rgba-unorm";
  const {device,calls}=fixture({textureFormats:[format,"rgba8unorm"]});
  const desc={...textureDescription(8,4,format),mipLevelCount:4,arrayLayerCount:2};
  const tex=device.createTexture2D(desc);
  assert.throws(()=>device.createTexture2D({...desc,height:3}),error(E.INVALID_INPUT));
  assert.throws(()=>device.createTexture2D({...desc,renderTarget:true}),error(E.UNSUPPORTED));
  const write=(area,bytes=8,pitch=8)=>device.uploadTexture2D(tex,area,upload(bytes,pitch));
  assert.throws(()=>write(rect(4,4,2)),error(E.INVALID_INPUT));
  assert.throws(()=>write(rect(4,3)),error(E.INVALID_INPUT));
  assert.throws(()=>write(rect(8,4),15,16),error(E.INVALID_INPUT));
  assert.throws(()=>write(rect(8,4),16,15),error(E.INVALID_INPUT));
  write(rect(4,4,4));
  write({...rect(2,1),mipLevel:2,arrayLayer:1});
  write({...rect(1,1),mipLevel:3,arrayLayer:1},10,10);
  assert.equal(calls.at(-1)[3].data.byteLength,8);
  await assert.rejects(device.readTexture2D(tex,rect(8,4)),error(E.UNSUPPORTED));
  assert.throws(()=>device.copyTexture2D(tex,device.createTexture2D(desc),rect(8,4),origin()),error(E.UNSUPPORTED));
});

test("sampled WebGPU mip levels validate regions and layers before submission",()=>{
  const {device,calls}=fixture();
  const desc={...textureDescription(8,3),mipLevelCount:4,arrayLayerCount:2};
  const tex=device.createTexture2D(desc);
  const upload=rect=>device.uploadTexture2D(tex,{x:0,y:0,width:2,height:1,mipLevel:2,arrayLayer:1,...rect},
    {bytesPerRow:12,data:new Uint8Array(8)});
  upload();
  assert.deepEqual(calls.at(-1)[2],{x:0,y:0,width:2,height:1,mipLevel:2,arrayLayer:1});
  for (const rect of [{x:1},{height:2},{mipLevel:3},{mipLevel:-1},{arrayLayer:2}])
    assert.throws(()=>upload(rect),error(E.INVALID_INPUT));
  assert.throws(()=>device.createTexture2D({...desc,mipLevelCount:5}),error(E.INVALID_INPUT));
  assert.equal(calls.length,2);
});

test("typed handles survive a structured clone but are scoped by device, type, and generation", () => {
  const a=fixture(), b=fixture();
  const tex=a.device.createTexture2D(textureDescription());
  const foreign=b.device.createTexture2D(textureDescription());
  assert.equal(a.device.version, GRAPHICS_CONTRACT_VERSION);
  assert.throws(()=>createGraphicsDevice(a.renderer),error(E.INVALID_INPUT));
  assert.notEqual(tex.device,foreign.device);
  assert.equal(tex.slot,foreign.slot);
  assert.equal(tex.generation,foreign.generation);
  assert.equal(tex.type,"texture2d");
  assert.ok(Object.isFrozen(tex));
  for (const bad of [undefined,foreign,{...tex,type:"buffer"},{...tex,slot:0},{...tex,generation:2}])
    assert.throws(()=>a.device.uploadTexture2D(bad,rect(),upload()),error(E.INVALID_RESOURCE));
  assert.equal(a.calls.length,1);
  assert.equal(a.device.destroyTexture(structuredClone(tex)),1);
  const replacement=a.device.createTexture2D(textureDescription());
  assert.equal(replacement.slot,tex.slot);
  assert.equal(replacement.generation,tex.generation+1);
  assert.throws(()=>a.device.destroyTexture(tex),error(E.INVALID_RESOURCE));
  assert.equal(a.device.uploadTexture2D(replacement,rect(),upload()),2);
  assert.equal(b.device.submittedSerial,0);
  assert.equal(a.calls[3][1],a.calls[2][1]);
  assert.notEqual(a.calls[3][1],a.calls[0][1]);
});

test("retains alpha only on requested RGBA8 legacy back buffers", () => {
  const {device,calls}=fixture({backend:"webgl2"});
  const desc={...textureDescription(),legacy9Alpha:true};
  assert.throws(()=>fixture().device.createTexture2D(desc),error(E.UNSUPPORTED));
  assert.throws(()=>device.createTexture2D({...desc,format:"bgra8unorm"}),error(E.UNSUPPORTED));
  assert.throws(()=>device.createTexture2D({...desc,legacy9Alpha:1}),error(E.INVALID_INPUT));
  device.createTexture2D(desc);
  device.createTexture2D(textureDescription());
  assert.deepEqual(calls[0][1].desc,desc);
  assert.deepEqual(calls[1][1].desc,textureDescription());
});

test("validates dimensions, formats and every upload/copy staging range", async () => {
  const {device,calls}=fixture();
  for (const desc of [{width:0,height:1},textureDescription(1,9),textureDescription(1,NaN),textureDescription(1,1.5)])
    assert.throws(()=>device.createTexture2D(desc),error(E.INVALID_INPUT));
  assert.throws(()=>device.createTexture2D(textureDescription(1,1,"d24s8")),error(E.UNSUPPORTED));
  const source=device.createTexture2D(textureDescription(8,2)),
    smaller=device.createTexture2D(textureDescription(3,2)),
    bgra=device.createTexture2D(textureDescription(4,4,"bgra8unorm"));
  for (const r of [rect(0,1),rect(2,1,7),rect(1,1,-1),rect(1,1,0,Infinity)])
    assert.throws(()=>device.uploadTexture2D(source,r,upload()),error(E.INVALID_INPUT));
  for (const value of [upload(24,2),upload(24,12.5),upload(24,Number.MAX_SAFE_INTEGER),
    upload(24,13),{data:new Uint16Array(24),bytesPerRow:12}])
    assert.throws(()=>device.uploadTexture2D(source,rect(),value),error(E.INVALID_INPUT));
  const storage=Uint8Array.from({length:64},(_,i)=>i);
  const odd=storage.subarray(5,36); // 13-byte stride + 12-byte last row, with ignored trailing bytes.
  assert.equal(device.uploadTexture2D(source,rect(3,2,4),{data:odd,bytesPerRow:13}),1);
  assert.deepEqual(calls.at(-1)[2],rect(3,2,4));
  assert.deepEqual(calls.at(-1)[3],{data:storage.subarray(5,30),bytesPerRow:13});
  assert.throws(()=>device.copyTexture2D(source,smaller,rect(),origin(1)),error(E.INVALID_INPUT));
  assert.throws(()=>device.copyTexture2D(source,bgra,rect(),origin()),error(E.UNSUPPORTED));
  assert.throws(()=>device.copyTexture2D(source,source,rect(),origin(4)),error(E.UNSUPPORTED));
  assert.throws(()=>device.presentTexture2D(bgra),error(E.UNSUPPORTED));
  await assert.rejects(device.readTexture2D(smaller,rect(4,2)),error(E.INVALID_INPUT));
  assert.equal(device.copyTexture2D(source,smaller,rect(2,2,3),origin(1)),2);
  assert.equal(device.presentTexture2D(smaller),3);
  assert.deepEqual(calls.slice(3).map(call=>call[0]),["upload","copy","present"]);
  assert.equal(device.completedSerial,0);
});

test("copies externally shared staging bytes without copying irrelevant tail data", () => {
  const {device,calls}=fixture();
  const tex=device.createTexture2D(textureDescription());
  const data=new Uint8Array(new SharedArrayBuffer(48),11,30);
  data.fill(17);
  device.uploadTexture2D(tex,rect(),{data,bytesPerRow:15});
  const copied=calls.at(-1)[3].data;
  data.fill(55);
  assert.equal(copied.length,27);
  assert.ok(copied.every(byte=>byte===17));
  assert.notEqual(copied.buffer,data.buffer);
});

test("submission is not completion; readback and later submissions cannot advance an older fence", async () => {
  const {device,calls,fences,readbacks}=fixture();
  const tex=device.createTexture2D(textureDescription());
  assert.equal(device.uploadTexture2D(tex,rect(),upload()),1);
  const p=device.waitForSerial(1), same=device.waitForSerial(1);
  assert.equal(fences.length,1);
  assert.equal(device.presentTexture2D(tex),2);
  const later=device.waitForSerial(2);
  assert.equal(device.completedSerial,0);
  assert.equal(fences.length,1);
  await assert.rejects(device.waitForSerial(3),error(E.INVALID_INPUT));
  const bytes=device.readTexture2D(tex,rect(2,1,1));
  readbacks[0].resolve(Uint8Array.of(8,7,6,5,4,3,2,1));
  assert.deepEqual(await bytes,Uint8Array.of(8,7,6,5,4,3,2,1));
  assert.equal(device.completedSerial,0);
  fences[0].resolve();
  await Promise.all([p,same]);
  assert.equal(device.completedSerial,1);
  assert.equal(fences.length,2);
  fences[1].resolve();
  await later;
  assert.equal(device.completedSerial,2);
  await device.waitForSerial(1);
  assert.equal(fences.length,2);
  assert.deepEqual(calls.map(call=>call[0]),["create","upload","wait","present","read","wait"]);
});

test("a fenced snapshot covers earlier submissions and a late idle callback cannot roll it back", async t => {
  const previous=Object.getOwnPropertyDescriptor(globalThis,"ImageBitmap");
  class Bitmap {width=3; height=2;}
  Object.defineProperty(globalThis,"ImageBitmap",{value:Bitmap,configurable:true});
  t.after(()=>{
    if (previous) Object.defineProperty(globalThis,"ImageBitmap",previous);
    else delete globalThis.ImageBitmap;
  });
  for (const fencedTextureSnapshots of [false,true]) {
    let accept;
    const {device,fences}=fixture({fencedTextureSnapshots,
      snapshotTexture2D:()=>new Promise(resolve=>{ accept=resolve; })});
    const tex=device.createTexture2D(textureDescription());
    const first=device.presentTexture2D(tex);
    const waiting=device.waitForSerial(first);
    const second=device.presentTexture2D(tex);
    const pending=device.snapshotTexture2D(tex,second);
    device.presentTexture2D(tex);
    assert.equal(device.completedSerial,0);
    accept(new Bitmap());
    assert.equal((await pending).throughSerial,second);
    assert.equal(device.completedSerial,fencedTextureSnapshots ? second : 0);
    fences[0].resolve();
    await waiting;
    assert.equal(device.completedSerial,fencedTextureSnapshots ? second : first);
    const bad=device.snapshotTexture2D(tex,second);
    accept({width:3,height:2});
    await assert.rejects(bad,error(E.BACKEND_FAILURE));
    assert.equal(device.completedSerial,fencedTextureSnapshots ? second : first);
    device.dispose();
  }
});

test("device loss invalidates old handles and settles pending reads/fences, without advancing serials", async () => {
  const {device,calls,fences,readbacks,reportLoss}=fixture();
  const tex=device.createTexture2D(textureDescription());
  assert.equal(device.uploadTexture2D(tex,rect(),upload()),1);
  const wait=device.waitForSerial(1), read=device.readTexture2D(tex,rect());
  const waitFailed=assert.rejects(wait,error(E.DEVICE_LOST));
  const readFailed=assert.rejects(read,error(E.DEVICE_LOST));
  reportLoss({message:"adapter removed"});
  await Promise.all([waitFailed,readFailed]);
  assert.equal(device.isLost,true);
  assert.equal(device.submittedSerial,1);
  assert.equal(device.completedSerial,0);
  assert.throws(()=>device.createTexture2D(textureDescription()),/adapter removed/);
  assert.throws(()=>device.destroyTexture(tex),error(E.DEVICE_LOST));
  await assert.rejects(device.waitForSerial(1),error(E.DEVICE_LOST));
  fences[0].resolve();
  readbacks[0].resolve(new Uint8Array(24));
  await tick();
  assert.equal(device.completedSerial,0);
  assert.deepEqual(calls.map(call=>call[0]),["create","upload","wait","read"]);
});

test("refuses missing features, false submission/fence results and malformed backend bytes", async () => {
  const basic=fixture({presentTexture2D:undefined,waitForIdle:undefined});
  const a=basic.device.createTexture2D(textureDescription());
  assert.throws(()=>basic.device.presentTexture2D(a),error(E.UNSUPPORTED));
  assert.equal(basic.device.uploadTexture2D(a,rect(),upload()),1);
  await assert.rejects(basic.device.waitForSerial(1),error(E.UNSUPPORTED));
  assert.equal(basic.device.completedSerial,0);
  const fake=fixture({waitForIdle() {},copyTexture2D:async()=>{},
    uploadTexture2D(){ throw new Error("allocation failed"); },
    readTexture2D(){ return new Uint8Array(23); },
  });
  const b=fake.device.createTexture2D(textureDescription()), c=fake.device.createTexture2D(textureDescription());
  assert.throws(()=>fake.device.uploadTexture2D(b,rect(),upload()),error(E.BACKEND_FAILURE));
  assert.throws(()=>fake.device.copyTexture2D(b,c,rect(),origin()),error(E.BACKEND_FAILURE));
  assert.equal(fake.device.submittedSerial,0);
  await assert.rejects(fake.device.readTexture2D(b,rect()),error(E.BACKEND_FAILURE));
  assert.equal(fake.device.presentTexture2D(b),1);
  await assert.rejects(fake.device.waitForSerial(1),error(E.BACKEND_FAILURE));
  assert.equal(fake.device.completedSerial,0);
  const backendLost=fixture({presentTexture2D(){ throw new GraphicsError(E.DEVICE_LOST,"lost during submit"); }});
  const lost=backendLost.device.createTexture2D(textureDescription());
  assert.throws(()=>backendLost.device.presentTexture2D(lost),/lost during submit/);
  assert.equal(backendLost.device.isLost,true);
  assert.equal(backendLost.device.submittedSerial,0);
});

test("disposal only loses its own device once and releases remaining backend objects", async () => {
  const a=fixture(), b=fixture();
  const dead=a.device.createTexture2D(textureDescription()), live=a.device.createTexture2D(textureDescription());
  a.device.destroyTexture(dead);
  const wait=a.device.waitForSerial(1), stopped=assert.rejects(wait,error(E.DEVICE_LOST));
  a.device.dispose();
  a.device.dispose();
  await stopped;
  assert.equal(a.device.isLost,true);
  assert.equal(b.device.isLost,false);
  assert.equal(a.calls.filter(c=>c[0]==="destroy").length,2);
  assert.throws(()=>a.device.uploadTexture2D(live,rect(),upload()),error(E.DEVICE_LOST));
  let count=0;
  const owned=fixture({dispose(){ count++; }});
  owned.device.createTexture2D(textureDescription());
  owned.device.dispose();
  owned.device.dispose();
  assert.equal(count,1);
  assert.deepEqual(owned.calls.map(c=>c[0]),["create"]);
});

test("triangle lists independently bound the byte offset, start vertex, and complete vertex count",()=>{
  assert.equal(fixtureTriangleRange(128,16,1,6),112); // exact end of a view at byte 16
  assert.equal(fixtureTriangleRange(116,4,1,6),112);  // 4-byte alignment, not necessarily stride alignment
  assert.equal(fixtureTriangleRange(65536,0,4093,3),65536);
  assert.equal(fixtureTriangleRange(4194304,0,262141,3),4194304);
  for (const args of [[127,16,1,6], [128,17,1,6], [128,16,2,6], [128,16,1,5], [128,16,1,0],
      [128,16,0xffffffff,6], [128,16,1,0xffffffff], [128,-4,1,6], [128,16,1.5,6], [65537,0,0,3]]) {
    assert.throws(()=>fixtureTriangleRange(...args),error(E.INVALID_INPUT));
  }
});

test("D3D9 stream offset and StartVertex have independent bounded arithmetic",()=>{
  assert.equal(legacy9VertexSpan(60,0,0),0);
  assert.equal(legacy9VertexSpan(88,8,1),28);
  for (const args of [[59,0,0],[87,8,1],[88,2,1],[88,8,2],[88,8,0xffffffff],[88,-4,1],
      [88,8,1.5],[65537,0,0]]) {
    assert.throws(()=>legacy9VertexSpan(...args),error(E.INVALID_INPUT));
  }
});

test("D3D9 INDEX16 bounds before reading the selected element bytes",()=>{
  const first={offset:8,base:1,min:0,count:3,start:1}, next={offset:28,base:-1,min:1,count:3,start:4};
  assert.deepEqual(legacy9IndexSpan(88,14,first),{attrib:28,indexOffset:2});
  assert.deepEqual(legacy9IndexSpan(88,14,next),{attrib:8,indexOffset:8});
  for (const range of [{...next,offset:0},{...next,base:-0x80000000},{...next,base:0x80000000},
    {...next,min:0},{...next,min:0xffff,count:2},{...next,start:5},{...next,start:0xffffffff},
    {...next,count:0},{...next,count:0xffffffff}]) {
    assert.throws(()=>legacy9IndexSpan(88,14,range),error(E.INVALID_INPUT));
  }
  assert.throws(()=>legacy9IndexSpan(88,15,next),error(E.INVALID_INPUT));
});

test("D3D9 INDEX32 has separate element width, alignment and safe signed addressing",()=>{
  const first={offset:8,base:1,min:0,count:3,start:1};
  const second={offset:28,base:-1,min:2,count:4,start:4};
  assert.deepEqual(legacy9IndexSpan(128,32,first,4),{attrib:28,indexOffset:4});
  assert.deepEqual(legacy9IndexSpan(128,32,second,4),{attrib:8,indexOffset:16});
  assert.deepEqual(legacy9IndexSpan(128,32,second,2),{attrib:8,indexOffset:8});
  for (const range of [{...second,min:0x10000},{...second,min:0xffffffff,count:2},
    {...second,start:6},{...second,start:0xffffffff},{...second,base:-0x80000000}])
    assert.throws(()=>legacy9IndexSpan(128,32,range,4),error(E.INVALID_INPUT));
  assert.throws(()=>legacy9IndexSpan(128,14,first,4),error(E.INVALID_INPUT));
  assert.throws(()=>legacy9IndexSpan(128,32,first,1),error(E.INVALID_INPUT));
});

test("D3D9 indexed strips bound exactly PrimitiveCount + 2 elements before reading",()=>{
  const range={offset:28,base:-1,min:1,count:4,start:1,primitives:2};
  assert.deepEqual(legacy9StripSpan(128,10,range),{attrib:8,indexOffset:2,elements:4});
  assert.deepEqual(legacy9StripSpan(128,20,range,4),{attrib:8,indexOffset:4,elements:4});
  assert.deepEqual(legacy9StripSpan(128,19*4,{...range,primitives:16},4),{attrib:8,indexOffset:4,elements:18});
  for (const [bytes,width,bad] of [[8,2,range],[16,4,range],[18*4,4,{...range,primitives:16}],
    [20,4,{...range,start:0xffffffff}],[20,4,{...range,base:-0x80000000}],
    [20,4,{...range,count:0xffffffff}],[20,4,{...range,primitives:0}],
    [20,4,{...range,primitives:17}],[20,4,{...range,primitives:0xffffffff}]]) {
    assert.throws(()=>legacy9StripSpan(128,bytes,bad,width),error(E.INVALID_INPUT));
  }
});

test("D3D9 D24S8 clears preserve independent color, depth and stencil bits",()=>{
  const clears=[];
  const {device}=fixture({backend:"webgl2",legacy9Clear(...args){clears.push(args);}});
  const target=device.createTexture2D(textureDescription());
  assert.equal(device.legacy9Clear(target,0xff123456),1);
  const request={flags:3,depth:0.125,stencil:7};
  assert.equal(device.legacy9Clear(target,0xffabcdef,request),2);
  request.flags=0;
  assert.equal(clears[0].length,2);
  assert.deepEqual(clears[1].slice(1),[0xffabcdef,{flags:3,depth:0.125,stencil:7}]);
  for (const [flags,depth,stencil] of [[0,1,0],[8,1,0],[3,NaN,0],[3,-0.1,0],[3,2,0],[4,1,256]]) {
    assert.throws(()=>device.legacy9Clear(target,0,{flags,depth,stencil}),error(E.INVALID_INPUT));
  }
  assert.equal(clears.length,2);
});

test("D3D9 blend factors and DISCARD buffer geometry are checked before submission",()=>{
  const submitted=[];
  const {device}=fixture({backend:"webgl2",legacy9Blend(...args){submitted.push(args);},
    legacy9Flip(...args){submitted.push(args);}});
  const target=device.createTexture2D(textureDescription()), next=device.createTexture2D(textureDescription());
  const wrong=device.createTexture2D({...textureDescription(),width:7});
  assert.equal(device.legacy9Blend(target,true,5,6,1),1);
  assert.deepEqual(submitted[0].slice(1),[true,5,6,1]);
  for (const state of [[1,5,6,1],[true,0,6,1],[false,5,11,1],[true,1,2,6]])
    assert.throws(()=>device.legacy9Blend(target,...state),error(E.INVALID_INPUT));
  assert.throws(()=>device.legacy9Flip(target,wrong,true),error(E.INVALID_INPUT));
  assert.equal(device.legacy9Flip(target,next,true),2);
  assert.equal(submitted.length,2);
});

test("D3D9 snapshots row-major matrices and XYZ triangles without treating packed colors as floats",()=>{
  const draws=[];
  const {device}=fixture({backend:"webgl2",legacy9DrawXYZ(...args){draws.push(args);}});
  const target=device.createTexture2D(textureDescription());
  const bytes=new Uint8Array(192+12*48);
  const view=new DataView(bytes.buffer);
  for (let i=0;i<3;i++) for (let j=0;j<4;j++) view.setFloat32(64*i+20*j,1,true);
  for (let i=192;i<bytes.length;i+=16) view.setUint32(i+12,0xffffffff,true);
  const before=bytes.slice();
  assert.equal(device.legacy9DrawXYZ(target,bytes,3),1);
  bytes.fill(0);
  assert.deepEqual(draws[0].slice(1),[before,3]);
  for (const [length,mode] of [[192,0],[193,1],[240,2],[240,4],[192+1366*48,0]]) {
    assert.throws(()=>device.legacy9DrawXYZ(target,new Uint8Array(length),mode),error(E.INVALID_INPUT));
  }
  for (const offset of [0,188,192,bytes.length-8]) {
    view.setFloat32(offset,Infinity,true);
    assert.throws(()=>device.legacy9DrawXYZ(target,bytes,1),error(E.INVALID_INPUT));
    view.setFloat32(offset,0,true);
  }
  assert.equal(draws.length,1);
});

test("D3D11 strip cuts bypass vertex lookup only for strips, before adding the base vertex",()=>{
  const {device}=fixture({
    renderTargetFormats:["rgba8unorm"],clearTexture2D(){},
    createGeometryBuffer(){assert.fail("inline draw allocated a persistent buffer");},
    drawFixtureTriangles(){},
  });
  const target=device.createTexture2D({...textureDescription(8,8),renderTarget:true});
  for (const Type of [Uint16Array,Uint32Array]) {
    const width=Type.BYTES_PER_ELEMENT;
    const packet=new Uint8Array(64+width*8);
    const indices=new Type(packet.buffer,64,7);
    indices.set([5,6,7,-1,7,6,8]);
    const draw=(topology,count=7)=>device.drawFixtureTriangles(target,packet,0,0,count,{},{
      topology,stride:16,index:{inline:true,width,offset:64,base:-5},
    });
    draw("triangle-strip");
    draw("line-strip");
    assert.throws(()=>draw("triangle-list",6),error(E.INVALID_INPUT));
    assert.throws(()=>draw("point-list"),error(E.INVALID_INPUT));
    indices[3]--;
    assert.throws(()=>draw("triangle-strip"),error(E.INVALID_INPUT));
  }
});

test("D3D11 bounds every slot of an inline non-indexed vertex draw",()=>{
  const bytes=new Uint8Array(64);
  const {device}=fixture({
    renderTargetFormats:["rgba8unorm"],clearTexture2D(){},
    createGeometryBuffer(){assert.fail("unexpected persistent buffer");},
    drawFixtureTriangles(target,buffer,offset,first,count,pipeline,state) {
      assert.equal(buffer,bytes);
      assert.equal(state.streams[0].buffer,buffer);
    },
  });
  const target=device.createTexture2D({...textureDescription(8,8),renderTarget:true});
  const draw=(offset=32,handle=bytes)=>device.drawFixtureTriangles(target,bytes,0,1,3,{},{
    inlineVertices:true,stride:8,streams:[{handle,offset,stride:8}],
  });
  assert.equal(draw(),1);
  assert.throws(()=>draw(36),error(E.INVALID_INPUT));
  assert.throws(()=>draw(32,bytes.slice()),error(E.INVALID_INPUT));
});

test("D3D11 checks inline indices against only the vertex portion of the packet",()=>{
  let submissions=0;
  const {device}=fixture({
    renderTargetFormats:["rgba8unorm"],clearTexture2D(){},
    createGeometryBuffer(){assert.fail("inline data must not allocate a persistent buffer");},
    drawFixtureTriangles(target,data,offset,first,count,pipeline,state) {
      assert.ok(data instanceof Uint8Array);
      assert.equal(state.index.offset,60);
      submissions++;
    },
  });
  const target=device.createTexture2D({...textureDescription(8,8),renderTarget:true});
  const packet=new Uint8Array(80);
  const indices=new Uint16Array(packet.buffer,60,3);
  indices.set([65000,65001,65002]);
  const draw=(data=packet,base=-65000)=>device.drawFixtureTriangles(target,data,0,0,3,{},{
    stride:20,index:{inline:true,width:2,offset:60,base},
  });
  assert.equal(draw(),1);
  assert.throws(()=>draw(packet,-65001),error(E.INVALID_INPUT));
  assert.throws(()=>draw(packet,-64999),error(E.INVALID_INPUT));
  assert.throws(()=>draw(packet.subarray(0,64)),error(E.INVALID_INPUT));
  assert.throws(()=>draw(new Uint8Array(96)),error(E.INVALID_INPUT));
  assert.equal(submissions,1);
});

test("D3D11 validates signed base vertices, immutable index spans and sampled textures before submit",()=>{
  let submissions=0;
  const {device}=fixture({
    renderTargetFormats:["rgba8unorm"],clearTexture2D(){},
    createGeometryBuffer:(bytes,index)=>({bytes,index}),
    destroyVertexBuffer(){},destroyIndexBuffer(){},
    drawFixtureTriangles(target,buffer,offset,first,count,pipeline,state) {
      assert.equal(state.index.buffer.index,true);
      assert.equal(state.images[0].desc.width,4);
      assert.notEqual(target,state.images[0]);
      assert.equal(state.images[1],null);
      submissions++;
    },
  });
  const target=device.createTexture2D({...textureDescription(8,8),renderTarget:true});
  const sampled=device.createTexture2D(textureDescription(4,4));
  const vertices=device.createGeometryBuffer(new Uint8Array(100000),false);
  const source=Uint16Array.of(1,2,5000);
  const handle=device.createGeometryBuffer(new Uint8Array(source.buffer),true);
  source.fill(0);
  const index={handle,width:2,offset:0,base:-1};
  const scissor={left:1,top:0,right:8,bottom:6};
  const draw=(options={},first=0)=>device.drawFixtureTriangles(target,vertices,0,first,3,{},{
    stride:20,index,scissor,images:[sampled,null],...options,
  });
  assert.equal(draw(),1);
  for (const bad of [{base:-2},{base:0},{offset:2},{offset:1},{width:4},{width:0}])
    assert.throws(()=>draw({index:{...index,...bad}}),error(E.INVALID_INPUT));
  const color=device.createGeometryBuffer(new Uint8Array(20000),false);
  const extra=(offset,stride)=>draw({streams:[{handle:color,offset,stride}]});
  assert.equal(extra(0,4),2);
  assert.equal(extra(4,0),3);
  const perInstance=(first,count)=>draw({instances:{first,count},
    streams:[{handle:color,offset:0,stride:16,instance:true}]});
  assert.equal(perInstance(1248,2),4);
  assert.throws(()=>perInstance(1249,2),error(E.INVALID_INPUT));
  assert.throws(()=>perInstance(0,0),error(E.INVALID_INPUT));
  assert.throws(()=>extra(4,4),error(E.INVALID_INPUT));
  assert.throws(()=>extra(20000,0),error(E.INVALID_INPUT));
  device.destroyVertexBuffer(color);
  assert.throws(()=>extra(0,4),error(E.INVALID_RESOURCE));
  assert.throws(()=>draw({images:[sampled,target]}),error(E.INVALID_INPUT));
  assert.throws(()=>draw({images:Array(17).fill(sampled)}),error(E.INVALID_INPUT));
  assert.throws(()=>draw({scissor:{...scissor,right:9}}),error(E.INVALID_INPUT));
  // The viewport can overhang the attachment even with a tighter scissor.
  draw({viewport:[-1.5,0,10,10,0.25,0.75]});
  assert.equal(submissions,5);
  for (const viewport of [null,[],[0,0,8,8,0],[0,0,8,8,0,NaN],[0,0,8,0,0,1],
    [0,0,8,8,1,0],[0,0,8,8,-1,1],[-32769,0,8,8,0,1],[32760,0,8,8,0,1],[0,0,16385,8,0,1]])
    assert.throws(()=>draw({viewport}),error(E.INVALID_INPUT));
  assert.throws(()=>draw({},1),error(E.INVALID_INPUT));
  assert.throws(()=>device.createGeometryBuffer(new Uint8Array(4194306),true),error(E.INVALID_INPUT));
  assert.throws(()=>device.createGeometryBuffer(new Uint8Array(3),true),error(E.INVALID_INPUT));
  assert.throws(()=>device.createGeometryBuffer(new Uint8Array(6),false),error(E.INVALID_INPUT));
  device.destroyIndexBuffer(handle);
  const next=device.createGeometryBuffer(new Uint8Array(Uint32Array.of(0,0,7,8,9).buffer),true);
  assert.throws(()=>draw(),error(E.INVALID_RESOURCE));
  draw({index:{handle:next,width:4,offset:4,base:-7}},1);
  assert.equal(submissions,6);
});
