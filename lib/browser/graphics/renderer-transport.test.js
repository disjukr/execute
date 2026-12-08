import assert from "node:assert/strict";
import {MessageChannel} from "node:worker_threads";
import {setTimeout as sleep} from "node:timers/promises";
import {attachGraphicsWorkerEndpoint} from "./renderer-endpoint.js";
import {connectGraphicsRenderer} from "./renderer-client.js";

const rect={x:0,y:0,width:2,height:2};
const desc={width:2,height:2,format:"rgba8unorm"};
const nextTurn=()=>sleep(0);
let handleLoss, lastUpload, releaseRead, releaseFence, creations=0, disposals=0;
function backend(kind) {
  creations++;
  const lost = new Promise(resolve=>{ handleLoss=resolve; });
  return {
    backend:kind,maxTextureDimension2D:64,textureFormats:["rgba8unorm"],presentTextureFormat:"rgba8unorm",lost,
    createTexture2D:()=>({}), destroyTexture(){},
    uploadTexture2D(texture,region,upload) { lastUpload=upload; },
    copyTexture2D(){}, presentTexture2D(){},
    readTexture2D:()=>new Promise(resolve=>{ releaseRead=resolve; }),
    waitForIdle:()=>new Promise(resolve=>{ releaseFence=resolve; }),
    dispose(){ disposals++; },
  };
}
const {port1,port2}=new MessageChannel();
let stallOpen, lateOpen;
const detach=attachGraphicsWorkerEndpoint(port2,{
  generateToken:()=>"test",
  limits:{MAX_TRANSFER_BYTES:32,MAX_RESIDENT_TEXTURE_BYTES:128,MAX_TEXTURES:2,MAX_ASYNC_REQUESTS:2},
  createBackend({backend:kind,signal}) {
    if (!stallOpen) return backend(kind);
    return new Promise(resolve=>{
      lateOpen=()=>{ assert(signal.aborted); resolve(backend(kind)); };
    });
  },
});
const client=await connectGraphicsRenderer(port1);
try {
  assert.equal(client.limits.MAX_TRANSFER_BYTES,32);
  assert.equal(creations,0);
  const gpu=await client.createDevice({backend:"webgpu"});
  assert.equal(gpu.backend,"webgpu");
  await assert.rejects(client.createDevice({backend:"webgl2"}),{code:"busy"});
  const one=await gpu.createTexture2D(desc), two=await gpu.createTexture2D(desc);
  await assert.rejects(gpu.createTexture2D(desc),{code:"busy"});
  const stashed=new Uint8Array(100).fill(25);
  const sub=stashed.subarray(20,37);
  sub.fill(150);
  const submitted=await gpu.uploadTexture2D(one,rect,{data:sub,bytesPerRow:9});
  assert.equal(submitted,1);
  assert.equal(stashed.byteLength,100,"caller allocation must not be detached");
  assert.equal(lastUpload.data.buffer.byteLength,17,"only the independent region staging span crosses the wire");
  assert.equal(lastUpload.data[0],150);
  await assert.rejects(gpu.uploadTexture2D(one,rect,{data:sub,bytesPerRow:10}),{code:"invalid-input"});
  await assert.rejects(gpu.uploadTexture2D({...one,device:"foreign"},rect,{data:sub,bytesPerRow:9}),{code:"invalid-resource"});
  const present=await gpu.presentTexture2D(one);
  const fence=gpu.waitForSerial(present);
  while(!releaseFence) await nextTurn();
  releaseFence();
  assert.equal(await fence,present);
  const read=gpu.readTexture2D(one,rect);
  while(!releaseRead) await nextTurn();
  const allocation=Uint8Array.from({length:25},(_,i)=>i);
  releaseRead(allocation.subarray(4,20));
  const returned=await read;
  assert.deepEqual(returned,allocation.subarray(4,20));
  assert.equal(returned.buffer.byteLength,16,"readback must transfer no unrelated bytes");
  await gpu.destroyTexture(one);
  const recycled=await gpu.createTexture2D(desc);
  assert.equal(recycled.slot,one.slot);
  assert.notEqual(recycled.generation,one.generation);
  await assert.rejects(gpu.presentTexture2D(one),{code:"invalid-resource"});
  releaseRead=null;
  const outstanding=assert.rejects(gpu.readTexture2D(two,rect),{code:"device-lost"});
  while(!releaseRead) await nextTurn();
  handleLoss({message:"device removed"});
  await outstanding;
  assert.equal((await gpu.lost).code,"device-lost");
  await assert.rejects(gpu.presentTexture2D(two),{code:"device-lost"});

  stallOpen=true;
  const signal=new AbortController();
  const aborted=assert.rejects(client.createDevice({backend:"webgpu",signal:signal.signal}),{code:"canceled"});
  while(!lateOpen) await nextTurn();
  signal.abort();
  await aborted;
  lateOpen();
  while(disposals!==2) await nextTurn(); // Lost GPU and late canceled backend each retired once.
  stallOpen=false;
  const gl=await client.createDevice({backend:"webgl2"});
  assert.equal(gl.backend,"webgl2");
  assert.notEqual(gl.device,gpu.device);
  await assert.rejects(gl.presentTexture2D(two),{code:"invalid-resource"});
  await Promise.all([gl.dispose(),gl.dispose()]);
  assert.equal((await gl.lost).code,"device-lost");
  assert.equal(disposals,3);
  console.log("Graphics Worker wire: negotiated copy ownership, opaque handles, backpressure, fences, loss and late cancellation passed");
} finally {
  client.close();
  detach();
  port2.close();
}

// Attach a raw peer to ensure accidental guests cannot skip negotiation or
// supply a shared buffer as renderer staging memory.
const raw = new MessageChannel();
const detachRaw=attachGraphicsWorkerEndpoint(raw.port2,{createBackend:({backend:kind})=>backend(kind)});
const receive=new Map();
raw.port1.on("message",packet=>{
  const callback=receive.get(packet.id);
  if(callback) { receive.delete(packet.id); callback(packet); }
});
async function packet(id,version,fields) {
  const receipt=new Promise(resolve=>receive.set(id,resolve));
  raw.port1.postMessage({id,version,...fields});
  return await receipt;
}
try {
  let reply=await packet(1,2,{op:"hello"});
  assert.equal(reply.error.code,"incompatible-version");
  reply=await packet(2,1,{op:"createDevice",backend:"webgpu"});
  assert.equal(reply.error.code,"invalid-input");
  assert((await packet(3,1,{op:"hello"})).ok);
  const {result:{device}}=await packet(4,1,{op:"createDevice",backend:"webgpu"});
  const {result:{handle}}=await packet(5,1,{op:"createTexture2D",device,desc});
  reply=await packet(6,1,{op:"uploadTexture2D",device,handle,region:rect,upload:{
    bytesPerRow:8,data:new Uint8Array(new SharedArrayBuffer(16)),
  }});
  assert.equal(reply.error.code,"invalid-input");
} finally {
  detachRaw();
  raw.port1.close();
  raw.port2.close();
}
