import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

export function checkFrameClock(read) {
  const {createFrameClock,frameClockTime,updateFrameClock,paceBusyFrames}=runInNewContext(
    read("assets/process-services.js")+"\n({createFrameClock,frameClockTime,updateFrameClock,paceBusyFrames})");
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

  // PE32 auto mode waits for repeated draws and two complete slow frames.
  // A new device (or a reset) has no history and cannot inherit a streak.
  const auto=createFrameClock("auto");
  const worker=structuredClone(auto);
  const target={};
  let time=start;
  const present=(delay,draws,device=target)=>{
    time+=delay;
    device.draws=draws;
    const active=paceBusyFrames(device,time,auto);
    const before=frameClockTime(worker,time);
    updateFrameClock(auto,time,active);
    assert.equal(frameClockTime(worker,time),before);
    return active;
  };
  assert.equal(present(500,100),false);
  assert.equal(present(500,1),false);
  assert.equal(present(500,100),false);
  assert.equal(present(16,100),false);
  assert.equal(present(500,100),false);
  assert.equal(present(500,100),true);
  assert.equal(frameClockTime(worker,time+158),time+95);
  // If the renderer stops between frames all readers still resume wall
  // speed, even before a throttled server timer can reset the anchor.
  const resumed=frameClockTime(worker,time+auto.idle);
  assert.equal(frameClockTime(worker,time+auto.idle+128),resumed+128);
  assert.equal(present(auto.idle+128,90),false);
  assert.equal(present(500,8),false);
  assert.equal(present(500,8),true);
  assert.equal(present(500,8,{}),false);
  assert.equal(present(500,0),false);
  assert.equal(auto.streamRate,1);
  assert.equal(frameClockTime(worker,time+512),frameClockTime(worker,time)+512);
  // A dense scene may start with multi-second frames. Switching back
  // after 5 s in the middle of one made the next frame longer still.
  assert.equal(present(81000,500),false);
  assert.equal(present(4300,270),false);
  assert.equal(present(8900,320),true);
  const scene=frameClockTime(worker,time);
  assert.equal(frameClockTime(worker,time+94+6400),scene+194);
  assert.equal(present(10100,360),true);
  const idleScene=frameClockTime(worker,time+30000);
  assert.equal(frameClockTime(worker,time+30100),idleScene+100);
  assert.equal(present(30010,360),false);
  // The deadline tightens again when frame times recover.
  assert.equal(present(2000,330),false);
  assert.equal(present(2000,330),true);
  assert.equal(worker.sequence[1],8000);
  assert.equal(present(700,330),true);
  assert.equal(worker.sequence[1],5000);
  assert.equal(present(6000,12),false);
  // An explicit budget remains active during a long frame.
  const fixed=createFrameClock(32);
  updateFrameClock(fixed,100,true);
  assert.equal(frameClockTime(fixed,100+32+6400),232);
}
