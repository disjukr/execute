// SPDX-License-Identifier: GPL-2.0-or-later
// Audio samples come from the guest's stereo 48 kHz mixer. A delayed
// compositor can show the first moving picture near the end of a clip.
// Never count those late frames as evidence of an earlier interval.
export function playbackMotion(frame,previous,nonzero,before,from,until) {
  const rate=48000;
  if (!Number.isSafeInteger(nonzero) || !Number.isSafeInteger(before)) return;
  if (nonzero>=until*rate)
    throw Error("Missing a moving picture between "+from+" and "+until+" seconds of guest audio");
  if (nonzero<Math.max(before+rate,from*rate)) return;
  if (!frame?.length || frame.length!==previous?.length) return;
  let moved=0,detail=0;
  const mean=frame.reduce((sum,x)=>sum+x,0)/frame.length;
  for (let i=0;i<frame.length;i++) {
    if (Math.abs(frame[i]-previous[i])>25) moved++;
    if (Math.abs(frame[i]-mean)>25) detail++;
  }
  // Reject blank flashes and black players containing a small spinner.
  if (Math.min(moved,detail)<=frame.length/6) return;
  return {moved,samples:frame.length,audioSeconds:nonzero/rate};
}
