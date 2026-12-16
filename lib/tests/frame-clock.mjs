import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

export function checkFrameClock(read) {
  const {createFrameClock,frameClockTime,updateFrameClock}=runInNewContext(
    read("assets/process-services.js")+"\n({createFrameClock,frameClockTime,updateFrameClock})");
  const server=createFrameClock(94);
  // Readers are clones of the same clock, like separate worker threads.
  const process=structuredClone(server);
  const now=t=>frameClockTime(process,t);
  const start=2**32+6.625;
  assert.equal(now(start),start);
  updateFrameClock(server,start,true);
  assert.equal(now(start-1),start);
  assert.equal(now(start+94),start+94);
  assert.equal(now(start+158),start+95);
  const boundary=now(start+158.5);
  updateFrameClock(server,start+158.5,true);
  assert.equal(now(start+158.5),boundary);
  assert.equal(now(start+159),boundary+0.5);
  assert.equal(now(start+158.5+734),boundary+104);
  updateFrameClock(server,start+158.5+734,false);
  assert.equal(now(start+158.5+734+1000),boundary+104+1000);
  assert.equal(frameClockTime(createFrameClock(94),start+1000),start+1000);

  // Only a completed interval can change streaming speed. Steady pacing
  // produces no extra work, even when every frame is late.
  const paced=createFrameClock(32);
  let t=1000,notices=0;
  assert.equal(updateFrameClock(paced,t,true),undefined);
  assert.equal(updateFrameClock(paced,t+=24,true),undefined);
  for (let i=0;i<60;i++) if (updateFrameClock(paced,t+=288,true)!==undefined) notices++;
  assert.ok(Math.abs(paced.frameCost-8)<1e-5);
  assert.ok(notices>=1 && notices<=10);
  assert.ok(paced.streamRate>=0.1 && paced.streamRate<=0.157);
  assert.equal(updateFrameClock(paced,t+=288,true),undefined);
  assert.equal(updateFrameClock(paced,t+=7,false),1);
  assert.equal(updateFrameClock(paced,t+=60000,true),undefined);
  assert.equal(paced.streamRate,1);
}
