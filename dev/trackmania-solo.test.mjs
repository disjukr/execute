// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { runInNewContext } from "node:vm";
import { createDriveKeys } from "./trackmania-clock.mjs";
import { fixedInputs, createSoloDriver, sampleSolo, SoloDriveError } from "./trackmania-solo.mjs";

async function drive(frames,steer,skipFrame,intervals,prompt=false,shots=[],fixed) {
  const events=[],report={};
  const drawImage=()=>{};
  const ctx=Object.create({drawImage});
  ctx.globalCompositeOperation="copy";
  const canvas={width:800,height:600,isConnected:true,getContext:()=>ctx,getBoundingClientRect:()=>({})};
  const data=new Uint8Array(790*503*4);
  if (prompt) {
    data.fill(55);
    data.fill(230,265*790*4,275*790*4);
    data.fill(230,298*790*4,310*790*4);
  }
  const scratch={clearRect(){},drawImage,getImageData:()=>({data})};
  let now=0;
  const page={ImageBitmap:class {},performance:{now:()=>now},document:{querySelector:()=>canvas}};
  page.soloSample={getContext:()=>scratch};
  page.window=page;
  let keys;
  if (fixed) {
    const clock=page.driveClock=new Int32Array(new SharedArrayBuffer(4*(5+fixedInputs().length)));
    keys=createDriveKeys(clock,fixedInputs(),event=>{ if (!fixed.rejected) keys.accepted(event); });
    let index=0;
    page.raceHud=()=>{
      const i=index++;
      clock[1]=100+i;
      if (i===37 && fixed.tick!==undefined) clock[1]=fixed.tick;
      if (i===37 && fixed.stall) clock[2]=1;
      keys.present();
      const hud={timeMs:1600+i*40,speed:95,distance:fixed.stopped ? 20 : 20+i};
      return i===37 ? {...hud,...fixed,tick:clock[1]} : hud;
    };
  }
  async function call(method,params) {
    if (method==="Runtime.evaluate") {
      const value=runInNewContext(params.expression,page);
      if (fixed && page.driveClock[0]===1) page.drivePhase=fixed.phaseMs??3;
      return {result:{value}};
    }
    assert.equal(method,"Input.dispatchKeyEvent");
    keys?.key({vk:params.windowsVirtualKeyCode,flags:params.type==="keyUp"?3:1});
    events.push([params.key,params.type]);
  }
  let pass=0;
  async function deliver(ms,_,options) {
    if (ms===400) return; // Delete key hold
    for (let i=0;i<frames;i++) {
      now+=i<68 ? (intervals?.[pass] ?? 250) : 50;
      ctx.drawImage({}); // Ignore canvas draws which are not game presents.
      ctx.drawImage(new page.ImageBitmap());
      await Promise.resolve();
    }
    options.signal?.throwIfAborted();
  }
  const driver=createSoloDriver(call,async name=>shots.push(name),report,deliver,30000,steer,intervals?.length,!!fixed);
  if (steer) page.drivePresented=n=>{ if (Number(n)!==skipFrame) driver.frame(Number(n)); };
  report.stages.opponents=1;
  const solo={timer:300,title:80,wheels:1000,speed:30,distance:8,road:Array(25).fill(0)};
  let ms=2;
  for (;pass<(intervals?.length ?? 1);pass++) {
    if (pass) {
      const count=events.length;
      await driver.step({solo,ms:ms++,changed:100}); // Still moving after Delete.
      assert.equal(events.length,count);
      assert.equal(driver.complete,false);
    }
    await driver.step({solo:{...solo,distance:0},ms:ms++,changed:100});
    await driver.step({solo,ms:ms++,changed:100});
    await driver.step({solo:{...solo,road:Array(25).fill(80)},ms:ms++,changed:100});
  }
  if (fixed) assert.equal(page.driveClock[0],0);
  assert.equal(driver.complete,true);
  await driver.release();
  assert.equal(ctx.drawImage,drawImage);
  assert.equal(page.stopDriveMeter,undefined);
  return {events,shots,...report};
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

test("restarts keep the first start time, isolate inputs and score only the same 68 frames",async()=>{
  const result=await drive(92,true,undefined,[250,100,200]);
  assert.equal(result.stages.start,2);
  assert.deepEqual(result.openings.map(r=>r.start),[2,6,10]);
  assert.deepEqual(result.openings.map(r=>r.opening.fps),[4,10,5]);
  assert.equal(result.medianOpeningFps,5);
  for (const run of result.openings) {
    assert.equal(run.frames,80);
    assert.deepEqual(run.steeringFrames,[11,19,21,27,51,57,68,72]);
  }
  assert.deepEqual(result.events.filter(([key])=>key==="Delete"),[
    ["Delete","rawKeyDown"],["Delete","keyUp"],["Delete","rawKeyDown"],["Delete","keyUp"],
  ]);
  assert.deepEqual(result.shots.filter(s=>s.startsWith("driven")),["driven","driven-2","driven-3"]);
});

test("a partial final turn cannot be counted as a complete start",async()=>{
  await assert.rejects(drive(71,true,undefined,[200,200]),/Incomplete A01 start 1/);
});

test("a graphics prompt over the race invalidates an otherwise complete interval",async()=>{
  const shots=[];
  await assert.rejects(drive(80,true,undefined,[200],true,shots),
    error=>error instanceof SoloDriveError && /graphics quality prompt/.test(error.message));
  assert.equal(shots.at(-1),"quality-prompt");
});

test("the offline click tracks two buttons as the explanation changes height",async()=>{
  const rect={x:10,y:15,width:1580,height:1006};
  for (const y of [276,283]) {
    const data=new Uint8Array(790*503*4).fill(56);
    const scratch={clearRect(){},drawImage(){},getImageData:()=>({data})};
    const page={window:{soloSample:{getContext:()=>scratch}},rect};
    const sample=()=>runInNewContext("("+sampleSolo.toString()+")({},rect)",page);
    const button=x=>{
      for (let j=y;j<y+14;j++) data.fill(222,(790*j+x)*4,(790*j+x+140)*4);
    };
    button(417);
    assert.equal(sample().offlineY,0);
    button(231);
    const solo=sample();
    const events=[];
    const driver=createSoloDriver(async(_,e)=>events.push(e),async()=>{},{},async()=>{});
    await driver.step({solo,ms:3800});
    await driver.step({solo,ms:4300});
    assert.equal(events.at(-1).type,"mouseReleased");
    assert.ok(events.at(-1).x>rect.x+rect.width/2);
    assert.equal(events.at(-1).y,rect.y+2*(y+7));
    data.fill(0,199*790*4,267*790*4);
    assert.equal(sample().offlineY,0);
  }
});

test("solo waits for the no-opponent highlight and rejects a medal on the grid",async()=>{
  const canvas={width:1264,height:805},rect={x:0,y:0,width:1264,height:805};
  const bytes=new Uint8ClampedArray(790*503*4);
  const ctx={drawImage(){},clearRect(){},getImageData:()=>({data:bytes})};
  const page={window:{soloSample:{getContext:()=>ctx}},canvas,rect};
  const sample=()=>runInNewContext("("+sampleSolo.toString()+")(canvas,rect)",page);
  function fill(x,y,w,h,color) {
    for (let j=y;j<y+h;j++) for (let i=x;i<x+w;i++) bytes.set(color,4*(790*j+i));
  }
  fill(274,125,235,15,[15,150,10]);
  fill(363,296,102,31,[60,60,60]);
  const report={},events=[];
  const driver=createSoloDriver(async(_,e)=>events.push(e),async()=>{},report,async()=>{},
    300000,true,1,true);
  report.stages.ready=3000;
  const solo=sample();
  assert(solo.rivals && !solo.noneSelected);
  await driver.step({solo,ms:5000});
  await driver.step({solo,ms:5500});
  assert.deepEqual(events.map(e=>e.type),["mouseMoved"]);
  assert.equal(report.stages.opponents,undefined);
  fill(370,298,10,5,[5,200,20]);
  const selected=sample();
  assert(selected.rivals && selected.noneSelected);
  await driver.step({solo:selected,ms:9000});
  assert.equal(report.stages.opponents,9000);
  assert(events.some(e=>e.type==="mousePressed"));
  fill(10,10,27,19,[235,215,160]);
  const grid={...sample(),rivals:false,timer:255,title:80,wheels:1200};
  assert.equal(grid.hasOpponent,true);
  await assert.rejects(driver.step({solo:grid,ms:13000}),/medal opponent/);
  assert.equal(report.noOpponent,undefined);
});

test("a delayed loading screen cannot queue Enter on the default medal",async()=>{
  const events=[],report={};
  const driver=createSoloDriver(async(_,e)=>events.push(e),async()=>{},report,async()=>{},
    300000,true,1,true);
  report.stages.white=1000;
  for (const ms of [3000,3600,6800,11000]) {
    await driver.step({solo:{load:true,ready:true},ms});
  }
  assert.deepEqual(events.map(e=>e.type),["rawKeyDown","keyUp"]);
  await assert.rejects(driver.step({solo:{timer:255,title:80,wheels:1200},ms:13500}),
    /skipped the opponent selection/);
  assert.equal(report.noOpponent,undefined);
});

test("fixed A01 uses elapsed simulation time and checks the entire input trajectory",async()=>{
  const {drive,events}=await runFixed();
  assert.equal(drive.frames,161);
  assert.equal(drive.simulation.rate,6400/(67*250+93*50));
  assert.equal(drive.simulation.firstMismatch,-1);
  assert.equal(drive.simulation.phaseMs,3);
  assert.equal(drive.simulation.stopped,-1);
  assert.equal(drive.simulation.samples[0].timeMs,1600);
  assert.equal(drive.simulation.samples.at(-1).timeMs,8000);
  assert.deepEqual([...drive.steeringTicks],drive.inputs.map(s=>99+s.frame));
  assert.equal(events.length,drive.steeringFrames.length+2);
  assert.deepEqual(events[0],["ArrowUp","rawKeyDown"]);
  assert.deepEqual(events.at(-1),["ArrowUp","keyUp"]);
});

test("a repeated present, missing HUD digit, stall or stationary second invalidates the run",async()=>{
  for (const change of [{phaseMs:-1},{phaseMs:11},{tick:54},{timeMs:1680},{speed:null},{distance:null},{stall:true},{stopped:true},{rejected:true}]) {
    await assert.rejects(runFixed(change),SoloDriveError);
  }
});

function runFixed(change={}) {
  return drive(175,true,undefined,[250],false,[],change);
}
