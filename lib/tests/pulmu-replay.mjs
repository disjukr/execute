// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";
import {instrumentRecording} from "../../dev/pulmu-record.mjs";
import {recordSlice} from "../../pulmu/bench/record.mjs";
import {replay} from "../../pulmu/bench/replay.mjs";
import {memoryFor} from "../../pulmu/bench/replay-memory.mjs";
import {decodeRecording} from "../../pulmu/bench/interval.mjs";
import {ABI,PC,STOP,MXCSR,FCW,FTW,LOCK,LOCK_MASK,FRAME_BYTES} from "../../pulmu/runtime/js/flat.mjs";
import {Compiler} from "../../pulmu/runtime/js/compiler.mjs";
import {PageSpace} from "../../pulmu/runtime/js/paged.mjs";
import {pulmuRunnerSources} from "../../pulmu/runtime/js/build.mjs";

const module=bridge("wasm-gc");
const start = 0x401000n;

function setup(hex,wide=true,offset=0) {
  const memory = new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const space = new PageSpace(module,memory);
  space.map(start,65536n,5);
  space.map(start+4096n,69632n,5);
  const data = Buffer.from(memory.buffer);
  Buffer.from(hex.replaceAll(" ",""),"hex").copy(data,65536+offset);
  const frame = new BigUint64Array(memory.buffer,0,FRAME_BYTES / 8);
  frame[PC]=start+BigInt(offset);
  frame[MXCSR]=0x1f80n;
  frame[FCW]=0x37fn;
  frame[FTW]=0xffffn;
  frame[LOCK]=4096n;
  frame[LOCK_MASK]=255n*64n;
  const config = {space,maximum:2n,longMode:wide,versionedLocks:true,lock:frame[LOCK],lockMask:frame[LOCK_MASK]};
  const sample = {version:1,abi:ABI,image:"test.exe",rva:offset,wide,stage:"test",parts:[]};
  return {data,frame,space,memory,sample,capture(budget) {
    const result = recordSlice(module,config,BigInt(budget));
    assert.ok(result.slice);
    sample.parts.push(result.slice);
    return result;
  }};
}

for (const wide of [true,false]) {
  test("record and replay aliased split operands across a code boundary, wide="+wide,()=>{
    // Read through EBX, store through the second alias pointed to by EDI.
    const {space,data,frame,sample,capture}=setup("8b03 83c001 8907 ffc9 75f5 ebfe",wide,4088);
    for (let i=0n; i<8192n; i+=4096n) {
      space.map(0x8000n+i,0x14000n+i,1);
      space.map(0xc000n+i,0x14000n+i,2);
    }
    data.writeUInt32LE(0x0ffffffd,0x14ffd);
    frame[3]=0x8ffdn;
    frame[7]=0xcffdn;
    frame[1]=12n;
    const {retired,slice}=capture(60);
    assert.equal(retired,60n);
    assert.equal(data.readUInt32LE(0x14ffd),0x10000009);
    assert.equal(slice.mappings.length-slice.pages.length,2);
    const result=replay(module,sample,{rounds:2,transfers:true});
    assert.equal(result.parts[0].counts.branch,12);
    assert.equal(result.parts[0].edges.length,12);
    assert.equal(result.parts[0].changedBytes,4);
    assert.equal(result.parts[0].tiers[0].installed,0);
    assert.ok(result.parts[0].tiers[3].installed>0);
    assert.equal(result.timings.length,4);
    for (const t of result.timings) assert.equal(t.samples.length,2);
  });
}

