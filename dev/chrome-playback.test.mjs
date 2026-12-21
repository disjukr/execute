// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {MissingPicture,monitorTone,playbackButton,playbackError,playbackMotion,playbackTrack,playerReady,retryUnplayedVideo,watchPlaybackError} from "./chrome-playback.mjs";

test("a playback error needs the exclamation, surrounding ring and adjacent message",()=>{
  const width=1034,height=737,pixels=new Uint8ClampedArray(width*height*4);
  const paint=(x,y,value)=>pixels.fill(value,4*(y*width+x),4*(y*width+x)+3);
  const read=()=>playbackError(pixels,width,height);
  pixels.fill(40);
  assert.equal(read(),false);
  for (let j=-40;j<=40;j++) for (let i=-40;i<=40;i++) {
    const r=i*i+j*j;
    if (r>=32**2 && r<=40**2) paint(113+i,338+j,191);
  }
  assert.equal(read(),false);
  for (let y=316;y<360;y++) for (let x=178;x<470;x+=4) paint(x,y,238);
  assert.equal(read(),false);
  for (let y=-20;y<20;y++) for (let x=-4;x<=4;x++)
    if (y<4 || y>=12) paint(113+x,338+y,191);
  assert.equal(read(),true);
  for (let y=316;y<360;y++) for (let x=178;x<470;x+=4) paint(x,y,40);
  assert.equal(read(),false);
  assert.equal(playbackError(pixels,840,height),false);
});

test("the player error must persist for three seconds without new audio",()=>{
  const failed=watchPlaybackError();
  const sample=(ms,nonzero,playerError=true)=>failed({pcm:{nonzero},playerError},ms);
  assert.equal(sample(200,77),false);
  assert.equal(sample(3400,88),false);
  assert.equal(sample(4400,88,false),false);
  assert.equal(sample(6900,88),false);
  assert.equal(sample(9899,88),false);
  assert.equal(sample(9900,88),true);
});

const black=new Array(700).fill(0);
const pattern=black.map((_,i)=>i%2 ? 170 : 40);
const shifted=pattern.map(x=>210-x);
const rate=48000;

test("the play button can move while the recommendations column loads",()=>{
  const width=1034,height=737;
  const pixels=new Uint8ClampedArray(width*height*4);
  function button(x,y,hovered) {
    for (let j=-22;j<=22;j++) for (let i=-31;i<=31;i++) {
      const white=i>=-7 && i+2*Math.abs(j)<=10;
      pixels.set(white ? [255,255,255,255] : hovered ? [255,0,51,255] : [26,26,26,255],
        4*((y+j)*width+x+i));
    }
  }
  const read=()=>playbackButton(pixels,width,height);
  pixels.fill(255);
  assert.equal(read(),undefined);
  button(714,380,true);
  assert.equal(read(),undefined);
  for (const x of [342,326,316]) for (const hovered of [true,false]) {
    pixels.fill(255);
    button(x,380,hovered);
    const hit=read();
    assert.ok(hit && Math.abs(hit.x-x)<4 && Math.abs(hit.y-380)<3);
    assert.equal(hit.hovered,hovered);
    button(x,308,false);
    assert.equal(read(),undefined);
  }
  assert.equal(playbackButton(pixels,550,360),undefined);
});

test("record host time only for non-silent stereo packets",async()=>{
  const {runInNewContext}=await import("node:vm");
  let now=123;
  class AudioBufferSourceNode {
    start() { return true; }
  }
  const window={chromeProbe:{}},node=new AudioBufferSourceNode();
  runInNewContext("("+monitorTone.toString()+")(100)",{AudioBufferSourceNode,window,Date:{now:()=>now}});
  const send=value=>{
    node.buffer={numberOfChannels:2,sampleRate:48000,length:2,getChannelData:()=>[value,0]};
    assert.equal(node.start(),true);
  };
  const {pcm}=window.chromeProbe;
  send(0);
  assert.equal(pcm.firstSoundMs,undefined);
  send(0.5);
  now=260;
  send(-0.5);
  now=300;
  send(0);
  assert.equal(pcm.firstSoundMs,23);
  assert.equal(pcm.lastSoundMs,160);
  assert.equal(pcm.nonzero,2);
});

test("a focused player needs no scrollbar and must be unobstructed",()=>{
  const site={title:"Me at the zoo - YouTube - Chrome",play:{x:361,y:410,hovered:false},
    focused:true,edges:4422,popups:[]};
  assert.ok(playerReady(site));
  const poster={...site,edges:730};
  assert.equal(playerReady(poster,[{received:3200}]),false);
  assert.equal(playerReady(poster,[{received:92120}]),true);
  assert.equal(playerReady({...poster,focused:false},[{received:92120}]),false);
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

test("a full YouTube track needs matching elapsed and total digits across player layouts",()=>{
  const width=1034,height=737;
  for (const [left,right,y] of [[36,601,546],[28,660,584],[54,635,546],[38,619,546]]) {
    const pixels=new Uint8ClampedArray(width*height*4);
    const read=()=>playbackTrack(pixels,width,height);
    for (let x=left;x<=right;x++) for (let row=y-1;row<=y;row++)
      pixels.set([255,0,110,255],4*(row*width+x));
    const dot=(x,row,on)=>pixels.set(on ? [243,243,243,255] : [45,45,45,255],
      4*((y+25+row)*width+left+x));
    function clock(x,eight) {
      for (let row=0;row<10;row++) {
        for (let col=0;col<7;col++) {
          dot(x+116+col,row,!col || col===6 || !row || row===9);
          dot(x+134+col,row,!row || row===4 || row===9 || col>4 || (col<2 && (eight || row<4)));
        }
        dot(x+124,row,row===2 || row===3 || row===8 || row===9);
        dot(x+130,row,true);
        dot(x+129,row,row<3);
      }
    }
    assert.ok(read().trackEnd);
    assert.equal(read().clockMatch,undefined);
    clock(39,false);
    assert.equal(read().clockMatch,undefined);
    clock(0,true); // 0:18 / 0:19, the thumb has already reached the edge.
    assert.equal(read().clockMatch,undefined);
    clock(0,false);
    assert.equal(read().clockMatch.units,0);
    dot(134,8,true);
    assert.equal(read().clockMatch.units,1);
    assert.equal(playbackTrack(pixels,width,y+34).clockMatch,undefined);
    for (let i=0;i<10;i++) for (let j=115;j<=181;j++) dot(j,i,true);
    assert.equal(read().clockMatch,undefined);
  }
});
