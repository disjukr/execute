// SPDX-License-Identifier: MIT
import assert from 'node:assert/strict';
import test from 'node:test';
import { decodeCompositionEffect } from './composition-effects.js';

// Two passes with a backdrop copy, hard-edge blur and a bound color.
function fixture() {
  const bytes=[];
  const words=(...values)=>{
    for (const n of values) bytes.push(n&255,n>>>8&255,n>>>16&255,n>>>24);
  };
  const node=(guid,...refs)=>{
    bytes.push(...Buffer.from(guid,'hex'));
    words(0, refs.length/2,...refs);
    bytes.push(0,0);
  };
  words(1);
  bytes.push(0,0,0,0,0);
  words(2, 1,0,0);
  bytes.push(0);
  words(3,1,2,3,0);
  bytes.push(0);
  words(4);
  node('519ffc48acf6f1488b583b28ac46f76d',2,0);
  words(10);
  node('696deb1fe62fc94a8c581d7f93e7a6a5',3,0);
  const sigma=bytes.length+4;
  words(0,0x41f00000,1,1);
  node('203cc26169ae8e4d94cf50078df638f2');
  words(0,0,0,0x3f800000);
  node('7bb7c581f813dd4cad20c890547ac65d',1,1,1,2);
  const mode=bytes.length;
  words(22, 1,2,0,70,10);
  return {program:Uint8Array.from(bytes),inputs:[{backdrop:true}],colors:[],sigma,mode};
}

test('resolve pass outputs and per-brush flood bindings',()=>{
  const effect=fixture();
  const original=decodeCompositionEffect(effect);
  assert.deepEqual(original,[
    {type:'composite',refs:[-1],mode:10},
    {type:'blur',refs:[0],sigma:30,optimization:1,border:1},
    {type:'flood',refs:[],color:[0,0,0,1]},
    {type:'blend',refs:[1,2],mode:22},
  ]);
  effect.colors=[[1,0.5,0,1]];
  assert.deepEqual(decodeCompositionEffect(effect)[2].color,effect.colors[0]);
  assert.deepEqual(original[2].color,[0,0,0,1]);
  effect.colors[0][0]=NaN;
  assert.equal(decodeCompositionEffect(effect),null);
});

test('reject partial, cyclic, unsupported or unbounded effect programs',()=>{
  const effect=fixture();
  const {program,sigma,mode}=effect;
  for (let i=0;i<program.length;i++)
    assert.equal(decodeCompositionEffect({...effect,program:program.subarray(0,i)}),null);
  for (const [offset,value] of [[9,33],[sigma,0x7f800000],[mode,99],[mode-6,3]]) {
    const copy=program.slice();
    new DataView(copy.buffer).setUint32(offset,value,true);
    assert.equal(decodeCompositionEffect({...effect,program:copy}),null);
  }
});
