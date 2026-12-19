// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {streamFrame,streamTiming} from "./chrome-stream.mjs";

function windowPixels(frame,y=235,width=1036) {
  const height=640,pixels=new Uint8Array(width*height*4).fill(128);
  const x0=Math.round((width-800)/2)+168;
  function paint(i,top,white) {
    for (let row=0;row<10;row++) {
      const at=4*((y+(top ? 0 : 10)+row)*width+x0+14*i);
      pixels.fill(white ? 230 : 18,at,at+56);
    }
  }
  for (let i=0;i<16;i++) {
    const on=i===0 || i===15 || (i>=2 && i<=13 && ((frame>>(i-2))&1)!==0);
    paint(i,true,on);
    paint(i,false,!on);
  }
  return {pixels,paint,read:()=>streamFrame(pixels,width,height)};
}

test("the guest video clock survives different heading heights and compression",()=>{
  for (const frame of [0,1,240,1023,1024,1440,2160,2303])
    assert.equal(windowPixels(frame,189+frame%96,999+frame%40).read(),frame);
});

test("reject blank windows, broken guards, incomplete cells and impossible frame numbers",()=>{
  const blank=windowPixels(0);
  blank.pixels.fill(0);
  assert.equal(blank.read(),undefined);
  for (const i of [0,1,14,15]) {
    const damaged=windowPixels(2131);
    damaged.paint(i,true,i===1 || i===14);
    damaged.paint(i,false,i===0 || i===15);
    assert.equal(damaged.read(),undefined);
  }
  const torn=windowPixels(1);
  torn.paint(2,false,true);
  assert.equal(torn.read(),undefined);
  assert.equal(windowPixels(2304).read(),undefined);
});

test("audio alone, stale pictures and delayed frames cannot satisfy a video checkpoint",()=>{
  const pcm={cycles:440*60,nonzero:59*48000,rate:48000};
  const read=(frame,p=pcm)=>streamTiming(frame,p,60);
  assert.deepEqual(read(1446),{frame:1446,pictureSeconds:60.25,audioSeconds:60});
  for (const frame of [0,undefined,1.5,240,1512,2304]) assert.equal(read(frame),undefined);
  assert.equal(read(1440,{...pcm,nonzero:0}),undefined);
  assert.equal(read(1440,{...pcm,rate:0}),undefined);
  assert.equal(read(1440,{...pcm,cycles:49*440}),undefined);
  assert.throws(()=>read(1584,{...pcm,cycles:66*440}),/matching guest video frame/);
});
