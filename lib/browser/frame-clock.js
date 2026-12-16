// A slow D3D9 renderer can leave a simulation spending every frame catching
// up. In this opt-in mode the guest's monotonic clocks run normally up to
// the frame budget and at 1/64 speed for the excess. Never freeze a thread
// that's waiting for a clock change before it can present the next frame.
function createFrameClock(budget) {
  const buffer=new SharedArrayBuffer(24);
  return {budget,streamRate:1,frameCost:1,sequence:new Int32Array(buffer,0,2),anchors:new Float64Array(buffer,8,2)};
}

function frameClockTime(clock,now) {
  // One server writer, potentially many process and thread readers. A
  // timestamp sampled just before a new anchor must never undo the update.
  const {sequence,anchors,budget}=clock;
  for (;;) {
    const version=Atomics.load(sequence,0);
    if (version&1) continue;
    const active=sequence[1],wall=anchors[0],guest=anchors[1];
    if (version!==Atomics.load(sequence,0)) continue;
    const elapsed=Math.max(0,now-wall);
    return guest+(active && elapsed>budget ? budget+(elapsed-budget)/64 : elapsed);
  }
}

function updateFrameClock(clock,now,active) {
  const guest=frameClockTime(clock,now);
  const elapsed=now-clock.anchors[0],advance=guest-clock.anchors[1];
  const running=clock.sequence[1];
  Atomics.add(clock.sequence,0,1);
  clock.anchors[0]=now;
  clock.anchors[1]=guest;
  clock.sequence[1]=active ? 1 : 0;
  Atomics.add(clock.sequence,0,1);

  // A stream refilled by the game can drain entirely between presents.
  // Estimate wall seconds per guest second on the writer, outside the
  // seqlock. Avoid rebuilding queues for small changes in frame duration.
  if (!active || !running) clock.frameCost=1;
  else if (advance>0) clock.frameCost+=(elapsed/advance-clock.frameCost)/4;
  const rate=clock.frameCost<=1.05 ? 1 : Math.max(1/64,1/clock.frameCost);
  if (rate<clock.streamRate*0.8 || rate>clock.streamRate*1.25 || (rate===1 && clock.streamRate!==1)) {
    clock.streamRate=rate;
    return rate;
  }
}
