import assert from "node:assert/strict";
import {createD3D9Broker} from "../browser/graphics/d3d9-broker.js";
import {anisotropySupport} from "../browser/graphics/webgl2-fixed.js";

assert.equal(anisotropySupport({getExtension:()=>null}).max,1);
const ext={MAX_TEXTURE_MAX_ANISOTROPY_EXT:0x84ff};
for (const [reported,expected] of [[1,1],[4,4],[32,16]]) {
  const support=anisotropySupport({
    getExtension:()=>ext,
    getParameter(name) { assert.equal(name,ext.MAX_TEXTURE_MAX_ANISOTROPY_EXT); return reported; },
  });
  assert.equal(support.max,expected);
}

const lost=0xc0000008,invalid=0xc000000d;
const owner={pid:42,tid:7,hwnd:21,resource:0,legacy9:true};
const messages=[],frames=[],released=[];
let resizeDuringTransfer=false,epoch=0,retire;
let created=0;
function create(load,initial) {
  ++created;
  let token=initial;
  return {
    textureFilterLimit() { return 8; },
    async transfer(q) {
      if (q.command===1) return token;
      if (q.resource!==token) return lost;
      if (q.command===6) { this.dispose(); return 0; }
      if (q.command===8) return q.commitLegacy9BufferUpload() ? q.vertexToken : lost;
      if (q.command===4) {
        const bitmap={width:11,height:9};
        return await q.publishLegacy9(bitmap) ? 0 : invalid;
      }
      if (q.command===7) {
        if (!await q.commitLegacy9Reset(token+1)) return invalid;
        return ++token;
      }
      return 0;
    },
    dispose(){released.push(token);},
  };
}
const broker=createD3D9Broker(async (m,list=[])=>{
  messages.push(m);
  assert.equal(m.kind,"d3d9Surface");
  assert(!("bytes" in m));
  if (m.measure) {
    const before={epoch,width:32,height:20};
    if (resizeDuringTransfer) ++epoch;
    if (retire) retire();
    return before;
  }
  if (m.before && m.before.epoch!==epoch) return invalid;
  if (m.command===4) {
    assert.deepEqual(list,[m.bitmap]);
    frames.push(m.bitmap);
  }
  return m.token ?? 0;
},create);
let resource=0;
function send(command,extra={}) {
  return broker.transfer({...owner,resource,command,...extra});
}
assert.equal(await broker.transfer({kind:"d3d9TextureFilterLimit"}),8);
assert.equal(await broker.transfer({kind:"d3d9TextureFilterLimit"}),8);
assert.equal(messages.length,0);
assert.equal(await send(1),1);
assert.equal(await broker.transfer({kind:"d3d9TextureFilterLimit"}),8);
assert.equal(created,1);
assert.equal(messages.at(-1).fullscreen,false);
resource=1;
assert.equal(await send(1,{pid:72,resource:0}),invalid);
assert.equal(await send(4,{tid:91}),lost);
assert.equal(await send(7,{pid:45}),lost);
assert.equal(await send(6,{hwnd:999}),lost);
broker.release(42,99);
assert.equal(await send(8,{vertexToken:23,bytes:new Uint8Array(1)}),23);
for (const command of [2,3,5,9,19,20,21,23,24]) assert.equal(await send(command),0);
assert.equal(await broker.transfer({...owner,resource,kind:"graphicsTestD3D9ColorWrite"}),0);
assert.equal(messages.length,1);
resizeDuringTransfer=true;
assert.equal(await send(4),invalid);
assert.equal(await send(7),invalid);
assert.equal(frames.length,0);
resizeDuringTransfer=false;
assert.equal(await send(4),0);
assert.equal(frames.length,1);
assert.equal(await send(7,{color:16|4}),2);
assert.equal(messages.at(-1).fullscreen,true);
assert.equal(await send(4),lost);
resource=2;
assert.equal(await send(6),0);
assert.deepEqual(released,[2]);
resource=0;
assert.equal(await send(1,{color:16}),3);
assert.equal(messages.at(-1).fullscreen,true);
resource=3;
assert.equal(await send(7,{color:8}),4);
assert.equal(messages.at(-1).fullscreen,false);
resource=4;
retire=()=>broker.release(owner.pid,owner.tid);
assert.equal(await send(4),lost);
assert.equal(messages.at(-1).command,6);
assert.equal(frames.length,1);
assert.deepEqual(released,[2,4]);
assert.equal(await send(5),lost);
console.log("D3D9 keeps draws local and revalidates owner, surface epoch and resource on presentation and reset");
