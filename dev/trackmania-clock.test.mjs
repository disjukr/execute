// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {readFileSync} from "node:fs";
import {runInNewContext} from "node:vm";
import {createDriveKeys, scheduleDriveKeys, installDriveClock, receiveDriveClock, readRaceHud,
  createViewRecorder, attachViewRecorder, reportLoopInstall, receiveLoopInstalls} from "./trackmania-clock.mjs";

test("the fixed drive records only successful call loop installations",()=>{
  const source=readFileSync(new URL("../pulmu/runtime/js/paged.mjs",import.meta.url),"utf8");
  const patched=reportLoopInstall(source,"drive");
  const previous=source.replace("origin, [], true, layout, proposal))","origin, [], true, layout))");
  assert.notEqual(previous,source);
  assert.match(reportLoopInstall(previous,"drive"),/const notice = new BroadcastChannel/);
  const old=previous.replace("origin, [], true, layout))","origin, [], true))");
  assert.match(reportLoopInstall(old,"drive"),/const notice = new BroadcastChannel/);
  assert.throws(()=>reportLoopInstall(source+old,"drive"),/Ambiguous/);
  assert.throws(()=>reportLoopInstall(source+source,"drive"),/Ambiguous/);
  assert.equal(reportLoopInstall("","drive"),undefined);
  const {0:hook}=patched.match(/if \(!this\.#installJoin\(.*\[head\].*\)\) return;\s+const notice = new BroadcastChannel[\s\S]*?notice\.close\(\);/);
  const run="(function (){"+hook.replace(/this\.#installJoin\(.*\)/,"accepted)")+"})()";
  const window={},messages=new Map();
  class BroadcastChannel {
    constructor(name){ this.name=name; }
    set onmessage(receive){ messages.set(this.name,receive); }
    postMessage(data){ messages.get(this.name)({data}); }
    close(){}
  }
  const env={window,BroadcastChannel,performance:{now:()=>42.3},head:0x120n,result:{wasmBytes:1234},proposal:undefined};
  runInNewContext("("+receiveLoopInstalls.toString()+")('drive')",env);
  runInNewContext(run,{...env,accepted:false});
  assert.equal(window.installedLoops.length,0);
  runInNewContext(run,{...env,accepted:true});
  assert.deepEqual(JSON.parse(JSON.stringify(window.installedLoops)),[{head:"120",bytes:1234,ms:42}]);
  const shape={spine:4,blocks:Array(12),closed:false};
  runInNewContext(run,{...env,accepted:true,proposal:{shape}});
  assert.deepEqual(JSON.parse(JSON.stringify(window.installedLoops[1])),
    {head:"120",bytes:1234,ms:42,closed:false,spine:4,blocks:12});
  runInNewContext(run,{...env,accepted:true,proposal:{shape,selection:{applied:"feasible"}}});
  assert.equal(window.installedLoops[2].applied,"feasible");
  const selection={reason:"direct-continuation",tried:"continuation",applied:"path"};
  runInNewContext(run,{...env,accepted:true,proposal:{shape,selection}});
  assert.deepEqual(JSON.parse(JSON.stringify(window.installedLoops[3])),
    {head:"120",bytes:1234,ms:42,closed:false,spine:4,blocks:12,...selection});
  const legacy=reportLoopInstall(old,"drive");
  const body=legacy.slice(legacy.indexOf("const notice = new BroadcastChannel"),legacy.indexOf("notice.close();"));
  assert.match(body,/notice\.postMessage\(receipt\)/);
  assert.doesNotMatch(body,/proposal/);
});

test("view sampling copies only perspective draws for the matching present",()=>{
  const source=readFileSync(new URL("../lib/browser/server-worker.js",import.meta.url),"utf8");
  assert.throws(()=>attachViewRecorder(source+source),/ambiguous/);
  const patched=attachViewRecorder(source);
  assert.equal(patched.split("recordView(q)").length,2);
  const control=new Int32Array(new SharedArrayBuffer(20));
  const words=new Uint32Array(new SharedArrayBuffer(21*4));
  const record=createViewRecorder({driveControl:control,driveView:words});
  const values=new Uint32Array(476);
  const f=new Float32Array(values.buffer);
  const draw=()=>record({command:23,bytes:new Uint8Array(values.buffer)});
  const present=()=>record({command:4});
  values[2]=0x112;
  f[48]=1;
  f[61]=-0;
  f[75]=1;
  draw();
  present();
  assert.equal(words[1],0);
  control[0]=1;
  control[1]=17;
  draw();
  draw();
  values[2]=4;
  draw();
  values[2]=2;
  f[79]=1;
  draw();
  f[79]=0;
  f[61]=0;
  draw();
  values.fill(0);
  present();
  assert.deepEqual([...words.slice(0,5)],[17,5,3,2,1]);
  assert.equal(words[5],0x3f800000);
  assert.equal(words[18],0x80000000);
  control[1]++;
  present();
  assert.deepEqual([...words.slice(0,5)],[18,0,0,0,0]);
});

function clockFixture() {
  const src=readFileSync(new URL("../lib/browser/frame-clock.js",import.meta.url),"utf8");
  let control;
  const api=runInNewContext(src+"\n;("+installDriveClock.toString()+")('sample');"+
    "({createFrameClock,frameClockTime,updateFrameClock})",{
      postMessage(data) { control=structuredClone(data.control); },
    });
  const server=api.createFrameClock(40),client=structuredClone(server);
  return {
    control,
    present:(now,active=true)=>api.updateFrameClock(server,now,active),
    time:now=>api.frameClockTime(client,now),
  };
}

test("the isolated A01 clock advances one step per successful present and resumes normal pacing",()=>{
  const {control,present,time}=clockFixture();
  present(500);
  assert.equal(time(604),541);
  Atomics.store(control,0,1);
  present(604);
  assert.equal(time(1000),541);
  assert.equal(time(300),541);
  present(2000);
  assert.equal(time(2050),581);
  Atomics.store(control,3,60);
  present(2100);
  assert.equal(time(2200),641);
  present(2400);
  assert.equal(time(3500),681);
  assert.equal(Atomics.load(control,1),4);
  assert.equal(Atomics.load(control,2),0);
  Atomics.store(control,0,0);
  present(3600);
  assert.equal(time(3704),722);
  present(3704,false);
  assert.equal(time(4000),1018);
});

test("a clock-dependent wait breaks out and invalidates the drive",()=>{
  const {control,present,time}=clockFixture();
  Atomics.store(control,0,1);
  present(100);
  assert.equal(time(8100),100);
  assert.equal(Atomics.load(control,2),0);
  assert.equal(time(8500),500);
  assert.equal(Atomics.load(control,2),1);
  present(8600);
  assert.equal(time(8704),641);
});

test("the HUD reader distinguishes zero, blank, one and malformed segmented digits",()=>{
  const points=new Set();
  const light=(x,y)=>points.has(Math.round(x)+":"+y);
  const draw=(x,pattern,small=false)=>{
    const dx=small?3.3:8.7;
    const [a,b,c,d,e]=small?[747,750,753,756,759]:[769,775,783,791,798];
    const leds=[[x,a],[x+dx,b],[x+dx,d],[x,e],[x-dx,d],[x-dx,b],[x,c]];
    for (const i of pattern) points.add(leds[i].map(Math.round).join(":"));
  };
  assert.deepEqual(readRaceHud(light),{timeMs:null,speed:null,distance:null});
  draw(563.5,"012345");
  draw(602,"012345");
  draw(630,"0123456");
  draw(669.5,"012345");
  draw(698,"012345");
  draw(1209.5,"12");
  draw(1238,"01236");
  draw(1200.8,"12",true);
  draw(1212.1,"01346",true);
  draw(1223.3,"01236",true);
  assert.deepEqual(readRaceHud(light),{timeMs:8000,speed:13,distance:123});
  draw(1181,"6");
  assert.equal(readRaceHud(light).speed,null);
  points.clear();
  points.add("550:783");
  points.add("552:783");
  draw(573.5,"012345");
  draw(612,"012345");
  draw(640,"01346");
  draw(679.5,"1256");
  draw(708,"012");
  assert.equal(readRaceHud(light).timeMs,-2470);
});

test("the server control joins only its own page and aligns once before the start",()=>{
  const control=new Int32Array(new SharedArrayBuffer(16));
  let received=0;
  class Worker extends EventTarget {}
  class ImageBitmap {}
  const window={Worker};
  const server="https://example.test/server-worker.js";
  runInNewContext("("+receiveDriveClock.toString()+")('local',null)",{
    Worker,window,URL,ImageBitmap,document:{baseURI:server},
  });
  const deliver=(worker,kind)=>{
    worker.dispatchEvent(Object.assign(new Event("message"),{data:{kind,control}}));
  };
  const client=new window.Worker(server);
  client.addEventListener("message",()=>received++);
  deliver(new window.Worker("cpu-worker.js"),"local");
  deliver(client,"other");
  assert.equal(received,1);
  assert.equal(window.driveClock,undefined);
  deliver(client,"local");
  assert.equal(received,1);
  assert.equal(window.driveClock,control);
  deliver(client,"local");
  assert.equal(received,2);
  const original=()=>true;
  const ctx=Object.assign(Object.create({drawImage:original}),{globalCompositeOperation:"copy"});
  const canvas={isConnected:true,getContext:()=>ctx};
  window.raceHud=()=>({timeMs:canvas.timeMs});
  function present(tick,timeMs) {
    canvas.timeMs=timeMs;
    control[1]=tick;
    const step=Atomics.exchange(control,3,0);
    assert.equal(ctx.drawImage(new ImageBitmap()),true);
    return step;
  }
  for (const extra of [1,2,10]) {
    control[0]=1;
    control[1]=7;
    window.alignCountdown(canvas);
    const hook=ctx.drawImage;
    window.alignCountdown(canvas);
    assert.equal(ctx.drawImage,hook);
    present(8,-2550);
    present(9,null);
    assert.equal(control[3],0);
    let tick=10,time=-2470;
    for (let i=0;i<extra;i++) {
      present(tick,time);
      assert.equal(control[3],41);
      assert.equal(control[0],1);
      if (i<extra-1) {
        assert.equal(present(tick+1,time+40),41);
        assert.equal(present(tick+2,time+80),0);
        tick+=3;
        time+=120;
      }
    }
    assert.equal(present(tick+1,time+50),41);
    assert.equal(window.drivePhase,extra);
    assert.equal(control[0],2);
    assert.equal(control[3],40+(-(time+50))%40);
    assert.equal(ctx.drawImage,original);
    control[3]=0;
  }
  control[0]=1;
  control[1]=0;
  window.alignCountdown(canvas);
  present(3,-1010);
  present(4,-950); // unexpected jump of 60 ms
  assert.equal(window.drivePhase,-1);
  assert.equal(ctx.drawImage,original);
});

test("the presenter releases queued arrows exactly once and checks delivery",()=>{
  const inputs=[{frame:7,key:39},{frame:14,key:-39}];
  const control=new Int32Array(new SharedArrayBuffer(28));
  const events=[];
  let accept=true;
  const times=new Float64Array(new SharedArrayBuffer(16));
  const keys=createDriveKeys(control,inputs,event=>{
    events.push(event);
    if (accept) keys.accepted(event);
  },times);
  const down={vk:39,flags:1},up={vk:39,flags:3};
  keys.key(down);
  control[1]=control[4]=103;
  keys.key({vk:38,flags:1});
  keys.key(down);
  keys.key(up);
  control[1]=108;
  keys.present();
  assert.equal(events.length,2);
  control[1]=109;
  keys.present();
  keys.present();
  assert.equal(events.length,3);
  control[1]=116;
  keys.present();
  assert.deepEqual(events,[down,{vk:38,flags:1},down,up]);
  assert.deepEqual([...control.slice(5)],[109,116]);
  assert(times[0]>=performance.timeOrigin && times[1]>=times[0]);
  control[1]=control[4]=200;
  control[5]=0;
  keys.key(down);
  accept=false;
  control[1]=206;
  keys.present();
  assert.equal(control[5],-1);
  control[5]=0;
  control[1]=control[4]=300;
  control[1]+=6;
  keys.key(down);
  assert.equal(control[5],-1);
  assert.equal(events.length,5);
  assert.throws(()=>scheduleDriveKeys("clickFocus.key(event);",inputs),/Missing or ambiguous/);
});
