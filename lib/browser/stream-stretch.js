// Time-domain overlap-add for short OpenAL stream buffers in slow-motion
// mode. Play each grain at its original pitch. Match the next grain near
// its ideal input position and use the same splice on both stereo channels.
function stretch(audio,samples,frames,channels) {
  const n=samples.length;
  const hop=Math.min(Math.floor(n/3),Math.round(samples.sampleRate/100));
  const result=audio.createBuffer(channels,frames,samples.sampleRate);
  const input=[],output=[];
  for (let c=0;c<channels;c++) {
    input.push(samples.getChannelData(c));
    output.push(result.getChannelData(c));
    output[c].set(input[c].subarray(0,hop*2));
  }
  // Prefer the end of the input at the final splice, so adjacent buffers
  // still join at their original sample boundary.
  const step=Math.max(1,Math.floor(hop/32)),range=Math.floor(hop/2);
  for (let pos=hop;pos+hop<frames;pos+=hop) {
    const count=Math.min(hop*2,frames-pos);
    const last=pos+count===frames;
    const center=Math.round(pos*(n-hop*2)/(frames-hop*2));
    let start=last ? n-count : center;
    if (!last) {
      const lo=Math.max(0,center-range),hi=Math.min(n-count,center+range);
      let best=Infinity;
      const compare=i=>{
        let score=0;
        for (let c=0;c<channels;c++) {
          const a=input[c],b=output[c];
          for (let j=0;j<hop;j+=step) {
            const diff=a[i+j]-b[pos+j];
            score+=diff*diff;
          }
        }
        if (score<best) { best=score;start=i; }
      };
      compare(center);
      const stride=Math.max(1,Math.floor(step/2));
      for (let i=lo;i<=hi;i+=stride) compare(i);
      const coarse=start;
      if (stride>1) for (let i=Math.max(lo,coarse-stride+1);i<=Math.min(hi,coarse+stride-1);i++) compare(i);
    }
    for (let c=0;c<channels;c++) {
      const a=input[c],b=output[c];
      for (let j=0;j<hop;j++) b[pos+j]+=(a[start+j]-b[pos+j])*(j+1)/hop;
      b.set(a.subarray(start+hop,start+count),pos+hop);
    }
    if (last) break;
  }
  return result;
}

// Limit both individual work on the UI thread and total scheduled PCM.
// Very short or large buffers can still use Web Audio playbackRate alone.
export function createStreamStretch(audio) {
  const active=new Map();
  let allocated=0;
  function prepare(node,buffer,rate) {
    const {samples,channels}=buffer;
    if (rate===1 || samples.length<96) { node.buffer=samples;return 1; }
    const frames=Math.round(samples.length/rate);
    const count=frames*channels;
    if (count>524288 || allocated+count>8388608) { node.buffer=samples;return 1; }
    node.buffer=stretch(audio,samples,frames,channels);
    allocated+=count;
    active.set(node,count);
    return frames/samples.length;
  }
  function release(node) {
    const count=active.get(node);
    if (count) { allocated-=count;active.delete(node); }
  }
  return {prepare,release};
}
