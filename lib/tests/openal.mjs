import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {runInNewContext} from "node:vm";
import {ALCommand as op,createOpenALUpdates} from "../browser/openal.js";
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


// Force the two audio ports to interleave. The ordinary message may
// arrive before the notification on a different thread's port.
{
  const owner=createPcmPlayer(()=>1,()=>audio);
  const shared=createOpenALUpdates(undefined,true);
  const script=readFileSync(new URL("../browser/process-worker.js",import.meta.url),"utf8");
  const wakes=[];
  let requests=0;
  async function client(tid) {
    const mailbox=new Int32Array(new SharedArrayBuffer(512));
    const drawSignal=new Int32Array(new SharedArrayBuffer(8));
    let send,slot;
    const start=runInNewContext(script+"\nonmessage",{
      createOpenALUpdates,performance,importScripts(){},close(){},createPulmuBaselineClient(){},RPC_PROCESS_TERMINATE:57,
      ProcessExecution:class {release(){} acquire(){}},
      runExecutable(module,file,out,options) { send=options.request;slot=options.drawBytes;return 0; },
      MessageChannel:class {
        port2={close(){}};
        port1={postMessage:data=>{
          if (data===null) wakes.push(()=>this.port2.onmessage?.({data}));
          else { requests++; this.port2.onmessage({data}); }
        }};
      },
      postMessage(data) {
        if (data.kind==="openALConnect") owner.connectOpenAL({...data,pid:44,tid,queue:shared.words});
        if (data==="d3d9Draw" || data.kind==="request") Atomics.store(mailbox,0,1);
        if (data.error) throw Error(data.error);
      },
    });
    await start({data:{openALChannels:true,audioUpdates:shared.words,mailbox:mailbox.buffer,
      drawSignal,drawSlot:new SharedArrayBuffer(12+1904),windowGeneration:new SharedArrayBuffer(4)}});
    const call=(command,object=0,param=0,bytes,reply,option=0,context=1)=>
      send({op:"openAL",command,context,object,param,option,bytes,reply}).status;
    call.draw=(command=23)=>send({op:"graphicsTestTransfer",legacy9:true,command,
      resource:2,hwnd:9,bytes:command===23?slot:undefined}).status;
    call.enabled=()=>Atomics.load(drawSignal,1);
    return call;
  }
  const first=await client(5),other=await client(6);
  const scalar=new SharedArrayBuffer(4),vector=new SharedArrayBuffer(12);
  async function flush() {
    for (const deliver of wakes.splice(0)) deliver();
    await new Promise(resolve=>setTimeout(resolve,1));
  }
  const spatial=(port,id,key,bytes)=>port(op.setSource,id,key,bytes,undefined,1);
  assert.equal(first(op.create),0);
  assert.equal(other(op.genSources,0,0,undefined,scalar),0);
  const id=new Uint32Array(scalar)[0];
  assert.equal(first(op.getSource,id,0x1010,undefined,scalar),0);
  // An isolated audio call does not enable batching. A successful
  // draw and an admitted update on that same thread are both needed.
  assert.equal(spatial(first,id,0x1004,floats(1,2,3)),0);
  assert.equal(first.enabled(),0);
  assert.equal(first.draw(),0);
  assert.equal(other.draw(),0);
  assert.equal(spatial(first,id,0x1004,floats(NaN,2,3)),0xa003);
  assert.equal(spatial(first,id,0x1006,floats(1,2,Infinity)),0xa003);
  assert.equal(shared.stats().submitted,0);
  const pos=floats(1,2,3);
  assert.equal(spatial(first,id,0x1004,pos),0);
  pos.fill(0);
  assert.equal(spatial(other,id,0x1006,floats(4,5,6)),0);
  assert.equal(first.enabled(),1);
  assert.equal(requests,6);
  assert.equal(wakes.length,1);
  assert.equal(other(op.getSource,id,0x1004,undefined,vector,1),0);
  assert.deepEqual([...new Float32Array(vector)],[1,2,3]);
  assert.equal(first(op.getSource,id,0x1006,undefined,vector,1),0);
  assert.deepEqual([...new Float32Array(vector)],[4,5,6]);
  await flush();
  assert.equal(shared.stats().completed,2);
  assert.equal(shared.stats().batches,1);
  assert.equal(first.draw(7),0);
  assert.equal(first.enabled(),0);
  assert.equal(spatial(first,id,0x1004,floats(2,3,4)),0);
  assert.equal(shared.stats().submitted,2);
  assert.equal(first.draw(),0);
  // No operation after a full ring can bypass an older update.
  for (let i=0;i<32;i++) assert.equal(spatial(first,id,0x1004,floats(i,0,0)),0);
  assert.equal(wakes.length,1);
  assert.equal(spatial(other,id,0x1004,floats(32,0,0)),0);
  assert.equal(shared.stats().completed,34);
  assert.equal(first(op.getSource,id,0x1004,undefined,vector,1),0);
  assert.equal(new Float32Array(vector)[0],32);
  await flush();

  // Revoke every port before switching to an unclamped exponent.
  // A fresh read alone must not grant updates in this mode.
  assert.equal(other(op.setGlobal,0,0xd000,ints(0xd005)),0);
  const previous=shared.stats().submitted;
  assert.equal(spatial(first,id,0x1004,floats(1,0,0)),0);
  assert.equal(other(op.getSource,id,0x1010,undefined,scalar),0);
  assert.equal(spatial(first,id,0x1006,floats(2,0,0)),0);
  assert.equal(shared.stats().submitted,previous);
  assert.equal(other(op.setGlobal,0,0xd000,ints(0xd002)),0);
  assert.equal(first(op.getSource,id,0x1010,undefined,scalar),0);
  assert.equal(spatial(first,id,0x1006,floats(4,5,6)),0);
  assert.equal(shared.stats().submitted,previous+1);
  await flush();

  // A queued property reaches the mixer before play. Orders across
  // threads also apply to stop, deletion, and destruction.
  assert.equal(first(op.genBuffers,0,0,undefined,scalar),0);
  const buffer=new Uint32Array(scalar)[0];
  assert.equal(first(op.bufferData,buffer,0x1100,new Uint8Array(8000),undefined,8000),0);
  assert.equal(first(op.setSource,id,0x1009,ints(buffer)),0);
  assert.equal(spatial(first,id,0x1004,floats(-2,0,0)),0);
  assert.equal(other(op.play,0,0,ints(id)),0);
  const source=nodes.at(-1);
  assert.equal(source.dest.dest.pan.value,-1);
  assert.equal(source.when,audio.currentTime);
  await flush();
  assert.equal(spatial(first,id,0x1004,floats(1,0,0)),0);
  await flush(); // even if no other API ever follows
  assert.equal(source.dest.dest.pan.value,1);
  assert.equal(other(op.stop,0,0,ints(id)),0);
  assert(source.stopped);
  assert.equal(spatial(first,id,0x1004,floats(0,0,0)),0);
  assert.equal(other(op.deleteSources,0,0,ints(id)),0);
  assert.equal(spatial(first,id,0x1004,floats(1,2,3)),0xa001);
  assert.equal(spatial(other,id,0x1006,floats(NaN,0,0)),0xa003);
  await flush();

  // A streamed source can reschedule nodes. Its setters always
  // collect the result of the audio owner's operation.
  assert.equal(first(op.genSources,0,0,undefined,scalar),0);
  const streamId=new Uint32Array(scalar)[0];
  assert.equal(other(op.getSource,streamId,0x1010,undefined,scalar),0);
  assert.equal(spatial(first,streamId,0x1004,floats(1,2,3)),0);
  assert.equal(other(op.queue,streamId,0,ints(buffer)),0);
  const before=requests;
  assert.equal(spatial(first,streamId,0x1006,floats(1,2,3)),0);
  assert.equal(spatial(other,streamId,0x1004,floats(1,2,3)),0);
  assert.equal(requests,before+2);
  await flush();
  assert.equal(other(op.create,0,0,undefined,undefined,0,2),0);
  assert.equal(other(op.genSources,0,0,undefined,scalar,0,2),0);
  assert.equal(id,new Uint32Array(scalar)[0]);
  assert.equal(other(op.getSource,id,0x1010,undefined,scalar,0,2),0);
  assert.equal(spatial(first,id,0x1004,floats(1,2,3)),0xa001);
  assert.equal(first(op.setSource,id,0x1004,floats(9,8,7),undefined,1,2),0);
  owner.disconnectOpenAL(44,5);
  await flush();
  assert.equal(shared.stats().submitted,shared.stats().completed);
  assert.equal(first(op.getSource,id,0x1004,undefined,vector,1,2),0xa004);
  assert.equal(other(op.getSource,id,0x1004,undefined,vector,1,2),0);
  assert.deepEqual([...new Float32Array(vector)],[9,8,7]);
  assert.equal(other(op.setSource,id,0x1004,floats(1,2,3),undefined,1,2),0);
  assert.equal(other(op.destroy,0,0,undefined,undefined,0,2),0);
  assert.equal(other(op.create,0,0,undefined,undefined,0,2),0);
  assert.equal(other(op.setSource,id,0x1004,floats(1,2,3),undefined,1,2),0xa001);
  owner.stopProcess(44);
  await flush();
  assert.equal(shared.stats().submitted,shared.stats().completed);
}

