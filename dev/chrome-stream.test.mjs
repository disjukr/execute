// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {runInNewContext} from "node:vm";
import {monitorStream,streamFrame,streamPresentation,streamTiming} from "./chrome-stream.mjs";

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

test("the guest frame observer records only the latest complete repaint at each animation tick",()=>{
  class HTMLCanvasElement {
    width=1034;
    height=737;
    getContext() { return context; }
  }
  const canvas=new HTMLCanvasElement(),document={activeElement:canvas};
  const context=Object.create({putImageData(image){ return image.data; }});
  const window={chromeProbe:{pcm:{cycles:0}}};
  canvas.parentElement={querySelectorAll:()=>[canvas]};
  const draws=[],tick=ms=>{
    window.chromeProbe.pcm.cycles=ms;
    for (const fn of draws.splice(0)) fn();
  };
  runInNewContext("("+monitorStream.toString()+")(frame=>frame)",{
    HTMLCanvasElement,document,window,MutationObserver:class { observe(){} disconnect(){} },
    performance:{now:()=>window.chromeProbe.pcm.cycles},
    requestAnimationFrame:fn=>draws.push(fn),
  });
  const put=(data,x=0)=>context.putImageData({width:1034,height:737,data},x,0);
  assert.equal(put(11),11);
  put(13);
  assert.equal(draws.length,1);
  tick(100);
  put(13);
  tick(120);
  put(15);
  put(undefined);
  tick(130);
  put(16,6);
  tick(140);
  put(17);
  document.activeElement=null;
  tick(170);
  document.activeElement=canvas;
  put(19);
  tick(200);
  assert.deepEqual(structuredClone(window.stopStreamMonitor()),{
    draws:7,valid:6,entries:[[13,100,100],[19,200,200]],
  });
  assert.equal(Object.hasOwn(context,"putImageData"),false);
  put(20);
  assert.equal(draws.length,0);
});

test("sample the composited clock once per tick, even after a software repaint",()=>{
  const width=1034,height=737;
  let pixels,reads=0,now=0;
  const context=Object.create({
    drawImage(source){ pixels=source.pixels; },
    putImageData(image){ pixels=image.data; },
    getImageData(x,y,w,h) {
      reads++;
      assert.deepEqual([x,y,w,h],[292,165,211,160]);
      const data=new Uint8Array(w*h*4);
      for (let i=0;i<h;i++) {
        const offset=4*((y+i)*width+x);
        data.set(pixels.subarray(offset,offset+4*w),i*w*4);
      }
      return {data};
    },
  });
  class HTMLCanvasElement {
    get width(){ return width; }
    get height(){ return height; }
    getContext(){ return context; }
  }
  const canvas=new HTMLCanvasElement(),document={activeElement:canvas};
  const window={chromeProbe:{pcm:{cycles:12}}};
  let refresh,disconnected=false;
  const child=Object.create(Object.getPrototypeOf(context));
  const target={width:881,height:449,getContext:()=>child};
  const targets=[canvas];
  context.canvas=canvas;
  child.canvas=target;
  canvas.parentElement={querySelectorAll:()=>targets,contains:t=>targets.includes(t)};
  class MutationObserver {
    constructor(listener) { refresh=listener; }
    observe(){}
    disconnect(){ disconnected=true; }
  }
  const samples=[],tick=()=>{
    now+=20;
    for (const fn of samples.splice(0)) fn();
  };
  runInNewContext("("+monitorStream.toString()+")(readFrame,windowPixels)",{
    MutationObserver,windowPixels:(root,...area)=>context.getImageData(...area).data,
    readFrame:streamFrame,HTMLCanvasElement,document,window,performance:{now:()=>now},
    requestAnimationFrame:fn=>samples.push(fn),
  });
  const draw=(n,x=0)=>context.drawImage({width,height,pixels:windowPixels(n,292,width).pixels},x,0);
  draw(1,3);
  tick();
  draw(2);
  draw(3);
  tick();
  draw(4);
  context.putImageData({width,height,data:windowPixels(5,211,width).pixels},0,0);
  tick();
  draw(6);
  document.activeElement=null;
  tick();
  document.activeElement=canvas;
  targets.push(target);
  refresh();
  child.drawImage({width:881,height:449,pixels:windowPixels(7,281,width).pixels},0,0);
  tick();
  targets.pop();
  refresh();
  assert.equal(Object.hasOwn(child,"drawImage"),false);
  draw(8);
  const result=window.stopStreamMonitor();
  tick();
  assert.equal(disconnected,true);
  assert.equal(reads,2);
  assert.deepEqual(structuredClone(result),{
    draws:7,valid:3,entries:[[3,40,12],[5,60,12],[7,100,12]],
  });
  assert.equal(Object.hasOwn(context,"drawImage"),false);
});

test("guest window measurements use distinct frames, host time and the tone clock",()=>{
  const entries=[[0,200,0],[12,900,330],[24,1200,440],[12,1450,660],[48,2200,880]];
  const trace={draws:10,valid:7,entries};
  assert.deepEqual(streamPresentation(trace),{
    draws:10,valid:7,distinct:4,first:0,last:48,durationMs:2000,fps:1.5,
    halfSecondGaps:2,maxGapMs:750,p95GapMs:700,medianAudioLeadMs:0,p95AudioLeadMs:250,
  });
  for (const change of [{entries:[]},{entries:entries.slice(0,1)},{valid:1},{draws:2},
      {entries:[entries[1],entries[0]]},{entries:[entries[1],[25,1200,30]]},
      {entries:[[0,200,0],[0,800,12]]},{entries:[entries[0],[2304,500,440]]}])
    assert.throws(()=>streamPresentation({...trace,...change}),/guest/);
});
