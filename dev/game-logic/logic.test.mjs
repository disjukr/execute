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

const ht=load("helltaker");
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

test("Advance resolves absolute and relative build indices",()=>{
  assert.deepEqual([-3,-2,-1,0,4].map(n=>ht.advance(7,n)),[6,7,8,0,4]);
});
