import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {runInNewContext} from "node:vm";
import {createPcmPlayer} from "../browser/process-group.js";

const nodes=[],gains=[];
const node=()=>({
  connect(to) { this.sink=to;return to; },
  disconnect() { this.sink=null; },
});
const audio={
  state:"running",currentTime:10,destination:{},
  createBuffer(channels,frames,sampleRate) {
    const data=Array.from({length:channels},()=>new Float32Array(frames));
    return {sampleRate,getChannelData(i){return data[i];}};
  },
  createBufferSource() {
    const source={...node(),playbackRate:{},start(when,offset){this.when=when;this.offset=offset;},stop(){this.stopped=true;}};
    nodes.push(source);
    return source;
  },
  createGain() {
    const gain={...node(),gain:{value:1}};
    gains.push(gain);
    return gain;
  },
  createStereoPanner:()=>({...node(),pan:{value:0}}),
  resume(){this.state="running";},
  close(){this.state="closed";},
};
let muted=true;
const player=createPcmPlayer(()=>muted ? 0 : 1,()=>audio);
const bytes=new Uint8Array(4000);
bytes.set([0,128,0,64]);
const wave={op:6,pid:4,id:12,rate:8000,channels:2,bits:16,position:0,volume:0,pan:0,bytes};
player.sound(wave);
player.sound(wave);
assert.equal(gains[0].gain.value,0);
muted=false;
player.updateVolume();
assert.equal(gains[0].gain.value,1);
assert.equal(nodes[0].buffer.getChannelData(0)[0],-1);
assert.equal(nodes[0].buffer.getChannelData(1)[0],0.5);
assert.equal(nodes[0].when,10);
assert.equal(nodes[1].when,10.125);
nodes[0].onended();
assert.ok(nodes[1].sink.sink);
player.sound({...wave,op:4,position:320});
assert.equal(nodes[2].loop,true);
assert.equal(nodes[2].offset,0.01);
player.sound({...wave,bytes:null,op:3,rate:12000,volume:-2000,pan:5000});
assert.equal(nodes[2].playbackRate.value,1.5);
assert.equal(nodes[2].sink.gain.value,0.1);
assert.equal(nodes[2].sink.sink.pan.value,0.5);
assert.equal(nodes[1].stopped,undefined);
player.sound({...wave,op:7,bytes:null});
assert.equal(nodes[1].stopped,true);
assert.equal(nodes[2].stopped,undefined);
audio.currentTime=15;
player.sound(wave);
nodes[1].onended();
player.sound(wave);
assert.equal(nodes[3].when,15);
assert.equal(nodes[4].when,15.125);
player.sound({...wave,pid:8});
player.stopProcess(4);
assert.ok(nodes.slice(1,5).every(n=>n.stopped));
assert.equal(nodes[5].stopped,undefined);
audio.state="suspended";
for(let i=0;i<12;++i) player.sound({...wave,pid:8});
assert.ok(nodes[5].stopped);
assert.equal(nodes.at(-1).stopped,undefined);
player.resume();
assert.equal(audio.state,"running");
player.close();
assert.equal(nodes.at(-1).stopped,true);
assert.equal(audio.state,"closed");

// A streaming DirectSound source transitions from native playback on the
// first live write. Wraps and successive writes must not restart the loop.
let Processor,mixer;
runInNewContext(readFileSync(new URL("../browser/pcm-loop.js",import.meta.url),"utf8"),{
  sampleRate:8000,AudioWorkletProcessor:class {},
  registerProcessor(name,type) {
    assert.equal(name,"execute-dsound-loop");
    Processor=type;
  }
});
const previous=globalThis.AudioWorkletNode;
try {
  globalThis.AudioWorkletNode=class {
    constructor(context,name,options) {
      assert.equal(name,"execute-dsound-loop");
      assert.equal(mixer,undefined);
      mixer=new Processor(options);
      Object.assign(this,node());
    }
  };
  const context={...audio,state:"running",audioWorklet:{async addModule(url) {
    assert.equal(url.pathname,"/assets/pcm-loop.js");
  }}};
  const test=createPcmPlayer(()=>1,()=>context,"https://example.test/assets/");
  const loop={...wave,op:4,bytes:new Uint8Array(16)};
  test.sound(loop);
  const original=nodes.at(-1);
  const patch={...wave,op:10,size:16,position:12,offset:12,bytes:new Uint8Array([0,128,0,64,0,32,0,192])};
  test.sound(patch);
  await Promise.resolve();
  assert.ok(original.stopped);
  original.onended();
  const output=[new Float32Array(2),new Float32Array(2)];
  assert.equal(mixer.process([],[output]),true);
  assert.deepEqual([...output[0]],[-1,0.25]);
  assert.deepEqual([...output[1]],[0.5,-0.5]);
  test.sound({...patch,offset:4,bytes:new Uint8Array([0,16,0,8])});
  test.sound({...wave,op:3,bytes:null,rate:4000});
  assert.equal(mixer.process([],[output]),true);
  assert.deepEqual([...output[0]],[0.125,0.0625]);
  assert.deepEqual([...output[1]],[0.0625,0.03125]);
  assert.equal(nodes.at(-1),original);
  test.stopProcess(4);
  assert.equal(mixer.process([],[output]),false);
  test.close();
} finally {
  if (previous===undefined) delete globalThis.AudioWorkletNode;
  else globalThis.AudioWorkletNode=previous;
}
