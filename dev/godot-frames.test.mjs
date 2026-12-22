// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import {test} from "node:test";
import {runInNewContext} from "node:vm";
import {frameSummary,installFrameMeter,measurementMs} from "./godot-frames.mjs";

test("measuring requires a project launch, a positive duration and a disposable port",()=>{
  assert.equal(measurementMs({play:true,port:"4173"}),undefined);
  assert.equal(measurementMs({play:true,measure:"1.25",out:"tmp"}),1250);
  for (const measure of ["", "0", "-1", "NaN", "1e400", "30 seconds"])
    assert.throws(()=>measurementMs({play:true,measure}),/positive/);
  assert.throws(()=>measurementMs({measure:"1"}),/--play/);
  assert.throws(()=>measurementMs({play:true,out:"tmp"}),/--measure/);
  assert.throws(()=>measurementMs({play:true,measure:"2",port:"4173"}),/--port/);
  assert.throws(()=>measurementMs({play:true,measure:"2",out:" "}),/directory/);
});

test("only successful first draws of WebGPU bitmaps count, including offscreen destinations",()=>{
  class Canvas {
    getContext(type) { return this.valid===false ? null : {type}; }
    transferToImageBitmap() { return {}; }
  }
  class Surface {
    drawImage(bitmap,x) {
      if (!x) throw Error("draw failed");
      this.bitmap=bitmap;
      return x;
    }
  }
  class Layer { drawImage(image) { this.image=image; } }
  const window={};
  let t=0;
  runInNewContext("("+installFrameMeter+")()",{
    window,performance:{now:()=>++t},OffscreenCanvas:Canvas,
    CanvasRenderingContext2D:Surface,OffscreenCanvasRenderingContext2D:Layer,
  });
  const canvas=new Canvas(),dst=new Surface(),layer=new Layer();
  assert.equal(canvas.getContext("2d").type,"2d");
  dst.drawImage(canvas.transferToImageBitmap(),1);
  const gpu=new Canvas();
  gpu.valid=false;
  assert.equal(gpu.getContext("webgpu"),null);
  layer.drawImage(gpu.transferToImageBitmap());
  gpu.valid=true;
  assert.equal(gpu.getContext("webgpu").type,"webgpu");
  const b=gpu.transferToImageBitmap();
  assert.throws(()=>dst.drawImage(b,0),/draw failed/);
  assert.deepEqual([...window.godotFrames],[]);
  assert.equal(dst.drawImage(b,7),7);
  assert.equal(dst.bitmap,b);
  layer.drawImage(b);
  const frame=gpu.transferToImageBitmap();
  layer.drawImage(frame);
  dst.drawImage(frame,2);
  assert.equal(layer.image,frame);
  assert.deepEqual([...window.godotFrames],[1,2]);
});

test("the frame window excludes import, startup draws and replies past the deadline",()=>{
  const summary=frameSummary([0,24,100,5000,5099,5100,5120,5180,5190,5200,5800],50,100);
  assert.deepEqual(summary,{importMs:50,firstFrameMs:100,startMs:5100,durationMs:100,
    count:4,perSecond:40,medianGapMs:20,p95GapMs:60,frames:[5100,5120,5180,5190]});
  assert.equal(frameSummary([100],35,1000).count,0);
  assert.equal(frameSummary([100,5100],35,1000).p95GapMs,null);
  assert.throws(()=>frameSummary([10],35,10),/No WebGPU/);
});