test("an external response restores changed memory and registers only after checking the trap",()=>{
  const {space,data,frame,sample,capture}=setup("8b03 0f31 0303 8903 ebfe");
  space.map(0xa000n,0x13000n,3);
  frame[3]=0xa000n;
  data.writeUInt32LE(19,0x13000);
  assert.equal(capture(64).stop,14);
  // The test host supplies a deterministic RDTSC result and changes a
  // data page. The replay must never execute a host instruction for it.
  frame[STOP]=0n;
  frame[0]=40n;
  data.writeUInt32LE(2,0x13000);
  assert.equal(capture(2).retired,2n);
  assert.equal(data.readUInt32LE(0x13000),42);
  const result=replay(module,sample,{rounds:0});
  assert.equal(result.response.reason,14);
  assert.ok(result.response.fields.includes(0));
  assert.equal(result.response.changedPages,1);
  const bad=structuredClone(sample);
  const frameBytes=Buffer.from(bad.parts[0].after,"base64");
  frameBytes[0]^=1;
  bad.parts[0].after=frameBytes.toString("base64");
  assert.throws(()=>replay(module,bad,{rounds:0}),/Reference frame/);
});

test("captures record near calls and returns, and reject a changed path or malformed mapping",()=>{
  const {space,frame,sample,capture}=setup("e803000000 ebfe 90 ffc0 c3");
  space.map(0x9000n,0x13000n,3);
  frame[4]=0x9800n;
  capture(3);
  const {parts:[part]}=replay(module,sample,{rounds:0,transfers:true});
  assert.deepEqual(part.edges.map(e=>e[1]),["call","return"]);
  const bad=structuredClone(sample);
  const trace=Buffer.from(bad.parts[0].pcs,"base64");
  trace[8]^=1;
  bad.parts[0].pcs=trace.toString("base64");
  assert.throws(()=>replay(module,bad,{rounds:0}),/Reference diverged/);
  bad.parts[0].mappings[0][1]=99;
  assert.throws(()=>decodeRecording(bad),/mapping/);
  assert.throws(()=>decodeRecording({...sample,abi:ABI+1}),/version/);
});

test("separate pointer loads and adjacent copies from unrelated stores",()=>{
  const {space,data,frame,sample,capture}=setup("488b03 488907 488b00 8907 891f");
  space.map(0x8000n,0x14000n,3);
  frame[3]=0x8000n;
  frame[7]=0x8040n;
  data.writeBigUInt64LE(0x8010n,0x14000);
  data.writeBigUInt64LE(0x8020n,0x14010);
  capture(5);
  const {parts:[{counts}]}=replay(module,sample,{rounds:0});
  assert.equal(counts.copyPairs,1);
  assert.equal(counts.pointerLoad,1);
  assert.equal(counts.load,1);
  assert.equal(counts.store,3);
});

for (const wide of [false,true]) {
  test("rebuild process translations and exercise both reader counts, wide="+wide,()=>{
    const {space,frame,data,sample,capture,memory}=setup("8b03 01c2 ffc9 75f8",wide);
    space.map(0x8000n,0x14000n,3);
    frame[3]=0x8000n;
    frame[1]=1000n;
    data.writeUInt32LE(13,0x14000);
    // Mirror the translation entry that the host supplies to the adapter.
    space.tagOffset=2048;
    const tags=new BigUint64Array(memory.buffer,space.tagOffset,192);
    tags[8]=0x8003n;
    tags[8+64]=0x14000n;
    capture(4000);
    const mapping=sample.parts[0].mappings.find(([va])=>va==="8000");
    assert.equal(mapping[3],3);
    if (!wide) mapping[3]=7;
    const stats=mode=>replay(module,sample,{rounds:0,memory:mode}).parts[0].tiers;
    const checked=stats("checked");
    const shared=stats("shared");
    const exclusive=stats("exclusive");
    for (const i of [0,1,2,3]) {
      assert.equal(shared[i].dataWalks,1,"tier "+i);
      assert.ok(checked[i].dataWalks>shared[i].dataWalks,"tier "+i);
      assert.ok(exclusive[i].dataWalks<=shared[i].dataWalks);
    }
    assert.equal(frame[2],13000n);
    const first=sample.parts[0].mappings.find(([va])=>va==="401000");
    first[4]=true;
    const stable=stats("shared");
    assert.ok(stable[1].calls<shared[1].calls);
    mapping[3]=4;
    assert.throws(()=>decodeRecording(sample),/cached rights/);
    assert.throws(()=>stats("unknown"),/memory policy/);
  });
}