// Neither a grant collision nor a revocation racing a publication can
// move an update to a new target. Exercise ring wrap without timers.
{
  const queue=createOpenALUpdates(undefined,true),port={postMessage(){}};
  const q={context:3,object:1,param:0x1004,option:0,bytes:ints(3,4,5)};
  queue.grant(q);
  queue.grant({...q,object:129});
  assert(!queue.publish(q,port));
  queue.grant(q);
  assert(!queue.publish({...q,get context(){queue.revoke(q);return 3;}},port));
  queue.grant(q);
  let applied=0;
  for (let i=0;i<192;i++) {
    assert(queue.publish(q,port));
    queue.drain((ctx,obj,key,v)=>{
      assert.deepEqual([ctx,obj,key,...v],[3,1,0x1004,3,4,5]);
      applied++;
    },true);
  }
  assert.equal(applied,192);
  assert.equal(queue.stats().submitted,192);
  assert.equal(queue.stats().completed,192);
}

// Distinct realm time origins can differ by a timer quantum. A tiny
// negative interval is zero, while a 32-bit wrap is a short delay.
{
  const clock={timeOrigin:0,now(){return this.ms;}};
  const create=runInNewContext("("+createOpenALUpdates+")",{performance:clock});
  const queue=create(undefined,true);
  const q={context:1,object:7,param:0x1006,option:0,bytes:ints(8,9,10)};
  queue.grant(q);
  const publish=()=>assert(queue.publish(q,{postMessage(){}}));
  clock.ms=2;
  publish();
  clock.ms=1.999;
  queue.drain(()=>{},true);
  assert.equal(queue.stats().maxUs,0);
  clock.ms=4294967;
  publish();
  clock.ms=4294968;
  queue.drain(()=>{},true);
  assert.equal(queue.stats().maxUs,1000);
  assert.equal(queue.stats().queueUs,1000);
}
