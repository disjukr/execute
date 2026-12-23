// SPDX-License-Identifier: MIT
// Installed only in the disposable measurement page. A single WebGPU
// bitmap can be copied into several surfaces. Count its first successful
// delivery, ignoring snapshots of 2D canvases and desktop repaints.
export function installFrameMeter(key="godotFrames") {
  const gpu=new WeakSet(), bitmaps=new WeakSet(), times=[];
  const proto=OffscreenCanvas.prototype;
  const {getContext,transferToImageBitmap}=proto;
  proto.getContext=function(type,...args) {
    const context=getContext.call(this,type,...args);
    if (type==="webgpu" && context) gpu.add(this);
    return context;
  };
  proto.transferToImageBitmap=function(...args) {
    const bitmap=transferToImageBitmap.apply(this,args);
    if (gpu.has(this)) bitmaps.add(bitmap);
    return bitmap;
  };
  for (const {prototype:p} of [CanvasRenderingContext2D,OffscreenCanvasRenderingContext2D]) {
    const {drawImage}=p;
    p.drawImage=function(image,...args) {
      const result=drawImage.call(this,image,...args);
      if (bitmaps.delete(image)) times.push(performance.now());
      return result;
    };
  }
  window[key]=times;
}

export function framesBetween(times,startMs,durationMs) {
  const frames=times.filter(t=>t>=startMs && t<startMs+durationMs);
  const gaps=frames.slice(1).map((t,i)=>t-frames[i]).sort((a,b)=>a-b);
  const quantile=p=>gaps[Math.ceil(gaps.length*p)-1]??null;
  return {startMs,durationMs,count:frames.length,
    perSecond:1000*frames.length/durationMs,medianGapMs:quantile(0.5),p95GapMs:quantile(0.95),frames};
}
