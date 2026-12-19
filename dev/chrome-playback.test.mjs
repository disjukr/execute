// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {playbackMotion,playbackTrack} from "./chrome-playback.mjs";

const black=new Array(700).fill(0);
const pattern=black.map((_,i)=>i%2 ? 170 : 40);
const shifted=pattern.map(x=>210-x);
const rate=48000;

test("playback requires fresh audio, visible detail and new pixels",()=>{
  const picture=(frame,n=7*rate)=>playbackMotion(frame,pattern,n,3*rate,7,12);
  assert.equal(picture(pattern),undefined);
  assert.equal(picture(black),undefined);
  assert.equal(picture(black.map(()=>128)),undefined);
  assert.equal(picture(black.map((x,i)=>i<36 ? 255 : x)),undefined);
  assert.equal(picture(shifted,7*rate-1),undefined);
  assert.equal(picture(shifted,NaN),undefined);
  assert.equal(playbackMotion(shifted,pattern,7*rate,6*rate+1,7,12),undefined);
  assert.deepEqual(picture(shifted),{moved:700,samples:700,audioSeconds:7});
});

test("late pictures cannot fill a missed interval",()=>{
  assert.throws(()=>playbackMotion(pattern,black,16*rate,0,2,7),/between 2 and 7/);
  assert.throws(()=>playbackMotion(shifted,pattern,12*rate,4*rate,7,12),/between 7 and 12/);
  assert.throws(()=>playbackMotion(black,shifted,18*rate,7*rate,12,18),/between 12 and 18/);
  assert.equal(playbackMotion(shifted,pattern,90*rate,70*rate,90,Infinity).audioSeconds,90);
});

test("the final position depends on the rendered player width and chapter gaps",()=>{
  const width=1034,height=737;
  const pixels=new Uint8ClampedArray(width*height*4);
  const read=()=>playbackTrack(pixels,width,height);
  function row(y,left,right) {
    for (let x=left;x<=right;x++) pixels.set([255,0,110,255],4*(y*width+x));
  }
  for (const y of [583,584]) {
    row(y,28,190);
    row(y,195,587);
    row(y,592,645);
  }
  assert.deepEqual(read(),{progress:610}); // 0:18 / 0:19
  for (const y of [583,584]) row(y,660,660);
  assert.equal(read().trackEnd,undefined);
  row(583,646,659);
  assert.equal(read().trackEnd,undefined);
  row(584,646,659);
  assert.deepEqual(read(),{progress:625,trackEnd:{left:28,right:660,y:584}});
  pixels.fill(0);
  for (const y of [545,546]) row(y,36,601);
  assert.deepEqual(read(),{progress:566,trackEnd:{left:36,right:601,y:546}});
  assert.equal(playbackTrack(pixels,width,546).trackEnd,undefined);
});
