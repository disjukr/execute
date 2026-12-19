import assert from "node:assert/strict";
import {createCompositionTiming,readCompositionTiming} from "../browser/process-group.js";

// Drive the same clock used by the desktop. No real display or timer is
// required, including when a tab stops receiving animation callbacks.
let now=0,frame,timeout;
const host={
  document:{hidden:false},
  performance:{timeOrigin:1750000000000,now:()=>now},
  requestAnimationFrame(fn) { assert.equal(frame,undefined); frame=fn; return 0; },
  cancelAnimationFrame(id) { assert.equal(id,0); frame=undefined; },
  setTimeout(fn,ms) {
    assert.equal(timeout,undefined);
    assert.equal(ms,250);
    timeout=fn;
    return 0;
  },
  clearTimeout(id) { assert.equal(id,0); timeout=undefined; },
};
function tick(ms) {
  now+=ms;
  const next=frame;
  frame=undefined;
  next(now);
}
const clock=createCompositionTiming(host);
assert.equal(readCompositionTiming(undefined),undefined);
const shared=structuredClone(clock.shared);
const cached=()=>readCompositionTiming(shared,host.performance);
assert.equal(cached(),undefined);
const initial=clock.read();
assert.equal(clock.read(),initial);
for (const ms of [16,16,0,16,48,16]) tick(ms);
const first=await initial;
assert.equal(first[0],16000);
assert.equal(first[3],5);
assert.equal(first[2]*2**32+first[1],(host.performance.timeOrigin+now)*1000);
assert.equal(timeout,undefined);

// Simulate the host publishing a new frame during the age check.
assert.equal(readCompositionTiming(shared,{...host.performance,now() {
  Atomics.add(shared,0,2);
  return now;
}}),undefined);
assert.deepEqual(cached(),first);
Atomics.add(shared,0,1);
assert.equal(cached(),undefined);
Atomics.add(shared,0,1);

// Request timing throughout a refresh rate change. A fresh frame must
// already be available when crossing the original sample's expiry time.
for (let i=0;i<48;i++) {
  tick(8);
  const update=clock.read();
  assert.equal(timeout,undefined);
  const words=await update;
  assert.equal(words[3],6+i);
  if (i>=3) assert.equal(words[0],8000);
}
// Broker reads can sustain sampling without sending a per-frame message.
for (let i=0;i<60;i++) {
  tick(10);
  const sample=cached();
  assert.equal(sample[3],54+i);
  assert.equal(sample[2]*2**32+sample[1],(host.performance.timeOrigin+now)*1000);
  if (i>2) assert.equal(sample[0],10000);
}
tick(10);
tick(250);
assert.equal(cached(),undefined);
assert.equal(frame,undefined);
const cancelled=clock.read();
clock.cancel();
assert.equal(await cancelled,null);
assert.equal(frame,undefined);
assert.equal(timeout,undefined);

const hidden=clock.read();
host.document.hidden=true;
tick(16);
assert.equal(await hidden,null);
assert.equal(await clock.read(),null);
assert.equal(frame,undefined);
host.document.hidden=false;
const idle=clock.read();
timeout();
assert.equal(await idle,null);
assert.equal(frame,undefined);
const resumed=clock.read();
for (let i=0;i<5;i++) tick(20);
assert.equal((await resumed)[0],20000);
assert.equal(cached()[0],20000);
// Repeated reads must not keep a stale sample alive if frame delivery stops.
assert.equal((await clock.read())[0],20000);
now+=190;
assert.equal((await clock.read())[0],20000);
now+=70;
assert.equal(cached(),undefined);
const stale=clock.read();
assert.ok(timeout);
clock.cancel();
assert.equal(await stale,null);
assert.equal(cached(),undefined);
assert.equal(frame,undefined);
console.log("DWM refresh samples stay current during playback and stop on idle, hidden tabs or shutdown");
