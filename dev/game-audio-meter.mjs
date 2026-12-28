// SPDX-License-Identifier: MIT
// Installed only on a traced game page. Count actual Web Audio starts
// and sample the mix before the test page's master mute. Never retain
// PCM or change the routing or volume of any audible destination.
// Silence between two samples and the physical speaker delay are unknown.
export function installGameAudioMeter() {
  const stats={starts:0,stops:0,late:0,maxLateMs:0,queued:0,loops:0,
    samples:0,active:0,suspended:0,maxIntervalMs:0,peak:0,unavailable:0};
  const taps=new WeakMap();
  window.gameAudio=()=>({...stats,atMs:performance.now()});
  if (!globalThis.AudioBufferSourceNode || !globalThis.AudioNode) {
    stats.unavailable++;
    return;
  }
  const source=AudioBufferSourceNode.prototype;
  const {start,stop}=source;
  source.start=function(...args) {
    const now=this.context.currentTime;
    const result=start.apply(this,args);
    stats.starts++;
    if (this.loop) stats.loops++;
    if (args[0]>now) stats.queued++;
    if (args[0]>0 && args[0]<now) {
      stats.late++;
      stats.maxLateMs=Math.max(stats.maxLateMs,(now-args[0])*1000);
    }
    return result;
  };
  source.stop=function(...args) {
    const result=stop.apply(this,args);
    stats.stops++;
    return result;
  };
  const {connect}=AudioNode.prototype;
  AudioNode.prototype.connect=function(...args) {
    const result=connect.apply(this,args),ctx=this.context;
    try {
      // createPcmPlayer connects its output gain first. Also send its
      // inputs to a terminal analyser, never to the physical output.
      const tap=taps.get(args[0]);
      if (tap) connect.call(this,tap);
      if (args[0]!==ctx.destination || taps.has(this)) return result;
      const meter=ctx.createAnalyser();
      taps.set(this,meter);
      stats.masterGain=this.gain?.value;
      meter.fftSize=2048;
      const buffer=new Float32Array(meter.fftSize);
      let last=performance.now();
      const timer=setInterval(()=>{
        if (ctx.state==="closed") { clearInterval(timer); return; }
        const now=performance.now();
        stats.maxIntervalMs=Math.max(stats.maxIntervalMs,now-last);
        last=now;
        if (ctx.state!=="running") { stats.suspended++; return; }
        meter.getFloatTimeDomainData(buffer);
        let peak=0;
        for (let i=0;i<buffer.length;i++) peak=Math.max(peak,Math.abs(buffer[i]));
        stats.samples++;
        if (peak>1e-5) {
          if (!stats.active++) stats.firstActiveMs=now;
          stats.lastActiveMs=now;
          stats.peak=Math.max(stats.peak,peak);
        }
      },40);
    } catch {
      stats.unavailable++;
    }
    return result;
  };
}
