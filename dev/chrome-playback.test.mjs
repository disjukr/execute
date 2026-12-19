// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {MissingPicture,playbackMotion,playbackTrack,playerReady,retryUnplayedVideo} from "./chrome-playback.mjs";

const black=new Array(700).fill(0);
const pattern=black.map((_,i)=>i%2 ? 170 : 40);
const shifted=pattern.map(x=>210-x);
const rate=48000;

test("a focused player needs no scrollbar and must be unobstructed",()=>{
  const site={title:"Me at the zoo - YouTube - Chrome",play:{x:361,y:410,hovered:false},
    focused:true,edges:4422,popups:[]};
  assert.ok(playerReady(site));
  assert.ok(playerReady({...site,thumb:105,play:{...site.play,hovered:true}}));
  for (const change of [{title:"Loading"},{play:null},{edges:200},{popups:[{}]},{picker:{}},{focused:false}])
    assert.equal(playerReady({...site,...change}),false);
});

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
  assert.throws(()=>playbackMotion(pattern,black,7*rate,0,2,7),MissingPicture);
  assert.throws(()=>playbackMotion(pattern,black,16*rate,0,2,7),/between 2 and 7/);
  assert.throws(()=>playbackMotion(shifted,pattern,12*rate,4*rate,7,12),/between 7 and 12/);
  assert.throws(()=>playbackMotion(black,shifted,18*rate,7*rate,12,18),/between 12 and 18/);
  assert.equal(playbackMotion(shifted,pattern,90*rate,70*rate,90,Infinity).audioSeconds,90);
});

test("one retry is possible only on a stationary, unplayed and focused poster",()=>{
  const initial={title:"Test",player:pattern,play:{x:342,y:338}};
  const hovered={...initial,play:{...initial.play,hovered:true},focused:true,popups:[],
    pcm:{frames:0,nonzero:0},progress:0,player:pattern.map((v,i)=>i<18 ? 0 : v)};
  const retry=retryUnplayedVideo(initial,1000);
  assert.equal(retry(hovered,40000),false);
  assert.equal(retry(hovered,60999),false);
  assert.equal(retry(hovered,61000),true);
  assert.equal(retry(hovered,121000),false);
  for (const change of [{play:initial.play},{play:{...hovered.play,x:343}},{focused:false},
      {popups:[{}]},{picker:{}},{progress:7},{player:shifted},{player:null}]) {
    const fresh=retryUnplayedVideo(initial,0);
    assert.equal(fresh(hovered,30000),false);
    assert.equal(fresh({...hovered,...change},60100),false);
    assert.equal(fresh(hovered,60200),false);
    assert.equal(fresh(hovered,70200),true);
  }
  const silent=retryUnplayedVideo(initial,0);
  for (let i=1;i<=62;i++)
    assert.equal(silent({...hovered,pcm:{nonzero:0,frames:i*960}},i*1000),false);
  const primed={...hovered,pcm:{nonzero:0,frames:59520}};
  assert.equal(silent(primed,71999),false);
  assert.equal(silent(primed,72000),true);
  assert.equal(silent(primed,120000),false);
  for (const change of [{pcm:{frames:1,nonzero:1}},{title:"Other"}]) {
    const fresh=retryUnplayedVideo(initial,0);
    assert.equal(fresh({...hovered,...change},1),false);
    assert.equal(fresh(hovered,60000),false);
    assert.equal(fresh(hovered,120000),false);
  }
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
