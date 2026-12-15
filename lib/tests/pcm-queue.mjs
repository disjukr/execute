import assert from "node:assert/strict";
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
