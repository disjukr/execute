// SPDX-License-Identifier: GPL-2.0-or-later
// The automated audio test uses a muted, disposable host. Observe buffer
// playback on this page only, without reading any system audio.
export function monitorTone(origin) {
  const pcm=window.chromeProbe.pcm={rate:0,frames:0,nonzero:0,peak:0,cycles:0,channelError:0};
  const start=AudioBufferSourceNode.prototype.start;
  let previous=0;
  AudioBufferSourceNode.prototype.start=function(...args) {
    const result=start.apply(this,args);
    if (this.buffer?.numberOfChannels===2 && this.buffer.sampleRate===48000) {
      const previousCount=pcm.nonzero;
      pcm.rate=this.buffer.sampleRate;
      pcm.frames+=this.buffer.length;
      const left=this.buffer.getChannelData(0),right=this.buffer.getChannelData(1);
      for (let i=0;i<left.length;i++) {
        const value=left[i];
        pcm.channelError=Math.max(pcm.channelError,Math.abs(value-right[i]));
        if (Math.abs(value)>0.001) pcm.nonzero++;
        if (previous<=0 && value>0) pcm.cycles++;
        pcm.peak=Math.max(pcm.peak,Math.abs(value));
        previous=value;
      }
      if (pcm.nonzero>previousCount) {
        pcm.lastSoundMs=Date.now()-origin;
        pcm.firstSoundMs??=pcm.lastSoundMs;
      }
    }
    return result;
  };
}

// A loaded player can have a dark scrollbar, or none at all. Only the
// separate scroll tests need to locate a thumb in the guest window.
export function playerReady({title,play,focused,popups,picker,edges},media=[]) {
  // The player can be interactive while the recommendations are still
  // blank. A media transfer lets us try hovering as soon as it paints.
  const ready=edges>3200 || (edges>320 && media.some(t=>t.received>65536));
  return !!(title?.includes("YouTube") && play && focused && !picker && !popups?.length && ready);
}

// A loaded watch page can move the player sideways as the sidebar
// appears. Locate the white triangle on its dark or red button within
// the central part of the guest player, clear of the toolbar and ads.
export function playbackButton(pixels,width,height) {
  if (width<860 || height<454) return;
  const index=(x,y)=>4*(y*width+x);
  const white=i=>pixels[i]>219 && pixels[i+1]>219 && pixels[i+2]>219;
  let left=width,right=0,top=height,bottom=0,count=0;
  for (let y=295;y<=425;y++) for (let x=287;x<=362;x++) {
    const i=index(x,y),row=width*4;
    if (!white(i) || !white(i-28) || !white(i+24) ||
        !white(i-20-5*row) || !white(i-20+5*row) ||
        pixels[i-18*4+1]>=150 || pixels[i+18*4+1]>=150 ||
        pixels[i-12*4-10*row+1]>=150 || pixels[i-12*4+10*row+1]>=150 ||
        pixels[i+5*4-12*row+1]>=150 || pixels[i+5*4+12*row+1]>=150 ||
        pixels[i+13*4+1]>=150) continue;
    left=Math.min(left,x);
    right=Math.max(right,x);
    top=Math.min(top,y);
    bottom=y;
    count++;
  }
  // Refuse to click an ambiguous match.
  if (count<3 || right-left>6 || bottom-top>5) return;
  const x=Math.round((left+right)/2),y=Math.round((top+bottom)/2);
  const hovered=[-18,18].every(dx=>{
    const i=index(x+dx,y);
    return pixels[i]>220 && pixels[i+1]<55;
  });
  return {x,y,hovered};
}

// A YouTube playback error can replace a moving picture. Check the gray
// exclamation ring and the adjacent message on the dark player panel.
// A spinner, pause overlay or blank player has no such combination.
export function playbackError(pixels,width,height) {
  if (width<860 || height<454) return false;
  const gray=(x,y,v)=>{
    const i=4*(y*width+x);
    return Math.abs(pixels[i]-v)<7 && pixels[i]===pixels[i+1] && pixels[i]===pixels[i+2];
  };
  for (let y=284;y<=392;y+=2) for (let x=62;x<=164;x+=2) {
    if (!gray(x,y,191) || !gray(x,y-16,191) || !gray(x,y+16,191) ||
        !gray(x,y+8,40) || !gray(x-20,y,40) || !gray(x+20,y,40) ||
        !gray(x-36,y,191) || !gray(x+36,y,191) ||
        !gray(x,y-36,191) || !gray(x,y+36,191) ||
        !gray(x-25,y-25,191) || !gray(x+25,y-25,191) ||
        !gray(x-25,y+25,191) || !gray(x+25,y+25,191)) continue;
    let ink=0,background=0;
    for (let j=y-49;j<=y+49;j+=2) for (let i=x+60;i<x+392;i+=2) {
      if (gray(i,j,238)) ink++;
      if (gray(i,j,40)) background++;
    }
    if (ink>120 && background>5800) return true;
  }
  return false;
}

// Require repeated observations with no fresh sound. Ignore a transient
// repaint and do not allow error text to serve as evidence of motion.
export function watchPlaybackError() {
  let pending;
  return (state,now)=>{
    if (!state.playerError) { pending=undefined; return false; }
    const samples=state.pcm?.nonzero;
    if (!pending || samples!==pending.samples) pending={since:now,samples};
    return now-pending.since>=3000;
  };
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
// has several layouts in the test window. At 0:18 the wide bar can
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
    const span=right-left;
    const matches=left>=26 && left<=55 && (span===565 || span===581 || span===632) &&
      span+1-red<=12;
    if (matches && previous===left) {
      const result={progress,trackEnd:{left,right,y}};
      // At 0:18 the thumb can already reach the final pixel. Compare
      // elapsed and total time inside the same rounded player control.
      // The two 0:19 labels start 39 pixels apart in these layouts. The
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
