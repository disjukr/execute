// SPDX-License-Identifier: GPL-2.0-or-later
// A loaded player can have a dark scrollbar, or none at all. Only the
// separate scroll tests need to locate a thumb in the guest window.
export function playerReady({title,play,focused,popups,picker,edges}) {
  return !!(title?.includes("YouTube") && play && focused && !picker && !popups?.length && edges>3200);
}

export class MissingPicture extends Error {}

// Audio samples come from the guest's stereo 48 kHz mixer. A delayed
// compositor can show the first moving picture near the end of a clip.
// Never count those late frames as evidence of an earlier interval.
export function playbackMotion(frame,previous,nonzero,before,from,until) {
  const rate=48000;
  if (!Number.isSafeInteger(nonzero) || !Number.isSafeInteger(before)) return;
  if (nonzero>=until*rate)
    throw new MissingPicture("Missing a moving picture between "+from+" and "+until+" seconds of guest audio");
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

// Called on the host with the guest window pixels. The 19-second clip
// has two player widths in the test window. At 0:18 the wide bar can
// already contain more red pixels than a fully played narrow bar.
export function playbackTrack(pixels,width,height) {
  let progress=0,previous;
  for (let y=451;y<Math.min(height,598);y++) {
    let red=0,left=-1,right=-1;
    for (let x=25;x<Math.min(width,670);x++) {
      const i=4*(y*width+x);
      // The red track fades to pink. Short gaps separate the chapters.
      if (pixels[i]>222 && pixels[i+1]<70 && pixels[i+2]<164) {
        if (!red) left=x;
        red++;
        right=x;
      }
    }
    progress=Math.max(progress,red);
    // Require both central rows to extend to the final pixel of the
    // thumb. A partly filled bar or isolated red pixels cannot qualify.
    const matches=(left===28 && right===660 || left===36 && right===601) &&
      right-left+1-red<=12;
    if (matches && previous===left) {
      const result={progress,trackEnd:{left,right,y}};
      // At 0:18 the thumb can already reach the final pixel. Compare
      // elapsed and total time inside the same rounded player control.
      // The two 0:19 labels start 39 pixels apart in both layouts. The
      // last digit distinguishes 8 from 9 despite subpixel text edges.
      if (left+181>=width || y+34>=height) return result;
      const ink=i=>Math.min(pixels[i],pixels[i+1],pixels[i+2])>=156;
      let elapsed=0,duration=0,difference=0,units=0,last=0;
      for (let dy=25;dy<=34;dy++) for (let dx=115;dx<=142;dx++) {
        const i=4*((y+dy)*width+left+dx),a=ink(i),b=ink(i+39*4);
        if (a) elapsed++;
        if (b) duration++;
        if (a!==b) difference++;
        if (dx>=133) {
          if (a!==b) units++;
          if (b) last++;
        }
      }
      // Reject a hidden control, a blank field or a uniformly bright image.
      if (elapsed>=68 && duration>=68 && elapsed<=124 && duration<=124 &&
          last>=24 && last<=48 && difference<=37 && units<=7)
        result.clockMatch={elapsed,duration,difference,units};
      return result;
    }
    previous=matches ? left : undefined;
  }
  return {progress};
}

// A busy page can paint the play overlay and react to hover before it
// handles a click. Audio initialization can send a short silent buffer.
// Require the silent counter and hovered poster to stop changing together.
export function retryUnplayedVideo({title,play,player},start) {
  let previous,frames,stillSince,done=false;
  return (state,now)=>{
    if (done) return false;
    if (state.pcm?.nonzero>0 || state.title!==title) done=true;
    if (done || !state.focused || state.popups?.length || state.picker ||
        state.pcm?.nonzero!==0 || !Number.isSafeInteger(state.pcm.frames) ||
        state.progress!==0 || !state.play?.hovered ||
        state.play.x!==play.x || state.play.y!==play.y || state.player?.length!==player.length ||
        state.player.filter((value,i)=>Math.abs(value-player[i])>25).length>player.length/12) {
      previous=undefined;
      return false;
    }
    if (!previous || state.pcm.frames!==frames || state.player.some((value,i)=>value!==previous[i])) {
      previous=state.player;
      frames=state.pcm.frames;
      stillSince=now;
    }
    if (now-start<60000 || now-stillSince<10000) return false;
    done=true;
    return true;
  };
}
