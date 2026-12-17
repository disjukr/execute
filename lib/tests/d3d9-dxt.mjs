import assert from "node:assert/strict";
import { wineDxtDecoder } from "../browser/graphics/dxt.js";

export function checkDxt(read) {
  const module=new WebAssembly.Module(read("assets/d3d9-dxt.wasm"));
  const decode=wineDxtDecoder(new WebAssembly.Instance(module));
  const rg=[0,248,224,7,228,0,0,0];
  const pixels=(bc,width,values)=>[...decode(bc,{width,height:1,bytes:Uint8Array.from(values)})];
  assert.deepEqual(pixels(1,4,rg),[255,0,0,255, 0,255,0,255, 170,85,0,255, 85,170,0,255]);
  assert.deepEqual(pixels(1,1,[0,0,255,255,3,0,0,0]),[0,0,0,0]);
  assert.deepEqual(pixels(2,2,[0xf3,0,0,0,0,0,0,0,...rg]),[255,0,0,51, 0,255,0,255]);
  assert.deepEqual(pixels(3,2,[170,32,8,0,0,0,0,0,...rg]),[255,0,0,170, 0,255,0,32]);
  const padded=Uint8Array.from([...rg,0x99,0x99,0x99,0x99,...rg]);
  const decoded=decode(1,{width:3,height:5,bytes:padded,bytesPerRow:12});
  assert.deepEqual([...decoded.subarray(4*3*4)],[255,0,0,255, 0,255,0,255, 170,85,0,255]);
  const blocks=new Uint8Array(512*512/2);
  blocks.set(rg,blocks.length-8);
  const large=decode(1,{width:512,height:512,bytes:blocks});
  assert.deepEqual([...large.subarray(-512*12-16,-512*12-12)],[255,0,0,255]);
}
