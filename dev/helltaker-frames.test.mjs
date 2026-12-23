// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {test} from "node:test";
import {measurementOptions,openingScene} from "./helltaker-frames.mjs";

test("the first-frame and interactive Helltaker measurements have distinct stop conditions",()=>{
  assert.deepEqual(measurementOptions({"first-frame":true}),{repeat:1,durationMs:0});
  assert.deepEqual(measurementOptions({repeat:"2",measure:"2.5"}),{repeat:2,durationMs:2500});
  for (const options of [{},{"first-frame":true,measure:"3"},{measure:"-1"},{measure:"Infinity"},
      {measure:"1",port:"4141"},{measure:"1",out:""},{measure:"3",repeat:"1.2"},{measure:"3",repeat:"0"}])
    assert.throws(()=>measurementOptions(options));
});

test("the intro, Enter prompt and portrait are distinct even when the frame count changes",()=>{
  const width=200,height=100;
  const pixels=new Uint8ClampedArray(width*height*4);
  const scene=()=>openingScene(pixels,width,height);
  const box=(x,y,w,h,r,g,b)=>{
    for (let j=y;j<y+h;++j) for (let i=x;i<x+w;++i)
      pixels.set([r,g,b,255],(j*width+i)*4);
  };
  assert.equal(scene(),undefined);
  box(60,70,72,1,255,255,255);
  assert.equal(scene(),undefined);
  box(98,82,4,2,255,40,40);
  assert.equal(scene(),"prompt");
  box(70,66,60,1,255,40,40);
  assert.equal(scene(),undefined);
  box(70,0,60,25,190,190,190);
  assert.equal(scene(),"dialogue");
});
