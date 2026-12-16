// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { runInNewContext } from "node:vm";
import { createSoloDriver } from "./trackmania-solo.mjs";

async function drive(frames,steer,skipFrame) {
  const events=[],report={};
  const drawImage=()=>{};
  const ctx=Object.create({drawImage});
  ctx.globalCompositeOperation="copy";
  const canvas={width:800,height:600,isConnected:true,getContext:()=>ctx};
  let now=0;
  const page={ImageBitmap:class {},performance:{now:()=>now},document:{querySelector:()=>canvas}};
  page.window=page;
  async function call(method,params) {
    if (method==="Runtime.evaluate") return {result:{value:runInNewContext(params.expression,page)}};
    assert.equal(method,"Input.dispatchKeyEvent");
    events.push([params.key,params.type]);
  }
  async function deliver() {
    for (let i=0;i<frames;i++) {
      now+=i<68 ? 250 : 50;
      ctx.drawImage({}); // Ignore canvas draws which are not game presents.
      ctx.drawImage(new page.ImageBitmap());
      await Promise.resolve();
    }
  }
  const driver=createSoloDriver(call,async()=>{},report,deliver,30000,steer);
  if (steer) page.drivePresented=n=>{ if (Number(n)!==skipFrame) driver.frame(Number(n)); };
  report.stages.opponents=1;
  const solo={timer:300,title:80,wheels:1000,speed:30,distance:8,road:Array(25).fill(0)};
  await driver.step({solo,ms:2,changed:100});
  await driver.step({solo,ms:3,changed:100});
  await driver.step({solo:{...solo,road:Array(25).fill(80)},ms:4,changed:100});
  await driver.release();
  assert.equal(ctx.drawImage,drawImage);
  assert.equal(page.stopDriveMeter,undefined);
  return {events,drive:report.drive};
}

test("the opening score excludes later changes in scene complexity",async()=>{
  const result=await drive(108,true);
  assert.equal(result.drive.frames,108);
  assert.deepEqual(result.drive.opening,{frames:68,elapsedMs:16750,fps:4,medianMs:250,p90Ms:250,worstMs:250});
  assert.ok(result.drive.fps>result.drive.opening.fps);
  assert.deepEqual(result.drive.steeringFrames,[11,19,21,27,51,57,68,72]);
  assert.equal(result.events.length,10);
});

test("an early stop releases the steering key and leaves the opening unscored",async()=>{
  const result=await drive(12,true);
  assert.deepEqual(result.events,[["ArrowUp","rawKeyDown"],["ArrowRight","rawKeyDown"],
    ["ArrowUp","keyUp"],["ArrowRight","keyUp"]]);
  assert.equal(result.drive.opening,undefined);
});

test("lost steering events invalidate the comparison",async()=>{
  await assert.rejects(drive(100,true,11),/Incomplete steering sequence/);
});

test("a straight drive does not require the CDP steering binding",async()=>{
  const result=await drive(100,false);
  assert.deepEqual(result.events,[["ArrowUp","rawKeyDown"],["ArrowUp","keyUp"]]);
  assert.equal(result.drive.opening,undefined);
});
