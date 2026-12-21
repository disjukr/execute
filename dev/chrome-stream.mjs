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
  if (width<800 || height<=175) return;
  let x0=Math.round((width-800)/2)+175,top=165;
  // GPU composition has no ImageData. Read just the marker's search
  // rectangle, once per animation frame, from the finished window.
  if (typeof rgba==="function") {
    height=Math.min(height-top,160);
    rgba=rgba(x0,top,211,height);
    width=211;
    x0=top=0;
  }
  function bit(x,y) {
    const i=4*(y*width+x),j=i+10*width*4;
    const white=k=>rgba[k]>190 && rgba[k+1]>190 && rgba[k+2]>190;
    const black=k=>rgba[k]<65 && rgba[k+1]<65 && rgba[k+2]<65;
    if (white(i) && black(j)) return 1;
    if (black(i) && white(j)) return 0;
  }
  for (let y=top;y<Math.min(top+150,height-10);y++) {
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

// Verify independent, ordered, non-overlapping ranges at the virtual
// peer. The same tracks must still need new bytes after one minute.
export function streamRanges(sizes,requests,minute) {
  if (!requests.includes("/player") || !minute.includes("/player") ||
      minute.some((value,i)=>value!==requests[i])) throw Error("Missing HTTP playback history");
  return sizes.map((bytes,id)=>{
    const audio=id===1,chunk=audio ? 49152 : 262144;
    const path="/track/"+id+" bytes ";
    const entries=list=>list.filter(s=>s.startsWith(path));
    const parts=entries(requests),firstMinute=entries(minute).length;
    if (!firstMinute || firstMinute>=parts.length || parts.length!==Math.ceil(bytes/chunk))
      throw Error("Expected ranges spanning more than a minute on track "+id);
    for (let i=0;i<parts.length;i++) {
      const first=i*chunk,last=Math.min(bytes,first+chunk)-1;
      if (parts[i]!==path+first+"-"+last+"/"+bytes)
        throw Error("Missing HTTP range on track "+id+" at "+first);
    }
    return {id,bytes,parts:parts.length,firstMinute};
  });
}

// Runs only in the muted host for the generated fixture. Observe full
// repaints of the focused guest window and its DirectComposition children.
// Multiple updates before the next animation frame count once. This does
// not measure monitor scan-out.
export function monitorStream(readFrame,windowPixels) {
  const entries=[];
  const canvas=document.activeElement;
  if (!(canvas instanceof HTMLCanvasElement)) throw Error("Guest video window is not focused");
  const root=canvas.parentElement,contexts=new Set(),start=performance.now();
  let draws=0,valid=0,pending,scheduled=false,stopped=false;
  function sample() {
    scheduled=false;
    if (stopped || document.activeElement!==canvas) return;
    if (pending===canvas) {
      pending=readFrame((...area)=>windowPixels(canvas,...area),canvas.width,canvas.height);
      if (pending!==undefined) valid++;
    }
    if (pending===undefined || entries.at(-1)?.[0]===pending) return;
    entries.push([pending,Math.round(performance.now()-start),window.chromeProbe.pcm.cycles]);
  }
  function repaint(target,image,args,software) {
    pending=undefined;
    if (image.width!==target.width || image.height!==target.height ||
        args.length!==2 || args[0]!==0 || args[1]!==0) return;
    draws++;
    // A DIB covering the whole window is already in host memory.
    // For layered windows sample only the final, composited clock.
    if (software && target===canvas && contexts.size===1) {
      pending=readFrame(image.data,image.width,image.height);
      if (pending===undefined) return;
      valid++;
    } else pending=canvas;
    if (!scheduled) {
      scheduled=true;
      requestAnimationFrame(sample);
    }
  }
  function detach(context) {
    delete context.drawImage;
    delete context.putImageData;
    contexts.delete(context);
  }
  function attach() {
    for (const context of contexts) if (!root.contains(context.canvas)) detach(context);
    for (const target of root.querySelectorAll("canvas")) {
      const context=target.getContext("2d");
      if (!context || contexts.has(context)) continue;
      contexts.add(context);
      const {putImageData,drawImage}=context;
      context.putImageData=function(image,...args) {
        const result=putImageData.call(this,image,...args);
        repaint(target,image,args,true);
        return result;
      };
      context.drawImage=function(image,...args) {
        const result=drawImage.call(this,image,...args);
        repaint(target,image,args,false);
        return result;
      };
    }
  }
  const observer=new MutationObserver(attach);
  observer.observe(root,{childList:true,subtree:true});
  attach();
  window.stopStreamMonitor=()=>{
    stopped=true;
    observer.disconnect();
    for (const context of contexts) detach(context);
    return {draws,valid,entries};
  };
}

export function streamPresentation({draws,valid,entries}) {
  const seen=new Set(),gaps=[],lead=[];
  let lastTime=-1,lastCycles=0;
  for (const [frame,ms,cycles] of entries) {
    if (!Number.isSafeInteger(frame) || frame<0 || frame>=2304 ||
        !Number.isSafeInteger(ms) || ms<0 || ms<lastTime ||
        !Number.isSafeInteger(cycles) || cycles<lastCycles) throw Error("Invalid guest video sample");
    if (lastTime!==-1) gaps.push(ms-lastTime);
    lastTime=ms;
    lastCycles=cycles;
    seen.add(frame);
    lead.push(Math.round(1000*(cycles/440-frame/24)));
  }
  if (seen.size<2 || lastTime<=entries[0][1] || !lastCycles || valid<entries.length || draws<valid)
    throw Error("Missing guest window repaints");
  gaps.sort((a,b)=>a-b);
  lead.sort((a,b)=>a-b);
  const durationMs=lastTime-entries[0][1];
  const percentile=(a,p)=>a[Math.floor((a.length-1)*p)];
  return {draws,valid,distinct:seen.size,first:entries[0][0],last:entries.at(-1)[0],durationMs,
    fps:Math.round((seen.size-1)*100000/durationMs)/100,
    halfSecondGaps:gaps.filter(ms=>ms>=500).length,maxGapMs:gaps.at(-1),p95GapMs:percentile(gaps,.95),
    medianAudioLeadMs:percentile(lead,.5),p95AudioLeadMs:percentile(lead,.95)};
}