test("Wasm page service separates rights and aliases across both table collisions",()=>{
  const high=1n<<63n;
  const part={pages:[{}, {}, {}],map:new Map([
    [0n,{index:0,rights:1,cache:1}],
    [high,{index:1,rights:3,cache:3}],
    [0x4000n,{index:2,rights:5,cache:0}],
    [0x5000n,{index:2,rights:3,cache:0}],
  ])};
  for (const trace of [false,true]) {
    const {config:{space,lock},calls}=memoryFor(module,part,true,"shared",trace);
    const tags=new BigUint64Array(space.memory.buffer,space.tagOffset,192);
    const {page}=space;
    assert.equal(page(3n,1),65536n);
    assert.equal(page(4n,2),-1n);
    assert.equal(tags[0],1n);
    assert.equal(page(high,2),69632n);
    assert.equal(page(high+6n,1),69632n);
    assert.equal(tags[0],high|3n);
    assert.equal(tags[64],69632n);
    assert.equal(tags[128],lock+17n*64n);
    assert.equal(page(5n,1),65536n);
    assert.equal(page(high,4),-1n);
    const epoch=space.epoch();
    assert.equal(page(0x5000n,2),73729n);
    assert.ok(space.epoch()>epoch);
    assert.equal(tags[5],0n);
    if (trace) assert.deepEqual(calls,{read:3,write:3,fetch:1,walks:5});
  }
});

test("AOT prepares mutable page entries when a code poll cuts across a loop",()=>{
  // Five instructions per trip. The 64-instruction poll rotates through
  // all five possible restart PCs, including fallthroughs.
  const {frame,sample,capture}=setup("ffc0 90 90 ffc9 75f8");
  frame[1]=300n;
  capture(1500);
  const r=replay(module,sample,{rounds:1});
  assert.equal(frame[0],300n);
  assert.ok(r.parts[0].tiers[3].aot>1000);
});

test("replay observed branches with cold and warm untraced lookups",()=>{
  const {frame,sample,capture}=setup("ffc0 90 90 ffc9 75f8");
  frame[1]=300n;
  capture(1500);
  const r=replay(module,sample,{observed:true,rounds:1});
  assert.equal(r.observed,true);
  for (const i of [1,2]) {
    const stats=r.parts[0].tiers[i];
    assert.ok(stats.jit>0 && stats.jit<1500);
    assert.ok(stats.compiled>0 && stats.emittedBytes>=8*stats.compiled);
    assert.equal(stats.warm.codeFetches,0);
  }
});

test("a faulting instruction is attempted once and never charged",()=>{
  const {frame,sample,capture}=setup("8b03");
  frame[3]=0x9000n;
  const result=capture(16);
  assert.equal(result.retired,0n);
  assert.equal(result.stop,7);
  assert.equal(replay(module,sample,{rounds:0}).retired,0);
});

test("interleaved writes check the prior bytes before changing a branch input",()=>{
  const {space,data,frame,sample,capture}=setup("8903 8b0b 83f92a 7401 90 ffc0");
  space.map(0x8000n,0x14000n,3);
  const page=space.page;
  let seen=0;
  space.page=(va,access)=>{
    if (va===0x8000n && access===1 && !seen++) data.writeUInt32LE(42,0x14000);
    return page(va,access);
  };
  frame[0]=7n;
  frame[3]=0x8000n;
  const {slice}=capture(5);
  assert.equal(frame[0],8n);
  assert.equal(slice.inputs.length,1);
  assert.equal(slice.inputs[0][0],1);
  const result=replay(module,sample,{rounds:2});
  assert.equal(result.parts[0].externalWrites,1);
  const bad=structuredClone(sample);
  bad.parts[0].inputs[0][3]=Buffer.alloc(4).toString("base64");
  assert.throws(()=>replay(module,bad,{rounds:0}),/differs before external write/);
  bad.parts[0].inputs[0][1]=0;
  assert.throws(()=>decodeRecording(bad),/external write/);
  delete bad.parts[0].inputs;
  assert.throws(()=>replay(module,bad,{rounds:0}),/Reference diverged/);
});

