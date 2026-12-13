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
  const uploads=[];
  const noop=()=>{};
  const device={
    createShaderModule:noop,createRenderPipeline:()=>({getBindGroupLayout:noop}),
    createBuffer:noop,createTexture:()=>({createView:noop,destroy:noop}),createBindGroup:noop,
    createCommandEncoder:()=>({finish:noop,beginRenderPass:()=>({setPipeline:noop,setBindGroup:noop,draw:noop,end:noop})}),
    queue:{writeTexture:(_,data)=>uploads.push([...data]),writeBuffer:noop,submit:noop},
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
  } finally {
    [globalThis.GPUBufferUsage,globalThis.GPUTextureUsage]=usage;
  }
});
