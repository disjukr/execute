// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {playbackMotion} from "./chrome-playback.mjs";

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
