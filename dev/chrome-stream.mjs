// SPDX-License-Identifier: GPL-2.0-or-later
// Mark each 640 × 360 source frame before either codec sees it. Each
// cell and its inverse must arrive together, bracketed by fixed guards.
export function streamClockFilter() {
  const boxes=[];
  function bar(x,y,w,color,when="") {
    const active=when ? ":enable='"+when+"'" : "";
    boxes.push("drawbox="+x+":"+y+":"+w+":12:"+color+":fill"+active);
  }
  bar(192,8,256,"black");
  bar(192,20,256,"white");
  function set(i,when) {
    bar(192+16*i,8,16,"white",when);
    bar(192+16*i,20,16,"black",when);
  }
  set(0);
  set(15);
  for (let i=0;i<12;i++) set(i+2,"bitand(n,"+(1<<i)+")");
  return boxes.join(",");
}

// Runs in the outer browser. The guest centers an 800 px page with
// a 560 px video at its left edge. The heading height varies by font.
export function streamFrame(rgba,width,height) {
  if (width<800) return;
  const x0=Math.round((width-800)/2)+175;
  function bit(x,y) {
    const i=4*(y*width+x),j=i+10*width*4;
    const white=k=>rgba[k]>190 && rgba[k+1]>190 && rgba[k+2]>190;
    const black=k=>rgba[k]<65 && rgba[k+1]<65 && rgba[k+2]<65;
    if (white(i) && black(j)) return 1;
    if (black(i) && white(j)) return 0;
  }
  for (let y=165;y<Math.min(315,height-10);y++) {
    if (bit(x0,y)!==1 || bit(x0+14,y)!==0 ||
        bit(x0+196,y)!==0 || bit(x0+210,y)!==1) continue;
    let frame=0;
    for (let i=0;i<12;i++) {
      const cell=bit(x0+14*(i+2),y);
      if (cell===undefined) { frame=-1; break; }
      frame|=cell<<i;
    }
    if (frame>=0 && frame<96*24) return frame;
  }
}

// Count rising zero crossings so intentional silence and mixer padding
// do not push the tone ahead of the source clock.
export function streamTiming(frame,pcm,seconds) {
  if (pcm?.rate!==48000 || !Number.isSafeInteger(pcm.cycles)) return;
  const audioSeconds=pcm.cycles/440;
  if (audioSeconds>seconds+5)
    throw Error("Missing a matching guest video frame near "+seconds+" seconds of tone");
  if (!Number.isSafeInteger(frame) || frame<0 || frame>=96*24 ||
      !Number.isSafeInteger(pcm.nonzero) || pcm.nonzero<=(seconds-3)*pcm.rate) return;
  const pictureSeconds=frame/24;
  if (pictureSeconds>=seconds-1 && Math.abs(audioSeconds-pictureSeconds)<=2)
    return {frame,pictureSeconds,audioSeconds};
}
