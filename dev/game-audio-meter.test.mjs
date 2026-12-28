// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {runInNewContext} from "node:vm";
import {installGameAudioMeter} from "./game-audio-meter.mjs";

test("a traced page counts successful Web Audio calls and samples one output tap",()=>{
  let now=0,tick,closed,peak=0;
  const meter={getFloatTimeDomainData:buf=>{buf[0]=peak;}};
  const ctx={currentTime:5,state:"running",destination:{},createAnalyser:()=>meter};
  const connections=[];
  class AudioNode {
    context=ctx;
    connect(dest) { connections.push(dest); return dest; }
  }
  class AudioBufferSourceNode extends AudioNode {
    start(when) { if (when<0) throw RangeError(); }
    stop() {}
  }
  const window={};
  runInNewContext("("+installGameAudioMeter+")()",{
    window,AudioNode,AudioBufferSourceNode,performance:{now:()=>now},
    setInterval(f,delay){ assert.equal(delay,40); tick=f; return 1; },
    clearInterval(id){ closed=id; },
  });
  const output=new AudioNode(),src=new AudioBufferSourceNode();
  output.gain={value:0};
  assert.equal(output.connect(ctx.destination),ctx.destination);
  output.connect(ctx.destination);
  assert.equal(src.connect(output),output);
  assert.deepEqual(connections,[ctx.destination,ctx.destination,output,meter]);
  assert.equal(output.gain.value,0);
  src.start(4.75);
  src.start(6);
  src.start();
  assert.throws(()=>src.start(-1),RangeError);
  src.stop();
  tick();
  now=40;peak=-0.25;tick();
  ctx.state="suspended";now=100;tick();
  const values=window.gameAudio();
  assert.deepEqual({...values},{
    starts:3,stops:1,loops:0,late:1,maxLateMs:250,queued:1,
    samples:2,active:1,suspended:1,maxIntervalMs:60,peak:0.25,
    unavailable:0,masterGain:0,atMs:100,firstActiveMs:40,lastActiveMs:40,
  });
  ctx.state="closed";tick();
  assert.equal(closed,1);
  assert.equal(window.gameAudio().samples,2);
});
