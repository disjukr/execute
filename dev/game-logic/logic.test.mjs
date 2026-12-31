// SPDX-License-Identifier: MIT
import {test} from "node:test";
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";

function load(name) {
  const input=readFileSync(new URL(name+".wat",import.meta.url));
  const bytes=execFileSync("wat2wasm",["-","-o","-"],{input,windowsHide:true});
  return new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports;
}

const ht=load("helltaker"),tm=load("trackmania");
test("Player.Update prioritizes horizontal input and checks will only on an accepted direction",()=>{
  for(const args of [[0,0,0,0],[1,1,0,0],[1,0,1,0],[1,0,0,1]])
    assert.deepEqual(ht.input(...args,0,1,1),[0,0,0,args[0]]);
  assert.deepEqual(ht.input(1,0,0,0,0,0,0),[0,0,0,1]);
  assert.deepEqual(ht.input(1,0,0,0,0,0,1),[2,0,1,0]);
  assert.deepEqual(ht.input(1,0,0,0,1,-1,1),[1,-1,0,0]);
  assert.deepEqual([ht.moveResult(0,0,0),ht.moveResult(1,0,0),
    ht.moveResult(0,1,1),ht.moveResult(0,1,0)],[0,1,2,3]);
});

test("Waiter and Hurt can resume in either order",()=>{
  assert.deepEqual(ht.spike(1,0),[0,0]);
  for(const args of [[0,0],[0,1],[1,1]]) assert.deepEqual(ht.spike(...args),[1,1]);
  assert.equal(ht.minusWill(-2147483648),2147483647);
  for(let w=-2;w<=55;w++) {
    const next=w>0 && w<50?w-1:w;
    assert.equal(ht.minusWill(w),w<50?w-1:w);
    assert.deepEqual(ht.waiterResume(w,0,0),[next,Math.fround(0.2)]);
    assert.deepEqual(ht.waiterResume(w,0,1),[next,0]);
    assert.deepEqual(ht.spiked(w),[next,0.5]);
    const both=[w>0 && w<50?Math.max(0,w-2):w,0.5];
    assert.deepEqual(ht.waiterResume(...ht.spiked(w),0),both);
    assert.deepEqual(ht.spiked(ht.waiterResume(w,0,0)[0]),both);
  }
});

test("vehicle callback extracts two vectors and copies only the observed ranges",()=>{
  const mem=new Uint8Array(tm.memory.buffer);
  for(const [fn,src,dst,len,clear] of [[tm.takeVectors,0x818,4096,24,true],
    [tm.afterContactsHeader,0x3a0,0x2f8,168,false],[tm.afterContactsEntry,0x1d0,0x16c,100,false]]) {
    for(let i=0;i<mem.length;i++) mem[i]=(i*17+3)%251;
    const expected=mem.slice();
    expected.copyWithin(dst,src,src+len);
    if(clear) expected.fill(0,src,src+len);
    fn(0,4096);
    assert.deepEqual(mem,expected);
  }
});

test("overlap includes touching boxes and rejects in z,y,x order",()=>{
  const v=new Float32Array(tm.memory.buffer);
  v.set([0,0,0,1,1,1,2,2,2,1,1,1]);
  assert.equal(tm.separation(0,24),-1);
  for(let i=0;i<3;i++) {
    v[i+6]=-3;
    assert.equal(tm.separation(0,24),i);
  }
});

test("plane short circuit, equality and binary32 rounding",()=>{
  const v=new Float32Array(tm.memory.buffer);
  v.set([0,1,0,-2,0,1,0]);
  assert.deepEqual(tm.plane(0,16,65536),[0,-1]);
  v[5]=3;
  for(const speed of [0,0.5,1,2]) {
    v.set([0,-speed,0],7);
    assert.deepEqual(tm.plane(0,16,28),[speed>=1?2:1,1]);
  }
  const f=Math.fround;
  let seed=7;
  for(let i=0;i<4096;i++) {
    for(let j=0;j<10;j++) {
      seed=(Math.imul(seed,1664525)+1013904223)>>>0;
      v[j]=seed/2**27-16;
    }
    const dot=k=>f(f(f(v[1]*v[k+1])+f(v[0]*v[k]))+f(v[2]*v[k+2]));
    const d=f(dot(4)+v[3]);
    assert.deepEqual(tm.plane(0,16,28),[d<0?0:-dot(7)>=d?2:1,d]);
  }
});

test("projected face distinguishes degenerate, outside, edge and reversed orientation",()=>{
  assert.equal(tm.face(1,1,2,2,0,0,10,1),-1);
  for(const [x,y,out] of [[-1,0,0],[0,1,1],[0.75,0.25,1],[1,1,0],[10,1,-1]]) {
    assert.equal(tm.face(1,0,0,1,x,y,10,1),out);
    assert.equal(tm.face(0,1,1,0,x,y,10,1),out);
  }
});

test("Advance resolves absolute and relative build indices",()=>{
  assert.deepEqual([-3,-2,-1,0,4].map(n=>ht.advance(7,n)),[6,7,8,0,4]);
});

const boot=load("opening");
test("opening engine path updates both channels and reads one or two bytes",()=>{
  const a=new Float32Array(boot.memory.buffer);
  const b=new Uint8Array(boot.memory.buffer);
  for(const n of [2,4])for(let offset=0;offset<8;offset++)for(let width=1;width<=16-offset;width++){
    a.set([1,2,3,4,0.5,-0.25,-1,0.5]);
    b.set([0xf3,0x9b],32);
    assert.equal(boot.channels(n,offset,width),(0x9bf3>>>offset)&((1<<width)-1));
    assert.deepEqual([...a.slice(0,4)],n===2?[1.5,2,2.75,4]:[1.5,1,2.75,4.5]);
  }
});
test("record stride, first match, small copies and delayed first turn",()=>{
  const a=new BigUint64Array(boot.memory.buffer);
  a[3]=4n;a[8]=7n;a[13]=7n;
  assert.equal(boot.scan(3,7n),1);
  assert.equal(boot.scan(3,5n),3);
  boot.copy(128,24,8);
  assert.equal(a[16],4n);
  assert.deepEqual(boot.starter(0),[0,1]);
  assert.deepEqual(boot.starter(1),[0,0]);
});
