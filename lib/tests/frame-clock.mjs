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
}
