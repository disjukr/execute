// Dynamic DirectSound buffers are circular. Shared storage keeps a suspended
// AudioContext from accumulating messages and the mixer off the UI thread.
class DirectSoundLoop extends AudioWorkletProcessor {
  constructor({processorOptions:{memory,channels,bits}}) {
    super();
    this.clock=new Int32Array(memory,0,4);
    this.samples=bits===16 ? new Int16Array(memory,16) : new Uint8Array(memory,16);
    this.channels=channels;
    this.frames=this.samples.length/channels;
    this.scale=bits===16 ? 1/32768 : 1/128;
    this.bias=bits===16 ? 0 : -1;
    this.sequence=0;
    this.cursor=0;
  }
  process(inputs,outputs) {
    const {clock,samples,channels,frames,scale,bias}=this;
    if (Atomics.load(clock,3)) return false;
    const step=Atomics.load(clock,0)/sampleRate;
    const sequence=Atomics.load(clock,2);
    let cursor=this.cursor;
    if (sequence!==this.sequence) {
      // Align on startup or after a suspended context. Small scheduling
      // jitter in guest Unlock calls must not reset the sample clock.
      const target=Atomics.load(clock,1);
      const delta=Math.abs(target-cursor);
      if (!this.sequence || Math.min(delta,frames-delta)>step*sampleRate*0.04) cursor=target;
      this.sequence=sequence;
    }
    const output=outputs[0];
    for (let i=0;i<output[0].length;i++) {
      const index=Math.floor(cursor),mix=cursor-index;
      const a=index*channels,b=index+1===frames ? 0 : a+channels;
      for (let c=0;c<channels;c++) {
        const v=samples[a+c];
        output[c][i]=(v+(samples[b+c]-v)*mix)*scale+bias;
      }
      cursor+=step;
      if (cursor>=frames) cursor%=frames;
    }
    this.cursor=cursor;
    return true;
  }
}
registerProcessor("execute-dsound-loop",DirectSoundLoop);
