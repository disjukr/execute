// A slow D3D9 renderer can leave a simulation spending every frame catching
// up. While paced, the guest's monotonic clocks run normally up to
// the frame budget and at 1/64 speed for the excess. Never freeze a thread
// that's waiting for a clock change before it can present the next frame.
function createFrameClock(budget) {
  const automatic=budget==="auto";
  if (automatic) budget=94;
  const buffer=new SharedArrayBuffer(24);
  return {budget,idle:automatic ? 5000 : Infinity,streamRate:1,frameCost:1,sequence:new Int32Array(buffer,0,2),anchors:new Float64Array(buffer,8,2)};
}

function frameClockTime(clock,now) {
  // One server writer, potentially many process and thread readers. A
  // timestamp sampled just before a new anchor must never undo the update.
  const {sequence,anchors,budget}=clock;
  for (;;) {
    const version=Atomics.load(sequence,0);
    if (version&1) continue;
    const limit=sequence[1],wall=anchors[0],guest=anchors[1];
    if (version!==Atomics.load(sequence,0)) continue;
    const elapsed=Math.max(0,now-wall);
    if (!limit || elapsed<=budget) return guest+elapsed;
    const end=limit<0 ? elapsed : Math.min(elapsed,limit);
    return guest+(budget+(end-budget)/64)+(elapsed-end);
  }
}

function updateFrameClock(clock,now,active) {
  const guest=frameClockTime(clock,now);
  const elapsed=now-clock.anchors[0],advance=guest-clock.anchors[1];
  const running=clock.sequence[1];
  Atomics.add(clock.sequence,0,1);
  clock.anchors[0]=now;
  clock.anchors[1]=guest;
  // Keep an observed long frame from triggering wall-time catch-up in
  // the middle of the next one. Publish the timeout with the anchors so
  // readers agree even if the server's timer is delayed. -1 means fixed.
  clock.sequence[1]=!active ? 0 : clock.idle===Infinity ? -1 :
    Math.min(30000,Math.max(clock.idle,Math.ceil(elapsed*4)));
  Atomics.add(clock.sequence,0,1);

  // A stream refilled by the game can drain entirely between presents.
  // Estimate wall seconds per guest second on the writer, outside the
  // seqlock. Avoid rebuilding queues for small changes in frame duration.
  if (!active || !running || (running>0 && elapsed>=running)) clock.frameCost=1;
  else if (advance>0) clock.frameCost+=(elapsed/advance-clock.frameCost)/4;
  const rate=clock.frameCost<=1.05 ? 1 : Math.max(1/64,1/clock.frameCost);
  if (rate<clock.streamRate*0.8 || rate>clock.streamRate*1.25 || (rate===1 && clock.streamRate!==1)) {
    clock.streamRate=rate;
    return rate;
  }
}

// A PE32 program can render sporadically, for example while displaying a
// video or an idle desktop window. Wait for two over-budget frames with
// repeated draws before slowing a simulation. A reset or a sparse frame
// returns to real time. A lost or paused presenter cannot hold the clock.
function paceBusyFrames(target, now, { budget, idle }) {
  const elapsed = now - (target.presented ?? now);
  target.presented = now;
  const draws = target.draws ?? 0;
  const busy = draws >= 8 && elapsed > budget && elapsed < (draws >= 128 ? 30000 : idle);
  target.draws = 0;
  target.slow = busy ? Math.min((target.slow ?? 0) + 1, 2) : 0;
  return target.slow === 2;
}
