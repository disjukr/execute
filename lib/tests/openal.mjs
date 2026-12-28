import assert from "node:assert/strict";
import {ALCommand as op} from "../browser/openal.js";
import {createPcmPlayer} from "../browser/process-group.js";

// Use a deterministic AudioContext clock. Check the actual nodes, including
// the next sample's start time, in addition to guest-visible source state.
const nodes=[];
const node=()=>({
  connect(dest){this.dest=dest;return dest;},
  disconnect(){this.dest=null;},
});
const audio={
  currentTime:0,destination:{},
  createBuffer(channels,frames,sampleRate) {
    const data=Array.from({length:channels},()=>new Float32Array(frames));
    return {sampleRate,length:frames,getChannelData(i){return data[i];}};
  },
  createBufferSource() {
    const item={...node(),playbackRate:{},stop(){this.stopped=true;},
      start(when,offset){this.when=when;this.offset=offset;}};
    nodes.push(item);
    return item;
  },
  createGain:()=>({...node(),gain:{}}),
  createStereoPanner:()=>({...node(),pan:{}}),
  close(){this.closed=true;},
};
const player=createPcmPlayer(()=>0,()=>audio);
const ints=(...a)=>new Uint8Array(Int32Array.from(a).buffer);
const floats=(...a)=>new Uint8Array(Float32Array.from(a).buffer);
let pid=44;
function call(command,object=0,param=0,option=0,bytes,count=0,error=0) {
  const reply=count ? new SharedArrayBuffer(count*4) : undefined;
  assert.equal(player.openAL({pid,context:1,command,object,param,option,bytes,reply}),error);
  if (reply && !error) return Array.from(option ? new Float32Array(reply) : new Int32Array(reply));
}
const value=(id,key)=>call(op.getSource,id,key,0,null,1)[0];
const action=(cmd,id)=>call(cmd,0,0,0,ints(id));
call(op.create);
const [a,b,c]=call(op.genBuffers,0,0,0,null,3);
const [voice,music]=call(op.genSources,0,0,0,null,2);
// Each worker waits for a private completion word. A message cannot
// impersonate another process or redirect its reply to a different port.
{
  const channel=(pid,tid,trace=false)=>{
    const {port1,port2}=new MessageChannel();
    const status=new Int32Array(new SharedArrayBuffer(trace?8:4));
    player.connectOpenAL({pid,tid,port:port2,status});
    return {
      status,
      async send(message) {
        Atomics.store(status,0,-1);
        port1.postMessage({context:1,...message});
        assert.notEqual(await Atomics.waitAsync(status,0,-1,3000).value,"timed-out");
        return Atomics.load(status,0);
      },
      close() { port1.close(); }
    };
  };
  const local=channel(pid,17,true),other=channel(pid+1,17);
  const reply=new SharedArrayBuffer(4);
  const query={command:op.getSource,object:voice,param:0x1010,reply};
  assert.equal(await local.send({...query,pid:pid+1,status:other.status}),0);
  assert(local.status[1]>0);
  assert.equal(new Int32Array(reply)[0],0x1011);
  assert.equal(await other.send({...query,pid}),0xa004);
  const pending=other.send(query);
  player.stopProcess(pid+1);
  assert.equal(await pending,-2);
  assert.equal(await local.send({...query,object:0}),0xa001);
  assert.equal(await local.send(query),0);
  const inFlight=local.send(query);
  player.disconnectOpenAL(pid,17);
  assert.equal(await inFlight,-2);
  local.close();
  other.close();
}
for (const id of [a,b]) {
  const bytes=new Uint8Array(8000).fill(id===a ? 64 : 192);
  call(op.bufferData,id,0x1100,8000,bytes);
  bytes.fill(0);
}
call(op.bufferData,c,0x1103,8000,new Uint8Array(8000));
call(op.setSource,voice,0x1009,0,ints(a));
call(op.setSource,voice,0x1007,0,ints(1));
call(op.setSource,voice,0x1004,1,floats(2,0,0));
action(op.play,voice);
assert.equal(nodes[0].buffer.getChannelData(0)[0],-0.5);
assert.equal(nodes[0].dest.gain.value,0.5);
assert.equal(nodes[0].dest.dest.pan.value,1);
assert.equal(nodes[0].dest.dest.dest.gain.value,0);
assert.equal(nodes[0].loop,true);
call(op.setListener,0,0x1004,1,floats(3,0,0));
assert.equal(nodes[0].dest.gain.value,1);
assert.equal(nodes[0].dest.dest.pan.value,-1);
call(op.deleteBuffers,0,0,0,ints(c,a),0,0xa004);
assert.deepEqual(call(op.isBuffer,c,0,0,null,1),[1]);
audio.currentTime=0.25;
call(op.setSource,voice,0x1003,1,floats(2));
assert.equal(nodes[0].playbackRate.value,2);
audio.currentTime=0.5;
action(op.pause,voice);
assert.equal(nodes[0].stopped,true);
audio.currentTime=2;
assert.equal(value(voice,0x1025),6000);
action(op.play,voice);
assert.equal(nodes[1].offset,0.75);
audio.currentTime=2.25;
assert.equal(value(voice,0x1025),2000);
assert.equal(value(voice,0x1016),0);
call(op.queue,music,0,0,ints(b,c),0,0xa004);
assert.equal(value(music,0x1015),0);
call(op.queue,music,0,0,ints(a,b));
action(op.play,music);
assert.equal(nodes[2].buffer,nodes[0].buffer);
assert.equal(nodes[2].when,2.25);
assert.equal(nodes[3].when,3.25);
call(op.unqueue,music,0,0,null,1,0xa003);
audio.currentTime=3.5;
nodes[2].onended();
assert.equal(value(music,0x1016),1);
assert.deepEqual(call(op.unqueue,music,0,0,null,1),[a]);
assert.equal(value(music,0x1026),2000);
call(op.queue,music,0,0,ints(a));
assert.equal(nodes[4].when,4.25);
call(op.suspend);
assert.ok(nodes[1].stopped && nodes[3].stopped && nodes[4].stopped);
audio.currentTime=8;
call(op.process);
assert.equal(nodes.at(-2).offset,0.25);
assert.equal(nodes.at(-1).when,8.75);
audio.currentTime=10;
assert.equal(value(music,0x1010),0x1014);
assert.equal(value(music,0x1016),2);
assert.deepEqual(call(op.unqueue,music,0,0,null,2),[b,a]);
assert.equal(value(music,0x1015),0);
pid=88;
call(op.create);
assert.deepEqual(call(op.isSource,voice,0,0,null,1),[0]);
player.stopProcess(44);
assert.ok(nodes.every(n=>n.stopped || !n.dest));
call(op.destroy);
// Pacing follows the D3D9 guest only for queued streams. Keep the note
// frequency and stereo image while its sample cursor advances more slowly.
player.paceStreams(0.5);
call(op.create);
const [note]=call(op.genBuffers,0,0,0,null,1);
const [oneShot,stream]=call(op.genSources,0,0,0,null,2);
const tone=new Int16Array(16000);
for (let i=0;i<8000;i++) {
  tone[2*i]=Math.round(12000*Math.sin(Math.PI*i/10));
  tone[2*i+1]=-tone[2*i];
}
call(op.bufferData,note,0x1103,8000,new Uint8Array(tone.buffer));
call(op.setSource,oneShot,0x1009,0,ints(note));
call(op.queue,stream,0,0,ints(note,note));
action(op.play,oneShot);
action(op.play,stream);
const [direct,first,second]=nodes.slice(-3);
assert.equal(direct.buffer.length,8000);
assert.equal(first.buffer.length,16000);
assert.equal(first.playbackRate.value,1);
assert.equal(second.when,12);
const l=first.buffer.getChannelData(0),r=first.buffer.getChannelData(1);
let cycles=0;
for (let i=1;i<l.length;i++) {
  if (l[i-1]<=0 && l[i]>0) cycles++;
  assert.ok(Math.abs(l[i]+r[i])<1e-5);
}
assert.ok(Math.abs(cycles-800)<4);
audio.currentTime=10.5;
assert.equal(value(stream,0x1025),2000);
assert.equal(value(oneShot,0x1025),4000);
assert.equal(value(stream,0x1016),0);
player.paceStreams(1);
assert.ok(!direct.stopped && first.stopped && second.stopped);
assert.equal(nodes.at(-2).offset,0.25);
assert.equal(nodes.at(-1).when,11.25);
audio.currentTime=11.25;
assert.equal(value(stream,0x1016),1);
assert.deepEqual(call(op.unqueue,stream,0,0,null,1),[note]);
assert.equal(value(stream,0x1025),0);
player.paceStreams(1/64);
assert.equal(nodes.at(-1).playbackRate.value,1/64); // large expansions are bounded
assert.equal(nodes.at(-1).buffer,direct.buffer);
action(op.pause,stream);
audio.currentTime=12;
player.paceStreams(1);
assert.equal(value(stream,0x1025),0);
action(op.play,stream);
assert.equal(nodes.at(-1).when,12);
call(op.destroy);
player.close();
assert.ok(audio.closed);