test("reusing a private heap discards prior instructions, permissions and observers",()=>{
  const {space,data,frame,sample}=setup("8b03");
  const session={};
  const config={space,session,maximum:2n,longMode:true,versionedLocks:true,
    lock:frame[LOCK],lockMask:frame[LOCK_MASK]};
  frame[3]=0x8000n;
  space.map(0x8000n,0x14000n,1);
  data.writeUInt32LE(0xdeadbeef,0x14000);
  const a=recordSlice(module,config,1n).slice;
  const heap=session.cpu;
  assert.equal(frame[0],0xdeadbeefn);
  assert.equal(a.mappings.find(([va])=>va==="8000")[2],1);
  // Reuse the original PC after replacing the backing code and data.
  space.map(start,0x18000n,5);
  data.writeUInt16LE(0x0389,0x18000);
  space.map(0x8000n,0x15000n,2);
  frame[PC]=start;
  const b=recordSlice(module,config,1n).slice;
  assert.equal(session.cpu,heap);
  assert.equal(data.readUInt32LE(0x15000),0xdeadbeef);
  assert.equal(b.mappings.find(([va])=>va==="8000")[2],2);
  for (const slice of [a,b]) replay(module,{...sample,parts:[slice]},{rounds:0});
});

function workerRecording(game, spacing) {
  const {space,memory,frame}=setup("ffc0 ebfc");
  const original=pulmuRunnerSources(new Uint8Array())["run.js"];
  const server=[
    "const keyGeneration = new Int32Array(new SharedArrayBuffer(4));",
    "function receive({data:msg,currentTarget}) {}",
    "return {keyGeneration:keyGeneration.buffer,receive};",
  ].join("\n");
  const assets=new Map([["run.js",Buffer.from(original)],["server-worker.js",Buffer.from(server)]]);
  instrumentRecording(".",assets,game,spacing);
  const messages=[];
  const {recordControl,receive}=new Function("postMessage",assets.get("server-worker.js"))(
    data=>messages.push(data));
  assert.equal(messages.shift().control,recordControl);
  const create=new Function("postMessage",assets.get("run.js")+"\nreturn createPulmuProcessor;")(
    data=>receive({data}));
  const core={pulmuPage:space.page,pulmuEpoch:space.codeVersion};
  const run=create(null,core,memory,2n,String,{tid:1,recordControl,cpuCompiler:module,cpuExecution:Compiler.execution(module)},
    ()=>[{base:start,end:start+4096n,name:game==="tm"?"TmForever.exe":"UnityPlayer.dll"}]);
  return {run,space,frame,messages,recordControl,original};
}

test("private worker records a real prefix once, then runs the exact remaining budget",()=>{
  const {run,space,frame,messages,recordControl,original}=workerRecording("helltaker");
  assert.equal(run(0n,10000n,false,0,0n,space.epoch()),10000n);
  assert.equal(frame[0],5000n);
  assert.equal(messages.length,1);
  assert.equal(replay(module,messages[0].sample,{rounds:0}).retired,8192);
  assert.equal(messages[0].sample.stage,"unity");
  assert.equal(recordControl[2],1);
  assert(!original.includes("recordProcess"));
});

test("A01 samples count retired instructions per stage and reset for driving",()=>{
  const {run,space,frame,messages,recordControl}=workerRecording("tm",{loading:20000,driving:10000});
  for (const stage of [0,2,2,2,0,3,3]) {
    Atomics.store(recordControl,0,stage);
    assert.equal(run(0n,10000n,false,0,0n,space.epoch()),10000n);
  }
  assert.equal(frame[0],35000n);
  assert.deepEqual(messages.map(({sample:s})=>[s.stage,s.retiredBefore]),[
    ["loading","0"],["loading","20000"],["driving","0"],["driving","10000"],
  ]);
  for (const {sample} of messages) {
    const result=replay(module,sample,{rounds:0});
    assert.equal(result.retired,8192);
    assert.equal(result.retiredBefore,sample.retiredBefore);
  }
  assert.throws(()=>workerRecording("tm",{driving:0}),RangeError);
  assert.throws(()=>decodeRecording({...messages[0].sample,retiredBefore:"-1"}),/stage position/);
});
