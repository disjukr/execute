// SPDX-License-Identifier: MIT
import test from 'node:test';
import assert from 'node:assert/strict';
import {decodePaint,createPaintRenderer} from './d2d-renderer.js';

function packet(rect=[1,2,3,1],mask=[]) {
  const bytes=new Uint8Array(32+mask.length);
  new Float32Array(bytes.buffer,0,8).set([...rect,1,0,0,1]);
  bytes.set(mask,32);
  return bytes;
}
test('validate paint bounds, coverage size and integer mask origins',()=>{
  assert.ok(decodePaint(packet([0.5,-1,300,40])));
  assert.ok(decodePaint(packet(undefined,[0,127,255])));
  assert.equal(decodePaint(packet([0,0,0,0])),null);
  assert.equal(decodePaint(packet([0,0,NaN,1])),null);
  assert.equal(decodePaint(packet([0.5,2,3,1],[1,2,3])),null);
  assert.equal(decodePaint(packet(undefined,[0,127])),null);
  assert.equal(decodePaint(new Uint8Array(65537)),null);
});

test('identical glyph coverage is uploaded once across origin changes',()=>{
  const uploads=[],origins=[],offsets=[];
  let textures=0;
  const noop=()=>{};
  const device={
    createShaderModule:noop,createRenderPipeline:()=>({getBindGroupLayout:noop}),
    createSampler:noop,createBuffer:noop,createTexture:()=>{textures++;return {createView:noop,destroy:noop};},createBindGroup:noop,
    createCommandEncoder:()=>({finish:noop,beginRenderPass:()=>({setPipeline:noop,setBindGroup:noop,draw:noop,end:noop})}),
    queue:{writeTexture:({origin},data)=>{origins.push(origin);uploads.push([...data]);},
      writeBuffer:(_,offset,data)=>offsets.push(new Uint32Array(data.buffer)[11]),submit:noop},
  };
  const usage=[globalThis.GPUBufferUsage,globalThis.GPUTextureUsage];
  try {
    globalThis.GPUBufferUsage=globalThis.GPUTextureUsage={};
    const paint=createPaintRenderer(device);
    const target={width:64,height:48,gpuTexture:{createView:noop}};
    paint(target,decodePaint(packet(undefined,[10,20,30])));
    paint(target,decodePaint(packet([20,10,3,1],[10,20,30])));
    paint(target,decodePaint(packet(undefined,[10,21,30])));
    assert.deepEqual(uploads,[[10,20,30],[10,21,30]]);
    assert.deepEqual(origins,[[0,0],[3,0]]);
    assert.deepEqual(offsets,[0,0,3]);
    for(let i=0;i<18;i++) {
      const bytes=new Uint8Array(1024*60);
      bytes[0]=i;
      paint(target,decodePaint(packet([0,0,1024,60],bytes)));
    }
    assert.deepEqual(origins.at(-1),[0,0]);
    paint(target,decodePaint(packet(undefined,[10,20,30])));
    assert.deepEqual(origins.at(-1),[0,60]);
    assert.equal(offsets.at(-1),60*65536);
    assert.equal(textures,1);
  } finally {
    [globalThis.GPUBufferUsage,globalThis.GPUTextureUsage]=usage;
  }
});

test('validate BGRA image size, opacity and interpolation mode',()=>{
  const data=packet([1,1,20,10],new Array(8).fill(255));
  const view=new DataView(data.buffer);
  view.setUint32(16,2,true);
  view.setUint32(20,1,true);
  view.setFloat32(24,0.5,true);
  view.setUint32(28,1,true);
  assert.deepEqual(decodePaint(data,true).bitmap,{sw:2,sh:1,mode:1});
  assert.equal(decodePaint(data.subarray(0,39),true),null);
  view.setUint32(28,2,true);
  assert.equal(decodePaint(data,true),null);
  view.setUint32(28,0,true);
  view.setFloat32(24,NaN,true);
  assert.equal(decodePaint(data,true),null);
});

test('bitmap brush transmits cropped UVs and an explicit copy blend mode',()=>{
  const data=packet([2,1,8,12],new Array(24).fill(255));
  const view=new DataView(data.buffer);
  view.setUint32(16,2,true);
  view.setUint32(20,1,true);
  view.setFloat32(24,1,true);
  view.setUint32(28,258,true);
  const uv=[0.125,0.25,0.5,0.75];
  uv.forEach((n,i)=>view.setFloat32(32+i*4,n,true));
  const result=decodePaint(data,true);
  assert.deepEqual(result.bitmap,{sw:2,sh:1,mode:0,copy:true,uv});
  assert.equal(result.mask.length,8);
  assert.equal(decodePaint(data.subarray(0,40),true),null);
  view.setFloat32(44,Infinity,true);
  assert.equal(decodePaint(data,true),null);
});

test('live texture draws validate source size and reuse a binding without uploads',()=>{
  const data=packet([1,2,2,1],new Array(16).fill(0));
  const view=new DataView(data.buffer);
  view.setUint32(16,4,true);
  view.setUint32(20,2,true);
  view.setFloat32(24,1,true);
  view.setUint32(28,260,true);
  view.setFloat32(40,1,true);
  view.setFloat32(44,1,true);
  const noop=()=>{};
  const gpuTexture={createView:()=>view};
  const source={width:4,height:2,gpuTexture};
  const draw=decodePaint(data,true,source);
  assert.equal(draw.bitmap.texture,gpuTexture);
  assert.equal(draw.bitmap.invert,true);
  assert.equal(decodePaint(data,true),null);
  assert.equal(decodePaint(data,true,{...source,width:5}),null);
  assert.equal(decodePaint(data.subarray(0,44),true,source),null);
  view.setUint32(28,262,true);
  assert.equal(decodePaint(data,true,source),null);
  const bindings=[],blends=[];
  const device={
    createShaderModule:noop,createRenderPipeline:({fragment})=>{
      blends.push(fragment.targets[0].blend);
      return {getBindGroupLayout:noop};
    },
    createSampler:noop,createBuffer:noop,createBindGroup:({entries})=>bindings.push(entries[1].resource),
    createCommandEncoder:()=>({finish:noop,beginRenderPass:()=>({setPipeline:noop,setBindGroup:noop,draw:noop,end:noop})}),
    queue:{writeBuffer:noop,submit:noop},
  };
  const usage=globalThis.GPUBufferUsage;
  try {
    globalThis.GPUBufferUsage={};
    const paint=createPaintRenderer(device);
    const target={width:64,height:48,gpuTexture:{createView:noop}};
    paint(target,draw);
    paint(target,draw);
    assert.deepEqual(bindings,[view]);
    assert.deepEqual(blends.at(-1),{color:{srcFactor:'one-minus-dst',dstFactor:'one-minus-src-alpha'},
      alpha:{srcFactor:'zero',dstFactor:'one'}});
  } finally {
    globalThis.GPUBufferUsage=usage;
  }
});
