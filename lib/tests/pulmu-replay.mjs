// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";
import {instrumentRecording} from "../../dev/pulmu-record.mjs";
import {recordSlice} from "../../pulmu/bench/record.mjs";
import {bind,replay,sameState} from "../../pulmu/bench/replay.mjs";
import {physicalWidths,projectLowWord} from "../../pulmu/bench/widths.mjs";
import {boundaries} from "../../pulmu/bench/boundaries.mjs";
import {decompose,disassemble} from "../../pulmu/bench/costs.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {assemble,benchCycles,checkedCuts,cycleRanges,compareCycles,directMemory} from "../../pulmu/bench/cycle.mjs";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {pairedGaps} from "../../pulmu/bench/gap.mjs";
import {benchExit,exitRanges} from "../../pulmu/bench/exit.mjs";
import {probeSlots} from "../../pulmu/bench/slots.mjs";
import {pe32Cases} from "../../pulmu/bench/pe32-cases.mjs";
import {comparePe32,pe32Source} from "../../pulmu/bench/pe32.mjs";
import {countCycleMappings} from "../../pulmu/bench/mapping-probes.mjs";
import {loopEntries,recordedLoop} from "../../pulmu/bench/call-loop.mjs";
import {benchRecovery} from "../../pulmu/bench/recovery.mjs";
import {memoryFor} from "../../pulmu/bench/replay-memory.mjs";
import {decodeRecording,describePart} from "../../pulmu/bench/interval.mjs";
import {ABI,DATA_BASES,PC,STOP,FAULT,MXCSR,FCW,FSW,FTW,LOCK,LOCK_MASK,FRAME_BYTES,writeFlags} from "../../pulmu/runtime/js/flat.mjs";
import {Compiler} from "../../pulmu/runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../../pulmu/runtime/js/optimize.mjs";
import {ReferenceCpu} from "../../pulmu/reference/bridge/cpu.mjs";
import {PageSpace,PagedCpu,packTransfer} from "../../pulmu/runtime/js/paged.mjs";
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
    const result=replay(module,sample,{rounds:2,transfers:true,checkpoints:true});
    assert.ok(result.parts[0].checkpoints>24);
    assert.equal(result.parts[0].counts.branch,12);
    assert.equal(result.parts[0].edges.length,12);
    assert.equal(result.parts[0].changedBytes,4);
    assert.equal(result.parts[0].tiers[0].installed,0);
    assert.ok(result.parts[0].tiers[3].installed>0);
    assert.equal(result.timings.length,4);
    for (const t of result.timings) assert.equal(t.samples.length,2);
  });
}

test("WAT for deeply nested PE32 repairs can exceed the pipe buffer",()=>{
  // Over 8 MiB of indentation for only 9,000 instructions.
  const blocks=512,n=9000;
  const bytes=assemble("(module (func "+"block ".repeat(blocks)+"nop ".repeat(n)+
    "end ".repeat(blocks)+"))");
  assert.equal(disassemble(bytes).filter(line=>line==="nop").length,n);
});

test("synthetic i386 recordings run through the PE32 comparison without external files",()=>{
  const sources=["before","after"].map(name=>pe32Source(name,module));
  const seen=new Set();
  for(const sample of pe32Cases(module)) {
    const {wide,parts}=decodeRecording(sample);
    assert.equal(wide,false);
    assert.equal(parts.length,1);
    const [part]=parts;
    if(sample.stage==="palette" || sample.stage==="calibrate"){
      const constant=part.map.get(0x530000n);
      assert.equal(constant.cache,1);
      assert.equal(constant.rights,1);
    }
    if(sample.stage==="tagcopy" || sample.stage==="tagpush"){
      const rw=[...part.map].filter(([,m])=>m.cache===7);
      assert.equal(rw.length,2);
      const slots=rw.map(([va])=>((va>>12n)^(va>>18n))&63n);
      assert.equal(slots[0],slots[1]);
    }
    const run=comparePe32(sources,part,{warmup:2,rounds:2,repeats:2,cuts:true});
    assert.equal(run.retired,6144);
    assert.ok(run.stops>32);
    for(const result of run.results) assert.ok(result.counters.jit>6000,sample.stage);
    assert.ok(!seen.has(sample.stage),"duplicate PE32 workload "+sample.stage);
    seen.add(sample.stage);
  }
  for (const name of [
    "carrying","toggles","updateStream","countMemory",
    "spill","nested","member","blend","stack","locals","movsb","backward","overlap","intra","gap7rev",
    "stosb","stosbr","stosw","stosdr","stosdz","stoss","struct","pointer","bytes","shorts",
    "stream","bins","votes","thresholds","filters","atomic","consume","layers","tiles","scatter","sum","find","links","link2","nodes","gather","fields",
    "cells","floats","stereo","extents","freload","fquad","fcompare","fwide","fdwords","fscaled","foperand","fdcmp","fmixed",
    "fdown","fup","ftruncate","fcontrol","mxcontrol","fchange",
    "fcells","fstack","fzero","fround","fround64","fist16","fist32","fist64","fisttp",
    "flags","pairs","jumps",
    "save","slots","tagcopy","tagpush","moffs","segmented","dispatch","jump","palette","calibrate","project","overprint",
    "blend4","feed4","ratio4","merge4","filterRare","filterHalf","filterOften",
    "toInt","toIntMix","roundInt","toIntD","toInt4","roundInt4","toFloat4",
    "stackReads","stackWrites","stackFReads",
  ]) assert.ok(seen.has(name),name);
});

test("paired PE32 replay keeps the same offers and counts frame accesses off the clock",()=>{
  const {space,data,frame,sample,capture}=setup("8b03 83c001 8903 49 75f6 ebfe",false);
  space.map(0x8000n,0x14000n,3);
  frame[3]=0x8000n;
  frame[1]=64n;
  assert.equal(capture(320).retired,320n);
  assert.equal(data.readUInt32LE(0x14000),64);
  for(const row of sample.parts[0].mappings) {
    if(row[2]&4) row[4]=true;
    else row[3]=7;
  }
  const [part]=decodeRecording(sample).parts;
  const sources=["before","after"].map(name=>pe32Source(name,module));
  const result=comparePe32(sources,part,{warmup:2,rounds:3,repeats:3,slots:true,cuts:true,reverse:true});
  assert.ok(result.stops>16);
  assert.equal(result.results.length,2);
  const [a,b]=result.results;
  assert.ok(a.counters.jit>300);
  assert.ok(a.probe.loads && a.probe.stores);
  assert.equal(a.probe.trace,false);
  assert.ok(a.probe.ops["i64.load32_u"]>=64);
  assert.ok(a.probe.ops["i64.store32"]>=64);
  assert.deepEqual(a.probe.ops,b.probe.ops);
  assert.equal(a.ms.length,3);
  assert.deepEqual(a.pages.map(p=>p.sha256),b.pages.map(p=>p.sha256));
  assert.deepEqual(a.probe.reads,b.probe.reads);
  assert.deepEqual(a.probe.writes,b.probe.writes);
});

test("paired PE32 Tier 0 replay needs no JIT offers and reports slow handlers separately",()=>{
  // FLD/FSTP m80 keep both slow, even with prepared register moves.
  const {space,frame,sample,capture}=setup("8b03 01c2 db2b db3b 49 75f5 ebfe",false);
  space.map(0x8000n,0x14000n,3);
  frame[3]=0x8000n;
  frame[1]=32n;
  assert.equal(capture(192).retired,192n);
  const [part]=decodeRecording(sample).parts;
  const sources=["before","after"].map(name=>pe32Source(name,module,{tier0:true}));
  const run=comparePe32(sources,part,{warmup:2,rounds:2,repeats:2,cuts:true});
  assert.ok(run.stops>16);
  for(const {pages,counters,cold,ms} of run.results) {
    assert.equal(cold.directRetired,192);
    assert.ok(cold.handlerAttempts>=64);
    assert.ok(counters.replays>cold.replays);
    assert.ok(counters.batched<=192);
    assert.ok(counters.leaseRetired<=192);
    assert.equal(pages.length,0);
    assert.equal(counters.compiled,0);
    assert.equal(counters.jit,0);
    assert.equal(counters.directRetired,192);
    assert.ok(counters.handlerAttempts>=64);
    assert.equal(ms.length,2);
  }
  assert.throws(()=>comparePe32(sources,part,{slots:true}),/JIT bodies/);
  assert.throws(()=>pe32Source("invalid",module,{tier0:true,splitRepair:true}),/repair/);
});

test("paired PE32 split repairs execute straddling dwords without another repair",()=>{
  const {space,data,frame,sample,capture}=setup("8b03 83c001 8903 49 75f6 ebfe",false);
  space.map(0x8000n,0x14000n,3);
  space.map(0x9000n,0x16000n,3);
  frame[3]=0x8ffen;
  frame[1]=64n;
  data.writeUInt16LE(0xffff,0x14ffe);
  assert.equal(capture(320).retired,320n);
  assert.equal(data.readUInt16LE(0x14ffe),63);
  assert.equal(data.readUInt16LE(0x16000),1);
  for(const row of sample.parts[0].mappings) if(row[2]&4) row[4]=true;
  const [part]=decodeRecording(sample).parts;
  const sources=["before","after"].map(name=>pe32Source(name,module,{splitRepair:true}));
  for(const mode of ["exclusive","shared","checked"]) {
    const run=comparePe32(sources,part,{mode,warmup:2,rounds:2,repeats:2,cuts:true});
    assert.ok(run.stops>16);
    for(const {pages,counters} of run.results) {
      assert.ok(pages[0].wasmBytes>0);
      assert.ok(counters.jit>300,mode);
      assert.equal(counters.repairs,0);
    }
  }
});

test("a forward PE32 fill measures exactly the recorded byte prefixes across two unrelated frames",()=>{
  function captureFill(code="f3aa",flags=0x202n) {
    const {space,data,frame,sample,capture}=setup(code+" cc",false);
    space.map(0x8000n,0x16000n,3);
    space.map(0x9000n,0x14000n,3);
    frame[0]=0xff00a5n;
    frame[1]=34n;
    frame[7]=0x8ffdn;
    writeFlags(frame,flags);
    assert.equal(capture(33).retired,33n);
    for(const row of sample.parts[0].mappings) if(row[2]&4) row[4]=true;
    if(code==="f3aa" && flags===0x202n) {
      assert.equal(data.readUInt32LE(0x16ffc),0xa5a5a500);
      assert.equal(data.readUInt32LE(0x14000+28),0xa5a5);
    }
    return sample;
  }
  const sample=captureFill();
  for(const mode of ["exclusive","shared"]) {
    const options={pageLoop:start,lengths:[1],limit:16,rounds:0,warmup:0,mode,
      extra:calculation("fill"),checkpoints:true};
    const x=benchCycles(module,sample,{...options,compare:module,byteFills:true});
    assert.notEqual(x.tier1[0].sha256,x.candidate.tier1[0].sha256);
    assert.equal(x.trips,32);
    assert.equal(x.cuts,32);
    assert.equal(x.gap.reference,"fill");
    assert(x.audit.every(a=>a.jit===x.instructions && !a.misses && !a.repairs));
    assert.throws(()=>benchCycles(module,captureFill("f3aa",0x602n),options),/forward PE32/);
    assert.throws(()=>benchCycles(module,captureFill("f3ab"),options),/REP STOSB/);
  }
  assert.throws(()=>calculation("fill","ignored"),/No native control/);
});

test("PE32 Tier 1 jobs can request the guarded REP STOSB emitter per page or region",()=>{
  const bytes=new Uint8Array(4096).fill(0xcc);
  bytes.set([0xf3,0xaa]);
  const optimize=createPulmuOptimizer(module), fills=createPulmuOptimizer(module,{byteFills:true});
  for (const region of [false,true]) {
    const job={bytes,longMode:false,tier:"tier1",shared:2,maximum:2n,advice:"returns",
      ...(region ? {windows:[{delta:0n,length:4096}],entries:[0n],edges:[],atomicEpoch:true}
        : {entries:[0],hints:Uint32Array.of(0)})};
    const base=optimize(job), fast=optimize({...job,byteFills:true});
    assert(fast.module && base.module);
    assert.notEqual(fast.wasmBytes,base.wasmBytes);
    assert.equal(fast.wasmBytes,fills(job).wasmBytes);
    assert.equal(optimize(job).wasmBytes,base.wasmBytes);
  }
});

function checkedSpan(address) {
  return [
    "(if (i64.gt_u (i64.add (i64.and (global.get "+address+") (i64.const 4095)) "+
      "(global.get $span)) (i64.const 4096)) (then unreachable))",
    "(if (i64.eqz (i64.and (i64.const 1) (i64.atomic.load (i64.add "+
      "(i64.load (i64.const "+LOCK*8+")) (i64.and (i64.load (i64.const "+LOCK_MASK*8+")) "+
      "(i64.xor (i64.shr_u (global.get "+address+") (i64.const 6)) "+
        "(i64.shr_u (global.get "+address+") (i64.const 14)))))))) (then unreachable))",
  ];
}

// Inspect both physical ranges while the copy is still in progress.
function countedCopy(bytes,env) {
  const lines=disassemble(bytes);
  const entry=lines.findIndex(s=>s.startsWith("(func $f "));
  assert(entry>0);
  let found=false;
  for(let i=lines.length-1;i>entry;--i)if(lines[i].startsWith("memory.copy")) {
    found=true;
    lines.splice(i,0,"global.set $span","global.set $source","global.set $dest",
      ...checkedSpan("$source"),...checkedSpan("$dest"),
      "(global.set $copies (i32.add (global.get $copies) (i32.const 1)))",
      "(global.set $amount (i64.add (global.get $amount) (global.get $span)))",
      "global.get $dest","global.get $source","global.get $span");
  }
  assert(found);
  lines.splice(entry,0,'(global $source (mut i64) (i64.const 0))',
    '(global $dest (mut i64) (i64.const 0))',
    '(global $span (mut i64) (i64.const 0))',
    '(global $copies (export "copies") (mut i32) (i32.const 0))',
    '(global $amount (export "amount") (mut i64) (i64.const 0))');
  return new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env}).exports;
}

test("PE32 REP MOVS holds both physical writer stripes through each synchronized copy",()=>{
  const a=0x8000n,b=0x9000n;
  const part={map:new Map([[start,{index:0,rights:5,cache:0}],
    [a,{index:1,rights:3,cache:3}],[b,{index:2,rights:3,cache:3}]]),
    pages:Array.from({length:3},()=>({}))};
  for(const mode of ["shared","checked"])for(const splitRepair of [false,true]) {
    const m=directMemory(module,part,false,mode);
    const compiler=new Compiler(module);
    const code=Buffer.from("f3a40f0b","hex");
    compiler.load(code,start,false);
    const bytes=compiler.compile([start],m.maximum,{tier:1,paged:true,shared:2,relocate:true,
      splitRepair,deopt:!splitRepair,hints:Uint32Array.of(0)});
    const run=countedCopy(bytes,m.env),f=m.frame;
    const stamps=new BigUint64Array(m.env.memory.buffer,Number(f[LOCK]),2048);
    const mask=f[LOCK_MASK];
    for(const collide of [false,true])for(const reverse of [false,true]) {
      const [src,dst]=reverse?[2,1]:[1,2];
      const offset=reverse?4095n:0n;
      f.fill(0n,0,LOCK);
      f[LOCK_MASK]=collide?0n:mask;
      f[PC]=start;
      f[6]=(reverse?b:a)+offset;
      f[7]=(reverse?a:b)+offset;
      f[1]=2500n;
      writeFlags(f,reverse?0xcd7n:0x8d7n);
      m.pages[dst].fill(0xfe);
      for(let j=0;j<4096;j++)m.pages[src][j]=j%251;
      stamps.fill(0n);
      if(collide)stamps[0]=0xfffffffffffffffen;
      run.amount.value=0n;
      assert.equal(run.f(0n,start,m.epoch,0n,2500n),2500n);
      assert.equal(f[PC],start+2n);
      assert.equal(f[1],0n);
      assert(run.amount.value>=2496n);
      const first=reverse?1596:0;
      assert(m.pages[dst].subarray(first,first+2500).equals(m.pages[src].subarray(first,first+2500)));
      assert.equal(m.pages[dst][reverse?1595:2500],0xfe);
      let changed=0;
      for(let i=0;i<stamps.length;i+=8){
        assert.equal(stamps[i]&1n,0n);
        if(stamps[i])++changed;
      }
      assert.equal(changed,collide?1:2);
      if(collide)assert.equal(stamps[0],0xfffffffffffffffen);
    }
    // A hazardous overlap feeds the bytes already stored back into
    // later loads. The copy count must grow logarithmically with length.
    f[LOCK_MASK]=mask;
    for(const reverse of [false,true])for(const distance of [1,3,17]) {
      const src=reverse?1100:128,dst=src+(reverse?-distance:distance);
      f.fill(0n,0,LOCK);
      f[PC]=start;
      f[6]=a+BigInt(src);
      f[7]=a+BigInt(dst);
      f[1]=509n;
      writeFlags(f,reverse?0xcd7n:0x8d7n);
      const page=m.pages[1];
      for(let j=0;j<4096;j++)page[j]=j%137;
      const expected=Buffer.from(page);
      for(let j=0;j<509;j++) {
        const offset=reverse?-j:j;
        expected[dst+offset]=expected[src+offset];
      }
      run.amount.value=0n;
      run.copies.value=0;
      assert.equal(run.f(0n,start,m.epoch,0n,509n),509n);
      assert.equal(run.amount.value,508n);
      assert(run.copies.value<=10);
      assert.deepEqual(page,expected);
    }
  }
});

function countedFill(bytes,env,vector=false) {
  const lines=disassemble(bytes);
  const entry=lines.findIndex(s=>s.startsWith("(func $f "));
  assert(entry>0);
  const at=lines.findIndex(s=>s.startsWith(vector?"v128.store":"memory.fill"));
  assert(at>entry);
  // Observe the exact range and the real writer generation inside
  // the module. Do not rely on the final contents to prove ordering.
  lines.splice(at,0,vector?"(global.set $span (i64.const 16))":"global.set $span",
    "global.set $pattern","global.set $dest",
    ...checkedSpan("$dest"),
    "(global.set $amount (i64.add (global.get $amount) (global.get $span)))",
    "(global.set $largest (select (global.get $span) (global.get $largest) "+
      "(i64.gt_u (global.get $span) (global.get $largest))))",
    "global.get $dest","global.get $pattern",...(vector?[]:["global.get $span"]));
  lines.splice(entry,0,vector?'(global $pattern (mut v128) (v128.const i32x4 0 0 0 0))':
    '(global $pattern (mut i32) (i32.const 0))',
    '(global $dest (mut i64) (i64.const 0))',
    '(global $span (mut i64) (i64.const 0))',
    '(global $amount (export "amount") (mut i64) (i64.const 0))',
    '(global $largest (export "largest") (mut i64) (i64.const 0))');
  return new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env}).exports;
}

test("REP STOS expands only the published, mapped prefix of a string store",()=>{
  const low=0x8000n,top=0xfffff000n;
  const part={map:new Map([[start,{index:0,rights:5,cache:0}],
    [low,{index:1,rights:3,cache:3}],[low+4096n,{index:3,rights:3,cache:3}],
    [top,{index:4,rights:3,cache:3}],[0n,{index:2,rights:3,cache:3}]]),
    pages:Array.from({length:5},()=>({}))};
  for(const [wide,cursor32] of [[false,true],[true,false],[true,true]])
  for(const mode of ["exclusive","shared"])
  for(const [hex,width] of (cursor32?[["f3aa",1n],["66f3ab",2n],["f3ab",4n]]:[["f3aa",1n]])) {
    const input=Buffer.from((wide && cursor32?"67":"")+hex+"0f0b","hex");
    const direct=directMemory(module,part,wide,mode);
    const {config,pages}=memoryFor(module,part,wide,mode,false);
    const ref=new ReferenceCpu(config),compiler=new Compiler(module);
    compiler.load(input,start,wide);
    for(const tier of [1,2]) {
      const options={tier,shared:2,paged:true,relocate:true,deopt:true,
        hints:tier===1?Uint32Array.of(0):undefined};
      const original=compiler.compile([start],direct.maximum,options);
      const bulk=l=>l.startsWith("memory.fill") || l.startsWith("v128.store");
      assert.equal(disassemble(original).some(bulk),false);
      const bytes=compiler.compile([start],direct.maximum,{...options,byteFills:true});
      const label=[mode,wide,cursor32,tier,hex].join(" ");
      assert(bytes,label);
      assert(disassemble(bytes).some(bulk),label);
      const run=countedFill(bytes,direct.env,width>1n);
      const repeated=width>1n ? countedFill(bytes,direct.env) : run;
      function check(di,count,budget,back=false,es=0n,pattern=0xa5a512348097ce5an,active=run) {
        for(const all of [direct.pages,pages]) {
          all.forEach((p,i)=>p.fill(0xb0+i));
          input.copy(all[0]);
        }
        const f=direct.frame;
        f.fill(0n,0,LOCK);
        f[PC]=start;
        f[0]=pattern;
        f[1]=count;
        f[7]=di;
        f[DATA_BASES]=es;
        f[FCW]=0x37fn;
        f[FTW]=65535n;
        f[MXCSR]=0x1f80n;
        writeFlags(f,back?0xed7n:0xad7n);
        ref.frame.set(f.slice(0,LOCK));
        active.amount.value=active.largest.value=0n;
        const invoke=()=>active.f(0n,start,direct.epoch,0n,budget);
        const done=direct.scope?direct.scope(invoke):invoke();
        assert.equal(done,budget,label);
        assert.equal(ref.run(done),done);
        assert.deepEqual(f.slice(0,LOCK),ref.frame.slice(0,LOCK),label);
        assert.deepEqual(direct.pages,pages,label);
        assert(active.largest.value<=1023n*width,label);
        return active.amount.value;
      }
      assert.equal(check(0x60000n,0n,1n),0n);
      assert.equal(check(low,1n,1n),0n);
      if(width>1n) {
        // A vector may start on an unaligned address. Inspect the count
        // separately from the contents to cover the scalar suffix too.
        for(const back of [true,false]) {
          for(const n of [1n,2n,4n,5n,8n,9n,16n,17n,65n,257n]) {
            const copied=check(low+2049n,300n,n,back);
            assert.equal(copied,(n-1n)*width/16n*16n,label);
          }
          for(const word of [0n,0x57890000ccccccccn])
            assert.equal(check(low+2049n,67n,67n,back,0n,word,repeated),66n*width,label);
          assert(check(low+4096n+(back?64n:-64n),1100n,1025n,back)>0n,label);
          assert(check(0x200000000n+(back?64n:-64n),0x100000040n,64n,back)>0n,label);
          if(!wide)assert(check(low+4032n,128n,128n,back,width*2n)>0n,label);
        }
        continue;
      }
      for(const n of [1n,2n,3n,16n,1023n,1024n,1025n,1904n,2049n,4095n,4096n,4097n]) {
        const copied=check(low,4097n,n);
        if(n<=1024n) assert.equal(copied,n-1n,label);
        else assert(copied>=n-6n,label);
      }
      assert.equal(check(low+4093n,11n,11n),9n,label);
      assert.equal(check(low+4099n,12n,12n,true),cursor32?10n:0n,label);
      if(mode==="shared") {
        // Unlike the low-bit-cleared translation in a normal data
        // mapping, a code alias must stop after exactly one byte.
        const page=direct.pages[1];
        page.fill(0xb1);
        const env={...direct.env,probe:()=>-1n,page:()=>BigInt(page.byteOffset)|1n};
        const alias=countedFill(bytes,env);
        const f=direct.frame;
        f.fill(0n,0,LOCK);
        f[PC]=start;
        f[0]=0x5an;
        f[7]=0x60000n;
        f[1]=14n;
        assert.equal(alias.f(0n,start,direct.epoch,0n,14n),1n);
        assert.equal(alias.amount.value,0n);
        assert.equal(f[STOP],9n);
        assert.equal(f[PC],start);
        assert.equal(f[7],0x60001n);
        assert.equal(f[1],13n);
        assert.equal(page.readUInt16LE(),0xb15a);
      }
      if(cursor32) {
        // Preserve high bits on the zero-count skip. A completed byte
        // must instead zero both upper halves for a 32-bit cursor.
        assert.equal(check(0x200008000n,0x100000000n,1n),0n);
        assert.equal(check(0x200008000n,0x100000005n,5n),4n);
        assert.equal(check(top+4094n,13n,13n),11n);
      } else {
        assert.equal(check(low,0x100000001n,3n),2n);
      }
      if(!wide) {
        // ES shifts the page boundary relative to the wrapped cursor.
        assert.equal(check(low+4086n,16n,16n,false,7n),13n);
      }
    }
  }
});

test("REP STOSB stops on the next protected page and resumes without repeating a byte",()=>{
  for(const wide of [true,false]) for(const tier of [0,1,2]) {
    const {space,memory,data,frame}=setup("f3aa 0f0b",wide);
    space.map(0x8000n,0x14000n,3);
    space.map(0x9000n,0x16000n,1);
    const cpu=new PagedCpu(module,{space,maximum:2n,tier,lock:4096n,lockMask:255n*64n,
      longMode:wide,versionedLocks:true,deopt:true,follow:"observed",byteFills:true,warmup:1});
    data.fill(0xff,0x14000,0x17000);
    frame[0]=0x73n;
    frame[7]=0x8c00n;
    frame[1]=1056n;
    assert.equal(cpu.run(333n),333n);
    assert.equal(frame[7],0x8d4dn);
    assert.equal(cpu.run(800n),691n);
    assert.equal(frame[PC],start);
    assert.equal(frame[7],0x9000n);
    assert.equal(frame[1],32n);
    assert.equal(frame[STOP],8n);
    assert.equal(frame[FAULT],0x9000n);
    assert(data.subarray(0x14c00,0x15000).every(x=>x===0x73));
    assert(data.subarray(0x15000,0x17000).every(x=>x===0xff));
    const stamps=new BigUint64Array(memory.buffer,4096,2048);
    for(let i=0;i<stamps.length;i+=8) assert.equal(stamps[i]&1n,0n);
    data[0x14fff]=0x12;
    space.map(0x9000n,0x16000n,3);
    assert.equal(cpu.run(32n),32n);
    assert.equal(frame[PC],start+2n);
    assert.equal(frame[1],0n);
    assert.equal(data[0x14fff],0x12);
    assert(data.subarray(0x16000,0x16020).every(x=>x===0x73));
    assert.equal(data[0x16020],0xff);
  }
});

test("PE32 REP STOS resumes a split pattern after a page fault in either direction",()=>{
  for(const tier of [0,1,2]) for(const back of [false,true])
  for(const [op,width] of [["66f3ab",2],["f3ab",4]]) {
    const {space,memory,data,frame}=setup(op+" 0f0b",false);
    space.map(0x8000n,0x14000n,back?1:3);
    space.map(0x9000n,0x16000n,back?3:1);
    const cpu=new PagedCpu(module,{space,maximum:2n,tier,lock:4096n,lockMask:255n*64n,
      longMode:false,versionedLocks:true,deopt:true,follow:"observed",byteFills:true,warmup:1});
    data.fill(0xb5,0x14000,0x17000);
    const pattern=Buffer.from("12345678","hex").subarray(0,width);
    const step=back?-width:width,split=0x8fff,base=split-37*step;
    frame[0]=0x987678563412n;
    frame[7]=BigInt(base);
    frame[1]=65n;
    writeFlags(frame,back?0xcd7n:0x8d7n);
    const expected=Buffer.alloc(0x2000,0xb5);
    function check(a,b) {
      for(let i=a;i<b;i++)pattern.copy(expected,base-0x8000+i*step);
      assert(data.subarray(0x14000,0x15000).equals(expected.subarray(0,4096)));
      assert(data.subarray(0x15000,0x16000).every(x=>x===0xb5));
      assert(data.subarray(0x16000,0x17000).equals(expected.subarray(4096)));
      const stamps=new BigUint64Array(memory.buffer,4096,2048);
      for(let i=0;i<stamps.length;i+=8)assert.equal(stamps[i]&1n,0n);
    }
    assert.equal(cpu.run(65n),37n);
    assert.equal(frame[PC],start);
    assert.equal(frame[7],BigInt(split));
    assert.equal(frame[1],28n);
    assert.equal(frame[STOP],8n);
    check(0,37);
    space.map(0x8000n,0x14000n,3);
    space.map(0x9000n,0x16000n,3);
    assert.equal(cpu.run(1n),1n);
    check(37,38);
    assert.equal(cpu.run(27n),27n);
    assert.equal(frame[PC],start+BigInt(op.length/2));
    assert.equal(frame[7],BigInt(base+65*step));
    assert.equal(frame[1],0n);
    check(38,65);
  }
});

test("string fill shortcuts exclude partial cursors, source reads and wide addresses with multi-byte stores",()=>{
  for(const wide of [false,true]) {
    const compiler=new Compiler(module);
    const excluded=wide?["f366ab","f3ab","f348ab"]:["67f3aa","67f366ab","67f3ab"];
    for(const hex of ["aa","f3a4",...excluded]) {
      compiler.load(Buffer.from(hex+"0f0b","hex"),start,wide);
      for(const tier of [1,2]) {
        const bytes=compiler.compile([start],2n,{tier,shared:2,paged:true,relocate:true,deopt:true,
          byteFills:true,hints:tier===1?Uint32Array.of(0):undefined});
        assert(bytes,[hex,wide,tier].join(" "));
        assert.equal(disassemble(bytes).some(l=>l.startsWith("memory.fill")||l.startsWith("v128.store")),false,hex);
      }
    }
  }
});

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

for (const wide of [false,true]) {
  test("replay compares worker promotion with baseline on the same branches, wide="+wide,()=>{
    // INC EAX / JMP second / ADD EBX,EAX / DEC ECX / JNZ first
    const {frame,sample,capture}=setup("ffc0 eb00 01c3 ffc9 75f6 cc",wide);
    frame[1]=800n;
    assert.equal(capture(4000).retired,4000n);
    const options={rounds:2,memory:wide ? "shared" : "exclusive",checkpoints:true};
    const result=replay(module,sample,{...options,promoteAfter:128});
    const {workers:[control,candidate],tiers,checkpoints}=result.parts[0];
    assert.equal(tiers.length,4);
    assert(checkpoints>10);
    assert.equal(control.worker.requests,0);
    assert.equal(control.afterFour.tier2,0);
    assert(control.afterFour.worker.baseline>0);
    assert(candidate.afterFour.worker.requests>0);
    assert(candidate.afterFour.worker.bytes>0);
    assert(candidate.afterFour.worker.installed>0);
    assert(candidate.afterFour.tier2>0);
    assert.equal(result.timings.length,4);
    assert.deepEqual(result.workerTimings.map(t=>t.tier),["worker","promote"]);
    for (const row of result.workerTimings) assert.equal(row.samples.length,2);
    for (const promoteAfter of [0,-1,1.5,NaN,2**31])
      assert.throws(()=>replay(module,sample,{promoteAfter}),/promotion threshold/);
  });
}

test("a specialized entry can refuse another PC after committing a store",()=>{
  for (const wide of [false,true]) for (const mode of ["exclusive","shared"]) {
    const {rows}=benchRecovery(module,{wide,mode,rounds:2,warmup:1,repeats:2});
    assert.deepEqual(rows.map(r=>r.audit.map(a=>[a.tier2,a.tier1,a.tier0])),[
      [[2,0,0],[2,0,0]],
      [[0,0,1],[0,0,1]],
      [[0,0,2],[0,2,0]],
      [[2,0,2],[2,2,0]],
      [[0,0,14],[0,14,0]],
    ]);
  }
});

test("profiled paths train on completed Tier 1 votes and replay call-free loops on both ISAs",()=>{
  for(const wide of [true,false]) {
    const {space,frame,sample,capture,data}=setup("85f6 750c ff03 e9f50f0000",wide);
    space.map(0x300000n,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    data.write("830302e9e80f0000",65536+16,"hex");
    data.write("ffc139d10f82f6efffff",69632,"hex");
    frame[2]=1000n;
    frame[3]=0x300000n;
    frame[6]=wide?1n:0n;
    assert.equal(capture(7*120).retired,840n);
    // Cross eight samples in each direction (one per 4093 calls).
    // Timing must compare the two original plans on every iteration.
    const result=replay(module,sample,{hotPath:true,rounds:2,memory:"exclusive",checkpoints:true,loopRepeats:160});
    const {regions:[baseline,path],loopBudgets,loopWindow,path:plan}=result.parts[0];
    assert.equal(plan.blocks,3);
    assert.equal(plan.crossings,120);
    const cycles=benchCycles(module,sample,{lengths:[7],limit:8,rounds:2,repeats:3,warmup:2});
    assert.equal(cycles.trips,119);
    assert.equal(cycles.gap,undefined);
    assert.equal(cycles.instructions,119*7);
    assert.equal(cycles.ranges.length,15);
    assert.equal(cycles.identical,true);
    assert.deepEqual(cycles.orders[0],cycles.orders[1].toReversed());
    assert.deepEqual(cycles.timings.map(t=>t.mode),
      ["tier1","tier2","fixed","tier1Dispatch","tier2Dispatch","fixedDispatch"]);
    for (const row of cycles.timings) assert.equal(row.ns.length,2);
    assert.deepEqual([plan.calls,plan.x87,plan.loop],[0,0,1]);
    assert.equal(loopBudgets,7);
    assert.equal(loopWindow.retired,119*7);
    assert.equal(path.tier2,840);
    assert(path.calls<baseline.calls);
    assert.deepEqual(loopWindow.timings.map(t=>[t.tier,t.jobsDuringTiming]),[["region",0],["path",0]]);
    assert.throws(()=>replay(module,sample,{hotPath:true,promoteAfter:7}),/one private path/);
    assert.throws(()=>replay(module,sample,{compareTier2:module}),/requires a private path/);
    const [same]=replay(module,sample,{hotPath:true,compareTier2:module,memory:"exclusive",
      rounds:2,loopRepeats:2,checkpoints:true}).parts;
    assert.equal(same.comparison.changed,false);
    assert.equal(same.comparison.original.regionBranches,0);
    assert.equal(same.comparison.candidate.regionDeadNodes,0);
    assert.throws(()=>replay(module,sample,{hotPath:true,foldRegion:true}),/requires a candidate/);
    const [fold]=replay(module,sample,{hotPath:true,compareTier2:module,foldRegion:true,
      memory:"exclusive",rounds:0,checkpoints:true}).parts;
    assert.equal(fold.comparison.original.regionDeadNodes,0);
    assert.equal(fold.regions[2].tier2,path.tier2);
    assert.equal(same.regions[2].tier2,path.tier2);
    assert.equal(same.loopBudgets,loopBudgets);
    assert.deepEqual(same.loopWindow.timings.map(t=>t.tier),["path","candidate"]);
  }
});

function recordedLeafCalls(code,wide) {
  const {space,data,memory,frame,capture,sample}=setup(code,wide);
  data.write("8d4101c3",69632,"hex");
  space.map(0x8000n,0x14000n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  space.tagOffset=2048;
  const tags=new BigUint64Array(memory.buffer,2048,128);
  tags[8]=0x8003n;
  tags[8+64]=0x14000n;
  frame[4]=0x8fc0n;
  return {frame,capture,sample};
}

test("recorded CALLs use one fewer dispatch per direct edge, even across an exit cut",()=>{
  for(const wide of [false,true]) {
    const {frame,capture,sample}=recordedLeafCalls("b929000000 e8f60f0000 85c0 75f2 cc",wide);
    assert.equal(capture(24).retired,24n);
    assert.equal(frame[0],42n);
    assert.equal(frame[4],0x8fc0n);
    const sites={caller:start,target:start+4096n,consumer:start+10n};
    for(const mode of ["shared","exclusive"]) {
      const result=benchCalls(module,sample,{...sites,mode,cuts:true,abi:"live"});
      assert.equal(result.trips,4);
      assert.deepEqual(result.lengths,[6,6,6,6]);
      assert.deepEqual(result.results.map(r=>[r.name,r.metrics.calls]),[
        ["groupTier1",12],["groupDispatch",12],["groupCall",8],["groupReturn",4],["groupValues",4],["groupLive",4]]);
      assert.deepEqual(result.results.at(-1).contract,[1,18,0,1,0,1,0,0,0]);
      for(const {cuts,metrics} of result.results) {
        assert.equal(cuts.count,24);
        assert.equal(metrics.retired,24);
        assert(!metrics.misses && !metrics.shortBudget);
      }
    }
    for(const leafOnly of [false,true])for(const mode of ["shared","exclusive"]) {
      const row=benchCalls(module,sample,{...sites,mode,abi:"live",prepared:true,leafOnly,rounds:2,repeats:1});
      assert.deepEqual(row.lengths,Array(4).fill(leafOnly?2:6));
      for(const item of row.results) {
        assert(Number.isFinite(item.prepared.dispatch.median),item.name);
        assert(item.prepared.ns.median>=0);
        assert.equal(item.metrics.retired,leafOnly?8:24);
      }
    }
    const focus={...sites,abi:"live,flags",prepared:true,rounds:2,repeats:1};
    const timed=benchCalls(module,sample,{...focus,timed:["groupLive","groupFlags"]});
    assert.deepEqual(timed.timings.map(r=>r.mode),["groupLive","groupFlags","groupLivePrepared","groupFlagsPrepared"]);
    assert(timed.results.every(r=>r.metrics.retired===24));
    assert.equal(timed.results.filter(r=>r.prepared).length,2);
    for(const names of [[],["groupLive","groupLive"],["unknown"],["groupLivePrepared"]])
      assert.throws(()=>benchCalls(module,sample,{...focus,timed:names}),/Invalid timed/);
    assert.throws(()=>benchCalls(module,sample,{...sites,consumer:start+12n}),/No complete/);
  }
});

test("call group comparisons pair the same ABI and the same exits across compiler builds",()=>{
  const {capture,sample}=recordedLeafCalls("b929000000 e8f60f0000 85c0 75f2 cc",false);
  assert.equal(capture(24).retired,24n);
  const opts={caller:start,target:start+4096n,consumer:start+10n,compare:module,abi:"live,adaptive",prepared:true};
  const saved=new Map();
  const cuts=benchCalls(module,sample,{...opts,cuts:true,save:(name,data)=>saved.set(name,data)});
  const byName=new Map(cuts.results.map(r=>[r.name,r]));
  const paired=cuts.results.filter(r=>r.pairedWith);
  assert.equal(paired.length,7);
  for(const r of paired) {
    const before=byName.get(r.pairedWith);
    assert.equal(r.hash,before.hash);
    assert.deepEqual(r.cuts,before.cuts);
    assert.equal(r.cuts.count,24);
    assert.equal(r.metrics.retired,24);
  }
  assert(saved.has("candidateGroupAdaptive"));
  assert.deepEqual(saved.get("groupAdaptive"),saved.get("candidateGroupAdaptive"));
  const timed=benchCalls(module,sample,{...opts,rounds:4,timed:["groupReturn","groupAdaptive"]});
  const times=name=>timed.timings.find(r=>r.mode===name).ns;
  assert.equal(timed.timings.length,8);
  for(const row of timed.results.filter(r=>r.pairedWith && r.ns)) {
    const prior=times(row.pairedWith),next=times(row.name);
    const oldBody=times(row.pairedWith+"Prepared"),body=times(row.name+"Prepared");
    assert.equal(row.faster,next.filter((n,i)=>n<prior[i]).length);
    assert.equal(row.prepared.faster,body.filter((n,i)=>n<oldBody[i]).length);
    const delta=body.map((n,i)=>n-oldBody[i]).sort((a,b)=>a-b);
    assert.equal(row.prepared.change.median,(delta[1]+delta[2])/2);
    assert(Number.isFinite(row.prepared.dispatchChange.median));
  }
  assert.throws(()=>benchCalls(module,sample,{...opts,inspect(){}}),/one call build/);
  assert.throws(()=>benchCalls(module,sample,{...opts,rounds:2,timed:["candidateGroupAdaptive"]}),/Invalid timed/);
});

test("indirect call controls reload a virtual target and preserve counter carry, stack and result flags",()=>{
  for(const first of [true,false])for(const paired of [false,true]) {
    const code=(first?"8b30":"8b08")+" 830500a0000001 "+(first?"8b068b4010":"8b118b5210")+
      " 831504a0000000 "+(first?"8d4c2420518d54242c52558bceffd0 837c242000752f":
        "8d44241c508d44242c5056ffd2 837c241c000f84ac000000");
    const {space,data,memory,frame,capture,sample}=setup(code,false);
    data.write("8b51048b44240483ec083b500475658b51243b5024755d",69632,"hex");
    data.write("8b5424148b442410c70201000000c7000000000083c408c20c00",69632+0x74,"hex");
    const alternate=start+4096n+256n;
    if(paired) {
      data[69632+0x17]=0xc3;
      data.write("8b51048b4424043b500475268b51103b5010751ec3",69632+256,"hex");
      data.write("8b4c240c8b542408c70101000000c70200000000c20c00",69632+256+0x32,"hex");
    }
    space.map(0x8000n,0x14000n,3);
    space.map(0xa000n,0x15000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    space.tagOffset=2048;
    const tags=new BigUint64Array(memory.buffer,2048,128);
    tags[10]=0xa003n;
    tags[74]=0x15000n;
    frame[0]=0x8100n;
    frame[first?5:6]=0x8400n;
    frame[4]=0x8fc0n;
    data.writeUInt32LE(0x8200,0x14100);
    data.writeUInt32LE(0x8300,0x14200);
    data.writeUInt32LE(Number(paired?alternate:start+4096n),0x14310);
    data.writeUInt32LE(1,paired?0x14210:0x14224);
    data.writeUInt32LE(first?0xffffffff:42,0x15000);
    const n=(first?28:27)-(paired?2:0);
    assert.equal(capture(n).retired,BigInt(n));
    assert.equal(data.readBigUInt64LE(0x15000),first?0x100000000n:43n);
    const options={caller:start,target:start+4096n,consumer:start+(first?36n:34n),tail:2,
      indirect:true,cuts:true,abi:"adaptive",...(paired?{alternate}:{prepared:true})};
    const validate=calculation("object-call");
    const result=benchCalls(module,sample,{...options,control(ctx) {
      const map=new Map(ctx.part.map),counter=map.get(0xa000n);
      assert.equal(counter.rights,2);
      assert.equal(counter.cache,3);
      map.set(0xa000n,{...counter,cache:2});
      assert.throws(()=>validate({...ctx,part:{...ctx.part,map}}),/Unproven range for counter/);
      return validate(ctx);
    }});
    assert.equal(result.control.name,"object-call");
    assert.deepEqual(result.lengths,[n]);
    if(paired) {
      assert.equal(result.alternateCalls,1);
      assert.equal(result.results.find(r=>r.name==="groupReturn").metrics.calls,3);
      assert.equal(result.results.find(r=>r.name==="groupPair").metrics.calls,1);
      assert.throws(()=>benchCalls(module,sample,{...options,prepared:true}),/real dispatcher/);
    } else {
      assert.deepEqual(result.results.map(x=>x.metrics.calls),[3,3,2,1,1,1]);
    }
    assert(result.results.every(x=>x.cuts.count===n));
    if(!paired)assert.throws(()=>benchCalls(module,sample,{...options,indirect:false}),/No complete/);
  }
});

test("the precision status control publishes the popped constant and the caller's result",()=>{
  for(const value of [16n,0x80000013n]) {
    const {frame,data,space,memory,sample,capture}=setup(
      "6a20 e8f90f0000 59 83e6ef 31c0 85f6 5e 0f94c0 5b c9 c3",false);
    // Five different mask tests, with a single precision spill on
    // the selected arm. Use a short, independently built helper.
    data.write("51518a4c240cf6c101751af6c1087515f6c1107510f6c104750bf6c1207406d9ebdd1c249b5959c3",69632,"hex");
    space.map(0x8000n,0x14000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    space.tagOffset=2048;
    const tags=new BigUint64Array(memory.buffer,2048,128);
    tags[8]=0x8003n;
    tags[72]=0x14000n;
    frame[4]=0x8fc0n;
    frame[5]=frame[4]+24n;
    frame[6]=value;
    frame[FCW]=0x7fn;
    frame[FSW]=0x302n;
    data.writeUInt32LE(0x77553311,0x14fc0);
    data.writeUInt32LE(0x22446688,0x14fc4);
    data.writeUInt32LE(0x8100,0x14fd8);
    data.writeUInt32LE(0x402000,0x14fdc);
    assert.equal(capture(30).retired,30n);
    assert.equal(frame[0],BigInt(value===16n));
    assert.equal(frame[FSW],0x122n);
    assert.equal(data.readBigUInt64LE(0x14fb0),0x400921fb54442d18n);
    const validate=calculation("fpstatus");
    const result=benchCalls(module,sample,{caller:start,target:start+4096n,consumer:start+7n,
      tail:9,cuts:true,prepared:true,abi:"adaptive",control(ctx) {
        const [w]=ctx.windows;
        for(const [key,x] of [[FCW,0x47fn],[FSW,0x800n],[FTW,0n],[5,0n],[DATA_BASES,1n]]) {
          const before=w.before.slice();
          before[key]=x;
          assert.throws(()=>validate({...ctx,windows:[{...w,before}]}),/Unproved x87/);
        }
        return validate(ctx);
      }});
    assert.equal(result.control.name,"fpstatus");
    assert(result.results.every(x=>x.cuts.count===30));
  }
});

test("guarded indirect calls share an alternate on the same page without replacing its Tier 1 entry",()=>{
  for(const wide of [false,true]) {
    const step=wide?8:4;
    const {space,data,frame,capture,sample}=setup("83f7"+(wide?"08":"04")+" ff143b 85c0 75f6",wide);
    const target=start+4096n,alternate=target+128n;
    data.write("b801000000c3",69632,"hex");
    data.write("b802000000c3",69632+128,"hex");
    space.map(0x8000n,0x14000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[3]=0x8100n;
    frame[4]=0x8fc0n;
    data.writeBigUInt64LE(target,0x14100);
    data.writeBigUInt64LE(alternate,0x14100+step);
    assert.equal(capture(24).retired,24n);
    assert.equal(frame[PC],start);
    for(const mode of ["shared","exclusive"]) {
      const opts={mode,caller:start,target,consumer:start+6n,alternate,indirect:true,cuts:true};
      const result=benchCalls(module,sample,opts);
      assert.equal(result.alternateCalls,2);
      assert.deepEqual(result.lengths,[6,6,6,6]);
      const entry=name=>result.results.find(r=>r.name===name);
      assert.equal(entry("groupTier1").metrics.calls,12);
      assert.equal(entry("groupReturn").metrics.calls,8);
      assert.equal(entry("groupPair").metrics.calls,4);
      assert(result.results.every(r=>r.cuts.count===24));
      for(const invalid of [target,start,alternate+4096n])
        assert.throws(()=>benchCalls(module,sample,{...opts,alternate:invalid}),/distinct targets/);
    }
  }
});

test("indirect TLS control reads the relocated slot and GS base and follows both result arms",()=>{
  for(const index of [0n,63n]) {
    const {space,data,frame,capture,sample}=setup("8bc8 ff1500000000 4885c0 7418");
    const target=start+4096n,consumer=start+8n;
    data.writeInt32LE(Number(0x8100n-consumer),65536+4);
    data.write("65488b042530000000c740680000000083f93f770b89c9488b84c880140000c331c0c3",69632,"hex");
    space.map(0x8000n,0x14000n,3);
    space.map(0x9000n,0x15000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[0]=0x100000000n+index;
    frame[4]=0x8fc0n;
    frame[25]=0x8000n;
    data.writeBigUInt64LE(target,0x14100);
    data.writeBigUInt64LE(0x8000n,0x14030);
    data.writeUInt32LE(42,0x14068);
    const value=index?0x8000000000000007n:0n;
    data.writeBigUInt64LE(value,0x15480+Number(index)*8);
    assert.equal(capture(11).retired,11n);
    assert.equal(data.readUInt32LE(0x14068),0);
    assert.equal(frame[0],value);
    assert.equal(frame[PC],consumer+(index?5n:29n));
    const options={caller:start,target,consumer,tail:2,indirect:true,cuts:true,abi:"adaptive",
      prepared:true,control:calculation("tls-call"),rounds:2,repeats:1,warmup:0};
    const result=benchCalls(module,sample,options);
    assert.equal(result.control.name,"tls-call");
    assert.deepEqual(result.lengths,[11]);
    assert(result.results.every(x=>x.cuts.count===11 && x.prepared.ratio.median>0));
    assert.throws(()=>benchCalls(module,sample,{...options,via:start+2n}),/single sending/);
  }
});

test("two distinct CALL sites enter a single private leaf with their own return and consumer",()=>{
  for(const wide of [false,true]) {
    // Both senders call the same leaf. Its LEA result is zero for
    // only the second sender. Each branch returns to the other sender.
    const {capture,sample}=recordedLeafCalls(
      "b929000000 e8f60f0000 85c0 7502 cccc b9ffffffff e8e60f0000 85c0 74e2 cc",wide);
    assert.equal(capture(48).retired,48n);
    const target=start+4096n,second=start+16n;
    const one={target,caller:start,consumer:start+10n,shareWith:second,shareReturn:second+10n,cuts:true};
    const two={target,caller:second,consumer:second+10n,shareWith:start,shareReturn:start+10n,cuts:true};
    let hash;
    for(const request of [one,two]) {
      const row=benchCalls(module,sample,{...request,abi:"live"});
      const shared=row.results.at(-1);
      assert.equal(row.results.at(-2).name,"groupShared");
      assert.equal(shared.name,"groupSharedLive");
      assert.deepEqual(shared.contract,[1,18,0,1,0,1,0,0,0,1,0,0,0]);
      assert.deepEqual(row.sharedPcs,[target,start,start+10n,second,second+10n].map(x=>x.toString(16)));
      assert.deepEqual(row.alternation,{runs:8,switches:7});
      assert.equal(shared.metrics.entries[0].pc,request.caller.toString(16));
      assert.equal(shared.metrics.calls,4);
      assert.equal(shared.cuts.count,24);
      hash??=shared.hash;
      assert.equal(shared.hash,hash);
    }
    assert.throws(()=>benchCalls(module,sample,{...one,shareReturn:one.consumer}),/distinct callers/);
    assert.throws(()=>benchCalls(module,sample,{...one,shareReturn:second+11n}),/No complete/);
  }
});

test("two recorded dispatch roots reuse one private call module without joining their timing intervals",()=>{
  for(const wide of [false,true]) {
    const {capture,sample}=recordedLeafCalls("eb02 cccc eb00 b929000000 e8f00f0000 85c0 75ec cc",wide);
    assert.equal(capture(32).retired,32n);
    const sites={target:start+4096n,consumer:start+16n,via:start+6n,cuts:true};
    const one=benchCalls(module,sample,{...sites,caller:start,shareWith:start+4n});
    const two=benchCalls(module,sample,{...sites,caller:start+4n,shareWith:start});
    for(const [i,row] of [one,two].entries()) {
      assert.equal(row.trips,4);
      assert.deepEqual(row.alternation,{runs:8,switches:7});
      const shared=row.results.at(-1);
      assert.equal(shared.name,"groupShared");
      assert.equal(shared.metrics.calls,4);
      assert.equal(shared.metrics.retired,4*(8-i));
      assert.equal(shared.cuts.count,shared.metrics.retired);
      assert.deepEqual(row.sharedPcs,[sites.target,start,sites.consumer,sites.via,start+4n].map(x=>x.toString(16)));
    }
    assert.equal(one.results.at(-1).hash,two.results.at(-1).hash);
    assert.throws(()=>benchCalls(module,sample,{...sites,caller:start,shareWith:start}),/another dispatch/);
    assert.throws(()=>benchCalls(module,sample,{...sites,caller:start,shareWith:start+90n}),/No complete/);
  }
});

// Two paths update EDI differently. The common suffix pushes both
// arguments. RET 8 consumes them after the floating comparison.
function callerFixture(afterLoad="") {
  const {space,data,memory,frame,capture,sample}=setup(
    "8d0cbb 55 51 e8f60f0000 f7c701000000 7504 033e eb01 47 3b7c2424 72e3 cc",false);
  data.write("8b542404d902"+afterLoad+"d9542408d9e8ded9dfe0f6c4057a08c208009090909090d9442408d95c240cc20800",69632,"hex");
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  space.tagOffset=2048;
  const tags=new BigUint64Array(memory.buffer,2048,128);
  for(const [i,page] of [[8,0x14000],[9,0x15000]]) {
    const address=BigInt(i*4096);
    space.map(address,BigInt(page),3);
    tags[i]=address|3n;
    tags[i+64]=BigInt(page);
  }
  frame[PC]=start+10n;
  frame[3]=0x9000n;
  frame[4]=0x8fc0n;
  frame[6]=0x8200n;
  frame[FCW]=0x7fn;
  frame[FSW]=32n;
  data.writeUInt32LE(1,0x14200);
  data.writeUInt32LE(160,0x14fe4);
  return {space,frame,data,capture,sample};
}

test("a resident PE32 x87 caller needs both a private mapping and a lease to skip stripes",()=>{
  // The callee computes (a+b)+(c+d) on the array at [ESP+4].
  const {frame,data,capture,sample}=callerFixture("d84204d94208d8420cdec1");
  frame[PC]=start;
  for (let i=0;i<32;i++) data.writeFloatLE(i%4===0?1.25:1,0x15000+i*4);
  assert.equal(capture(186).retired,186n);
  const sites={caller:start,target:start+4096n,consumer:start+10n};
  for (const m of sample.parts[0].mappings) if (m[3]===3) m[3]=7;
  for (const mode of ["shared","exclusive"]) {
    let saved;
    benchCalls(module,sample,{...sites,mode,abi:"adaptive",cuts:true,
      save(key,bytes){if(key==="groupAdaptive")saved=bytes;},
      inspect({part,windows,callGroup:{origin}}){
        const lines=disassemble(saved);
        const fallback=lines.findLastIndex(l=>l.startsWith("return_call $f"));
        assert(fallback>0);
        // A failed check must reach the original wrapper with
        // every guest byte and register intact.
        lines.splice(fallback,0,"unreachable");
        const d=directMemory(module,part,false,mode);
        assert(d.env.lowPages>0n);
        const {f}=new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env:d.env}).exports;
        const run=w=>{
          const step=()=>f(0n,origin,d.epoch,0n,w.budget);
          return d.scope?d.scope(step):step();
        };
        for (const w of windows) {
          d.reset(w);
          assert.equal(run(w),w.budget);
          assert.deepEqual(d.frame,w.expected.frame);
          assert.deepEqual(d.pages,w.expected.pages);
        }
        const w=windows[0];
        const stripes=new BigUint64Array(d.env.memory.buffer,Number(d.frame[LOCK]),256*8);
        const pinned=stripes.slice();
        assert.equal(stripes.some(x=>x>0n),mode==="shared");
        // No shared sample or claim may accept a saturated stamp.
        // A private reader uses the resident mapping without a stamp.
        stripes.fill(0xfffffffffffffffen);
        d.reset(w);
        if (mode==="exclusive") {
          assert.equal(run(w),w.budget);
          assert.deepEqual(d.frame,w.expected.frame);
          assert.deepEqual(d.pages,w.expected.pages);
        } else {
          const before=d.frame.slice(), pages=d.pages.map(page=>Buffer.from(page));
          assert.throws(()=>run(w),WebAssembly.RuntimeError);
          assert.deepEqual(d.frame,before);
          assert.deepEqual(d.pages,pages);
        }
        assert(stripes.every(x=>x===0xfffffffffffffffen));
        stripes.set(pinned);
        // A missing entry still requires a tag with the requested rights.
        // Drop both routes to just the input page.
        const low=new Uint32Array(d.env.memory.buffer,Number(d.env.lowPages),1<<20);
        assert(low[9]);
        low[9]=0;
        const tags=new BigUint64Array(d.env.memory.buffer,d.env.tagOffset,64);
        d.reset(w);
        const before=d.frame.slice(), pages=d.pages.map(page=>Buffer.from(page));
        tags[9]=0n; // (0x9000 >> 12) ^ (0x9000 >> 18)
        assert.throws(()=>run(w),WebAssembly.RuntimeError);
        assert.deepEqual(d.frame,before);
        assert.deepEqual(d.pages,pages);
      }});
  }
});

test("checked x87 value calls enter only on a complete matching caller and budget",()=>{
  const {frame,data,capture,sample}=callerFixture();
  frame[PC]=start;
  for(let i=0;i<16;++i)data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(156).retired,156n);
  const sites={caller:start,target:start+4096n,consumer:start+10n};
  for(const mode of ["shared","exclusive"]) {
    let saved;
    const row=benchCalls(module,sample,{...sites,mode,prepared:true,cuts:true,
      save(key,bytes){if(key==="groupValues")saved=bytes;},
      inspect({part,windows,callGroup:{origin}}) {
        const direct=directMemory(module,part,false,mode);
        const normal=new WebAssembly.Instance(new WebAssembly.Module(saved),{env:direct.env}).exports;
        const compile=createPulmuOptimizer(module);
        const job={
          tier:"tier2",longMode:false,shared:2,atomicEpoch:true,maximum:direct.maximum,
          directCalls:"adaptive",countPasses:true,entries:[0n,-4096n],edges:[],
          windows:[{delta:0n,length:4096},{delta:-4096n,length:4096}],
          bytes:Buffer.concat([data.subarray(69632,73728),data.subarray(65536,69632)]),
        };
        const instance=m=>new WebAssembly.Instance(m,{env:direct.env}).exports;
        const audited=instance(compile(job).module);
        // Trap at the handoff to the original wrapper. Every successful
        // transaction must return before this point, every miss before
        // the handoff must leave all guest state untouched.
        const guarded=bytes=>{
          const lines=disassemble(bytes);
          const fallback=lines.findLastIndex(l=>l.startsWith("return_call $f"));
          assert(fallback>0);
          lines.splice(fallback,0,"unreachable");
          return instance(new WebAssembly.Module(assemble(lines.join("\n"))));
        };
        const test=guarded(saved);
        // The public prefix jumps to the same CALL, which is itself
        // the second public root. Only direct entries may skip the JMP.
        const bytes=Buffer.from(job.bytes);
        bytes.set([0xeb,0xbe],4096+64);
        const shared=compile({...job,bytes,callPrefix:true,callRoots:2,entries:[0n,-4032n,-4096n]});
        const shortcut=guarded(shared.wasm), wrapper=instance(shared.module);
        assert.equal(test.f(-1n,origin,direct.epoch,0n,0n),0n);
        const run=(api,n,epoch=direct.epoch)=>{
          const step=()=>api.f(0n,origin,epoch,0n,n);
          return direct.scope?direct.scope(step):step();
        };
        assert(new Set(windows.map(w=>w.budget)).size>1);
        for(const w of windows) {
          // The cold mapping can require the ordinary page walker.
          direct.reset(w);
          assert.equal(run(normal,w.budget),w.budget);
          const count=shortcut.C.value;
          direct.reset(w);
          assert.equal(run(shortcut,w.budget),w.budget);
          assert.equal(shortcut.A.value,0n);
          assert.equal(shortcut.B.value,0n);
          assert.equal(shortcut.C.value,count+1n);
          assert.equal(shortcut.D.value,count+1n);
          assert.deepEqual(direct.frame,w.expected.frame);
          direct.reset(w);
          direct.frame[PC]=start+64n;
          assert.throws(()=>run(shortcut,w.budget+1n),WebAssembly.RuntimeError);
          assert.equal(direct.frame[PC],start+64n);
          assert.equal(run(wrapper,w.budget+1n),w.budget+1n);
          assert.equal(wrapper.A.value,count+1n);
          assert.equal(wrapper.B.value,count+1n);
          assert.equal(wrapper.C.value,0n);
          assert.equal(wrapper.D.value,0n);
          assert.deepEqual(direct.frame,w.expected.frame);
          const before=audited.A.value;
          direct.reset(w);
          assert.equal(run(audited,1n),0n);
          assert.equal(audited.A.value,before);
          assert.equal(audited.B.value,before);
          direct.reset(w);
          assert.equal(run(audited,w.budget),w.budget);
          assert.equal(audited.A.value,before+1n);
          assert.equal(audited.B.value,before+1n);
          assert.deepEqual(direct.frame,w.expected.frame);
          assert.deepEqual(direct.pages,w.expected.pages);
          direct.reset(w);
          assert.equal(run(test,w.budget),w.budget);
          assert.deepEqual(direct.frame,w.expected.frame);
          assert.deepEqual(direct.pages,w.expected.pages);
          direct.reset(w);
          assert.equal(run(test,w.budget+5n),w.budget);
          assert.equal(direct.frame[STOP],1n);
          assert.equal(direct.frame[PC],w.expected.frame[PC]);
          for(const fail of ["budget","control","epoch","data","stack","target","alias","badPointer","stackTop"]) {
            direct.reset(w);
            if(fail==="control")direct.frame[FCW]=0x37fn;
            if(fail==="data")direct.frame[DATA_BASES+3]=1n;
            if(fail==="stack")direct.frame[DATA_BASES+2]=1n;
            if(fail==="alias")direct.frame[3]=direct.frame[4]-8n-4n*direct.frame[7];
            if(fail==="badPointer")direct.frame[3]=0x9ffen-4n*direct.frame[7];
            if(fail==="stackTop")direct.frame[FSW]|=0x800n;
            if(fail==="target")direct.frame[PC]=sites.target;
            const before=direct.frame.slice();
            const pages=direct.pages.map(page=>Buffer.from(page));
            const budget=w.budget-BigInt(fail==="budget");
            const epoch=direct.epoch+BigInt(fail==="epoch");
            assert.throws(()=>run(test,budget,epoch),WebAssembly.RuntimeError,fail);
            assert.deepEqual(direct.frame,before,fail);
            assert.deepEqual(direct.pages,pages,fail);
          }
        }
      }});
    assert.equal(row.results.find(r=>r.name==="groupValues").cuts.count,
      row.lengths.reduce((s,n)=>s+n,0));
    benchCalls(module,sample,{...sites,mode,leafOnly:true,cuts:true});
  }
});

for(const [kind,loads,extra] of [["single","",0],["batch","8b0b",1],["two inputs","8b0b8d44bd008b088b480c",4]])
test("a split field group needs consecutive frames and both generations / "+kind,()=>{
  // Load a float at [EDX] and a dword at [EDX+12]. On trips five to seven
  // the 16-byte span touches both input pages. The fixed load at EBX
  // permits batching. The last variant also reads both ends through
  // EBP+4*EDI, an independently computed pointer to the same pages.
  const {space,frame,data,capture,sample}=callerFixture("8b420c"+loads);
  space.map(0xa000n,0x16000n,3);
  const tags=new BigUint64Array(data.buffer,2048,128);
  tags[10]=0xa003n;
  tags[74]=0x16000n;
  frame[3]=0x9fe0n;
  if(kind==="two inputs")frame[5]=frame[3];
  for(let i=1;i<=32;i++) data.writeFloatLE(0.25,0x15fe0+4*i);
  capture(500);
  for(const mode of ["exclusive","shared"]) {
    const result=benchCycles(module,sample,{mode,lengths:[19,20,21,22].map(n=>n+extra),compare:module,
      rounds:0,warmup:0,autoPasses:true,countPasses:true,checkpoints:true,
      inspect({part,windows,other}) {
        const w=windows[0],body=other.variants.find(v=>v.name==="tier2").bindings[0];
        const first=part.map.get(0x9000n),last=part.map.get(0xa000n);
        assert.equal(last.index,first.index+1);
        const direct=directMemory(module,part,false,mode);
        function invoke(d,e,budget=w.budget){
          const run=()=>e.f(0n,body.base,d.epoch,0n,budget);
          return d.scope?d.scope(run):run();
        }
        const check=(d,e,window)=>{
          d.reset(window);
          const retired=invoke(d,e);
          sameState({retired,frame:d.frame,pages:d.pages},window.expected,"split");
        };
        const normal=new WebAssembly.Instance(body.module,{env:direct.env}).exports;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const stripe=i=>{
          const host=BigInt(direct.pages[i].byteOffset);
          return config.lock+(((host>>6n)^(host>>14n))&config.lockMask);
        };
        const writer=stripe(part.map.get(0x8000n).index);
        const version=new BigUint64Array(direct.env.memory.buffer,Number(writer),1);
        check(direct,normal,w);
        const q=normal.q.value,r=normal.r.value,splits=normal[1].value,start=version[0];
        check(direct,normal,w);
        assert.equal(normal.r.value-r,BigInt(w.lengths.length));
        if(kind==="two inputs"){
          // An empty batch cannot retry the same split indefinitely.
          const misses=mode==="shared"?3n:0n;
          assert.equal(normal[1].value-splits,misses);
          assert.equal(normal.q.value-q,BigInt(w.lengths.length)-misses);
          return;
        }
        assert.equal(normal.q.value-q,BigInt(w.lengths.length));
        // The stack writer stays held in the single loop. A shared
        // batch publishes a prefix each time its spare sample fills.
        assert.equal(version[0]-start,mode==="exclusive"?0n:kind==="batch"?10n:2n);
        // Reversing the physical frames must preserve guest loads and
        // refuse all three fast reads despite the identical guest VAs.
        const map=new Map(part.map);
        map.set(0x9000n,{...first,index:last.index});
        map.set(0xa000n,{...last,index:first.index});
        function swap(pages){
          pages=pages.slice();
          [pages[first.index],pages[last.index]]=[pages[last.index],pages[first.index]];
          return pages;
        }
        const flipped=directMemory(module,{...part,map},false,mode);
        const fallback=new WebAssembly.Instance(body.module,{env:flipped.env}).exports;
        const window={...w,pages:swap(w.pages),expected:{...w.expected,pages:swap(w.expected.pages)}};
        check(flipped,fallback,window);
        const split=fallback[1].value;
        check(flipped,fallback,window);
        assert.equal(fallback[1].value-split,3n);
        // Physical adjacency cannot authorize a read through a missing
        // mapping. Keep the bytes in the backing arena and remove only
        // the second translation, then compare the exact faulting state.
        const absent=new Map(part.map);
        absent.delete(0xa000n);
        const hole={...part,map:absent};
        const fault=directMemory(module,hole,false,mode);
        const failed=new WebAssembly.Instance(body.module,{env:fault.env}).exports;
        fault.reset(w);
        const done=invoke(fault,failed);
        const expected=memoryFor(module,hole,false,mode,false);
        const cpu=new ReferenceCpu(expected.config);
        cpu.frame.set(w.before);
        expected.pages.forEach((p,i)=>p.set(w.pages[i].initial));
        assert.equal(cpu.run(w.budget),done);
        assert.equal(fault.frame[FAULT],0xa000n);
        assert.deepEqual(fault.frame.slice(0,LOCK),cpu.frame.slice(0,LOCK));
        assert.deepEqual(fault.pages,expected.pages);
        // The two ordinary dword loads on this trip wrap separately
        // at 4 GiB. A combined host interval must not cross that seam.
        const wrap={...part,map:new Map(part.map).set(0xfffff000n,first).set(0n,last)};
        const edge=directMemory(module,wrap,false,mode);
        const crossed=new WebAssembly.Instance(body.module,{env:edge.env}).exports;
        const control=memoryFor(module,wrap,false,mode,false);
        const model=new ReferenceCpu(control.config);
        edge.reset(w);
        edge.frame[3]=0xffffffe0n;
        model.frame.set(edge.frame);
        control.pages.forEach((p,i)=>p.set(w.pages[i].initial));
        // The last and first virtual pages share a replay tag slot.
        // Stop after the first crossing, before a later probe can miss.
        const limit=BigInt(w.lengths.slice(0,5).reduce((n,x)=>n+x,0));
        assert.equal(invoke(edge,crossed,limit),limit);
        assert.equal(model.run(limit),limit);
        assert.equal(crossed[1].value,1n);
        assert.deepEqual(edge.frame.slice(0,LOCK),model.frame.slice(0,LOCK));
        assert.deepEqual(edge.pages,control.pages);
        if(mode!=="shared")return;
        // Change the second page *after* the read. Only the precise
        // retry may publish this trip. The first four stay committed.
        const ref=new ReferenceCpu(config);
        assert.notEqual(stripe(last.index),writer);
        assert.notEqual(stripe(last.index),stripe(first.index));
        const lines=disassemble(other.wasm.tier2),at=lines.indexOf("global.set $s");
        assert.ok(at>0);
        lines.splice(at+1,0,"(if (i64.eq (global.get $s) (i64.const 5)) (then",
          "(i32.store (i64.const "+direct.pages[last.index].byteOffset+") (i32.const 0x40000000))",
          "(drop (i64.atomic.rmw.add (i64.const "+stripe(last.index)+") (i64.const 2)))))");
        const changed=new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),
          {env:direct.env}).exports;
        direct.reset(w);
        const before=BigInt(w.lengths.slice(0,4).reduce((a,b)=>a+b));
        const next=BigInt(w.lengths[4]);
        const retired=invoke(direct,changed,before+next);
        assert.equal(retired,before+next);
        assert.equal(changed.q.value,4n);
        assert.equal(version[0]&1n,0n);
        ref.frame.set(w.before);
        pages.forEach((p,i)=>p.set(w.pages[i].initial));
        assert.equal(ref.run(before),before);
        pages[last.index].writeFloatLE(2,0);
        assert.equal(ref.run(next),next);
        assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
        assert.deepEqual(direct.pages,pages);
      }});
    assert.equal(result.candidate.tier2.selection.applied,"feasible");
    assert.equal(result.cuts,result.instructions);
  }
});

for(const outer of [false,true])
test("an open single-entry caller proves both x87 returns / outer RET="+outer,()=>{
  const {data,frame,capture,sample}=callerFixture();
  frame[PC]=start;
  if(outer) {
    // The consumer releases eight bytes then returns through a second
    // stack word. Restore the caller's SP before the next iteration.
    data.write("83c408c20800",65536+10,"hex");
    data.write("4783ec14e9b7ffffff",65536+64,"hex");
    data.writeUInt32LE(Number(start+64n),0x14fc8);
  }
  for(let i=0;i<16;++i)data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(156).retired,156n);
  const sites={caller:start,target:start+4096n,consumer:start+10n};
  for(const mode of ["exclusive","shared"]) {
    const {part,windows}=benchCalls(module,sample,{...sites,mode,inspect:x=>x}).inspection;
    const direct=directMemory(module,part,false,mode);
    const compile=createPulmuOptimizer(module);
    // The sampled spine only sees the fallthrough RET and a two-step
    // consumer. The caller itself contains no floating-point operation.
    const lengths=[4,8,1,2];
    const job={
      tier:"tier2",longMode:false,shared:2,atomicEpoch:true,maximum:direct.maximum,
      hotPath:true,pairCount:4,entries:[0n,4096n,4117n,10n],edges:[4117n,10n],
      windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
      bytes:Buffer.from(data.subarray(65536,73728)),
      advice:Uint32Array.from(lengths,(n,i)=>i+4096*n),
      weights:BigUint64Array.from(lengths,(n,i)=>packTransfer(i,n,64,i===1?64:i===3 && !outer?96:0)),
      passPlan:{version:1,budget:"extended",reason:"weighted-return"},countPasses:true,measure:true,
    };
    const body=compile(job);
    assert.equal(body.selection?.applied,"function",body.reason);
    assert.deepEqual(body.starts,[0n]);
    const {f,q}=new WebAssembly.Instance(body.module,{env:direct.env}).exports;
    const run=(budget,epoch=direct.epoch)=>{
      const step=()=>f(0n,start,epoch,0n,budget);
      return direct.scope?direct.scope(step):step();
    };
    assert.equal(new Set(windows.map(w=>w.budget)).size,2);
    for(const w of windows) {
      direct.reset(w);
      run(w.budget);
      const before=q.value;
      for(const [budget,epoch] of [[0n,direct.epoch],[w.budget-1n,direct.epoch],[w.budget,direct.epoch+1n]]) {
        direct.reset(w);
        run(budget,epoch);
        assert.equal(q.value,before);
      }
      direct.reset(w);
      const retired=run(w.budget);
      sameState({retired,frame:direct.frame,pages:direct.pages},w.expected,"open return");
      assert.equal(q.value,before+1n);
      if(outer) {
        direct.reset(w);
        const index=part.map.get(0x8000n).index;
        direct.pages[index].writeUInt32LE(0x81234000,0xfc8);
        assert.equal(run(w.budget),w.budget);
        assert.equal(q.value,before+2n);
        const expected=w.expected.frame.slice();
        expected[PC]=0x81234000n;
        assert.deepEqual(direct.frame,expected);
        assert.equal(direct.pages[index].readUInt32LE(0xfc8),0x81234000);
      }
    }
    const variant={name:"open",seed:windows[0],prepare:()=>({promotions:false,hotPaths:false,
      observe(_bytes,_wide,_limit,offer,_shared,base) {
        if(base===start)offer({...body,starts:[0]});
        return {publish(){},close(){}};
      }})};
    const desc=describePart(part,false);
    const ref=bind(module,part,false,-1,desc,false,mode);
    const cpu=bind(module,part,false,variant,desc,false,mode);
    assert.equal(checkedCuts(ref,[{name:"open",cpu}],windows),windows.reduce((n,w)=>n+Number(w.budget),0));
    // The observed bytes are unchanged. A trap on the other branch
    // must preclude the private proof without losing the public entry.
    assert.equal(job.bytes[4096+29],0xd9);
    job.bytes[4096+29]=0xcc;
    const fallback=compile(job);
    assert.equal(fallback.selection?.applied,"path");
    assert.deepEqual(fallback.starts,body.starts);
  }
});

test("a multi-page Tier 1 caller preserves both return votes and the exact fallback",()=>{
  const {data,frame,capture,sample}=callerFixture();
  frame[PC]=start;
  data.write("83c408c20800",65536+10,"hex");
  data.write("4783ec14e9b7ffffff",65536+64,"hex");
  data.writeUInt32LE(Number(start+64n),0x14fc8);
  for(let i=0;i<16;++i)data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(156).retired,156n);
  const sites={caller:start,target:start+4096n,consumer:start+10n};
  const compile=createPulmuOptimizer(module);
  for(const mode of ["exclusive","shared"]) {
    const {part,windows}=benchCalls(module,sample,{...sites,mode,inspect:x=>x}).inspection;
    const d=directMemory(module,part,false,mode);
    const job={
      tier:"tier1",longMode:false,shared:2,atomicEpoch:true,maximum:d.maximum,advice:"returns",
      entries:[0n,4096n,4117n,4125n,10n],edges:[4117n,10n,4133n,10n],
      windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
      bytes:Buffer.from(data.subarray(65536,73728)),
    };
    assert(!WebAssembly.Module.exports(compile(job).module).some(e=>e.name==="q"));
    const body=compile({...job,countPasses:true});
    assert.deepEqual(body.starts,job.entries);
    const paths=new DataView(WebAssembly.Module.customSections(body.module,"pulmu:advice")[0]);
    assert.equal(paths.getUint8(0),2);
    // Expose the precise body of the very same image. An extra counter
    // records misses, independent of the actual promotion observations.
    const lines=disassemble(body.wasm);
    const at=lines.findLastIndex(s=>s.startsWith("return_call $f"));
    assert(at>0);
    const precise=lines[at].split(" ")[1].replace(")","");
    lines.splice(at,0,"global.get $miss","i64.const 1","i64.add","global.set $miss");
    lines.splice(lines.findIndex(s=>s.startsWith("(export ")),0,
      '(global $miss (export "miss") (mut i64) (i64.const 0))','(export "plain" (func '+precise+'))');
    const image=new WebAssembly.Module(assemble(lines.join("\n")));
    const bindEntry=()=>new WebAssembly.Instance(image,{env:d.env}).exports;
    const old=bindEntry(),fast=bindEntry();
    const votes=e=>Array.from({length:(paths.byteLength-1)/4},(_,i)=>e.p(i));
    const step=(run,n,epoch)=>{
      const one=()=>run(0n,start,epoch,0n,n);
      return d.scope?d.scope(one):one();
    };
    function compare(w,n,miss,patch=()=>{},epoch=d.epoch) {
      d.reset(w);
      patch();
      const retired=step(old.plain,n,epoch);
      const expected={retired,frame:d.frame.slice(),pages:d.pages.map(p=>Buffer.from(p))};
      d.reset(w);
      patch();
      const count=fast.miss.value;
      const commits=fast.q.value;
      const actual=step(fast.f,n,epoch);
      assert.equal(fast.q.value-commits+fast.miss.value-count,1n);
      sameState({retired:actual,frame:d.frame,pages:d.pages},expected,"baseline shortcut");
      assert.deepEqual(votes(fast),votes(old));
      if(miss!==undefined)assert.equal(fast.miss.value-count,BigInt(miss));
      return actual;
    }
    assert.equal(fast.f(-1n,start,0n,0n,0n),0n);
    assert.equal(new Set(windows.map(w=>w.budget)).size,2);
    for(const w of windows) {
      assert.equal(compare(w,w.budget),w.budget);
      for(let n=1n;n<=w.budget;n++)compare(w,n,n!==w.budget);
      sameState({retired:w.budget,frame:d.frame,pages:d.pages},w.expected,"complete caller");
      compare(w,w.budget+8n,false,()=>d.pages[part.map.get(0x8000n).index].writeUInt32LE(0x81234000,0xfc8));
      compare(w,w.budget,true,()=>{},d.epoch+1n);
      compare(w,w.budget,true,()=>{d.frame[FCW]=0x37fn;});
      compare(w,1n,true,()=>{d.frame[PC]=start+10n;});
    }
    // A worker result can first be installed by the ordinary page
    // subscriber. Trace the shared counter once per physical instance.
    {
      const {config,pages}=memoryFor(module,part,false,mode,false);
      const artifact={...body,starts:[0,10],pcs:body.starts.map(pc=>start+pc),
        edges:job.edges.map(pc=>start+pc)};
      const cpu=new PagedCpu(module,{...config,tier:1,warmup:2,follow:"observed",deopt:true,
        trace:true,sampleClock:()=>performance.now(),
        pages:{hotPaths:true,observe(_bytes,_wide,_max,offer,_shared,base) {
          if(base===start)offer(artifact);
          return {publish(){},close(){}};
        }}});
      // The first lookup can miss a cold data tag. Repeating the
      // very same window must commit through the warm shortcut.
      const w=windows[0];
      let previous;
      for(let i=0;i<2;++i) {
        for(const [k,page] of w.pages.entries())pages[k].set(page.initial);
        cpu.frame.set(w.before);
        assert.equal(cpu.run(w.budget),w.budget);
        const row=cpu.profile().find(r=>r.pc===start);
        assert(Number.isSafeInteger(row.functionCommits));
        if(i)assert.equal(row.functionCommits,previous+1);
        previous=row.functionCommits;
      }
    }
    // An unobserved return cannot silently bypass the baseline.
    const partial=compile({...job,countPasses:true,entries:job.entries.filter(pc=>pc!==4125n)});
    assert(!WebAssembly.Module.exports(partial.module).some(e=>e.name==="q"));
    assert(!disassemble(partial.wasm).some(s=>s.startsWith("return_call $f")));
    if(mode==="shared") {
      // No RET padding in the plain advice ABI. The 126 routes put
      // the commit counter beyond a one-byte global index.
      const bytes=Buffer.from(job.bytes);
      bytes.fill(0xc3,256,377);
      const entries=job.entries.concat(Array.from({length:121},(_,i)=>BigInt(256+i)));
      const large=compile({...job,bytes,entries,advice:true,countPasses:true});
      assert.equal(large.starts.length,126);
      const {f,p,q}=new WebAssembly.Instance(large.module,{env:d.env}).exports;
      for(const w of windows) {
        d.reset(w);
        const retired=step(f,w.budget,d.epoch);
        sameState({retired,frame:d.frame,pages:d.pages},w.expected,"large advice table");
      }
      assert.equal(q.value,BigInt(windows.length));
      assert.equal(p(126),0n);
    }
  }
});

test("weighted return loops can prove the other callee branch without publishing its labels",()=>{
  for(const mode of ["exclusive","shared"]) {
    const variants=[0.5,2].map(value=>{
      const {data,capture,sample}=callerFixture();
      for(let i=1;i<=32;++i)data.writeFloatLE(value,0x15000+i*4);
      capture(500);
      const result=benchCycles(module,sample,{mode,lengths:[18,19,20,21],compare:module,
        rounds:0,warmup:0,autoPasses:true,countPasses:true,
        inspect({part,desc,windows,other}){
          assert.equal(windows.length,1);
          return {part,desc,windows,variant:other.variants.find(x=>x.name==="tier2")};
        }});
      // The observed graph has one RET, but each of two caller
      // branches may take either arm in the privately proved graph.
      assert.equal(result.candidate.tier2.blocks,7);
      assert.equal(result.candidate.tier2.leafExits,4);
      return result.inspection;
    });
    for(let i=0;i<variants.length;i++) {
      const {part,desc,windows}=variants[i],{variant}=variants[1-i];
      const [body]=variant.bindings,[w]=windows;
      const data=directMemory(module,part,false,mode);
      const {f,q}=new WebAssembly.Instance(body.module,{env:data.env}).exports;
      const run=()=>f(0n,body.base,data.epoch,0n,w.budget);
      for(let n=0;n<2;n++) {
        data.reset(w);
        const was=q.value;
        const retired=data.scope?data.scope(run):run();
        if(n) {
          assert.equal(q.value-was,BigInt(w.lengths.length));
          sameState({retired,frame:data.frame,pages:data.pages},w.expected,"other return");
        }
      }
      const cpu=bind(module,part,false,{...variant,seed:w},desc,false,mode);
      const ref=bind(module,part,false,-1,desc,false,mode);
      assert.equal(checkedCuts(ref,[{name:"other return",cpu}],windows),Number(w.budget));
    }
  }
});

test("an unproved alternate RET leaves the original weighted path in place",()=>{
  const {data,capture,sample}=callerFixture();
  for(let i=1;i<=32;++i)data.writeFloatLE(2,0x15000+i*4);
  // The unobserved parity branch stops at INT3, outside the acyclic
  // leaf proof. Its target must remain an ordinary checked exit.
  assert.equal(data[69632+29],0xd9);
  data[69632+29]=0xcc;
  capture(500);
  const result=benchCycles(module,sample,{mode:"shared",lengths:[18,19],compare:module,
    rounds:0,warmup:0,autoPasses:true,countPasses:true,checkpoints:true});
  assert.equal(result.candidate.tier2.blocks,7);
  assert.equal(result.candidate.tier2.leafExits,2);
  assert.equal(result.timings.find(t=>t.mode==="candidateTier2").trips.warm,result.trips);
  assert.equal(result.cuts,result.instructions);
});

for(const fpFunctions of ["count-feasible","count-continuation"])
test("a weighted two-page caller handles both the RET and the CALL entry / "+fpFunctions,()=>{
  for(const small of [false,true]) {
    const {frame,data,capture,sample}=callerFixture();
    // The comparison-only input at index 7 may be below 2^-32.
    for(let i=1;i<=32;++i)
      data.writeFloatLE(small && i===7?2**-33:i%2?0.5:2,0x15000+i*4);
    assert.equal(capture(39*12+1).retired,469n);
    assert.equal(frame[7],24n);
    for(const mode of ["exclusive","shared"]) for(const atCall of [false,true]) {
      const callerEntry=atCall?[start,start+4096n,start+10n]:undefined;
      const options={lengths:[18,19,20,21],mode,compare:module,callerEntry,rounds:0,warmup:0};
      let saved;
      const trial=benchCycles(module,sample,{...options,fpFunctions,
        save:files=>{if(files.candidateTier2)saved=files.candidateTier2;},
        inspect({part,windows}){
          if(!atCall || fpFunctions!=="count-continuation")return;
          const graph=new WebAssembly.Module(saved);
          const direct=directMemory(module,part,false,mode);
          const out=new WebAssembly.Instance(graph,{env:direct.env}).exports;
          const lengths=new DataView(WebAssembly.Module.customSections(graph,"pulmu:arms")[0]);
          const w=windows[0];
          function run() {
            direct.reset(w);
            assert.equal(out.f(0n,start,direct.epoch,0n,w.budget),w.budget);
          }
          run();
          const sums=()=>{
            let steps=0n,count=0n;
            for(let i=0;i<lengths.byteLength/2;i++) {
              const n=out[String.fromCharCode(65+i)].value;
              steps+=BigInt(lengths.getUint16(i*2,true))*n;
              count+=n;
            }
            assert.equal(count,out.q.value);
            return steps;
          };
          const before=sums();
          run();
          assert.equal(sums()-before,w.budget);
        },
        inlineBaseline:"retry",checkpoints:true});
      assert.equal(trial.candidate.tier2.floatLeaves,1);
      assert.deepEqual(trial.candidate.tier1.map(x=>x.sha256),trial.tier1.map(x=>x.sha256));
      assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
      assert.equal(trial.cuts,trial.instructions);
      const q=trial.timings.find(v=>v.mode==="candidateTier2").trips;
      // Only a cycle that ends at its caller's next test has to
      // replay the final vector. A RET commit fits the last budget.
      const last=atCall && fpFunctions==="count-feasible"?trial.ranges.length:0;
      assert.equal(q.warm,trial.trips-last);
      assert(trial.audit.every(a=>!a.repairs && !a.misses && a.jit===trial.instructions));
      if (!small) {
        const same={...options,inlineBaseline:"feasible",fpFunctions:"feasible"};
        assert.throws(()=>benchCycles(module,sample,same),/earlier caller pass/);
        const pair=benchCycles(module,sample,{...same,compare:structuredClone(module)});
        assert.equal(pair.tier2.sha256,pair.candidate.tier2.sha256);
      }
      assert.throws(()=>benchCycles(module,sample,{...options,fpFunctions:"complete"}),
        /profiled caller loop/);
    }
  }
});

for(const fpFunctions of ["count-loop","count-local","count-retry"])
test("an observed caller can pass stack words into both x87 returns and resume a rejected trip ("+fpFunctions+")",()=>{
  for(const reject of [false,true]) {
    const {frame,data,capture,sample}=callerFixture();
    for(let i=1;i<=32;++i)
      data.writeFloatLE(reject && i===7?2**-33:i%2?0.5:2,0x15000+i*4);
    assert.equal(capture(39*12+1).retired,469n);
    assert.equal(frame[7],24n);
    assert.equal(data.readUInt32LE(0x14fb4),Number(start+10n));
    for(const mode of ["exclusive","shared"]) for(const atCall of [false,true]) {
      let saved;
      const callerEntry=atCall?[start,start+4096n,start+10n]:undefined;
      const trial=benchCycles(module,sample,{lengths:[18,19,20,21],mode,checkpoints:true,callerEntry,
        fpFunctions,compare:module,rounds:0,warmup:0,
        save:wasm=>{saved=wasm.candidateTier2;},
        inspect({part,windows}) {
          if(!atCall) return;
          // A caller can only use the hidden RET label after the
          // module has already retired the call in this invocation.
          const direct=directMemory(module,part,false,mode);
          const {env,epoch}=direct;
          const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(saved),{env}).exports;
          direct.reset(windows[0]);
          direct.frame[PC]=start+10n;
          const inputs=direct.frame.slice(0,STOP),pages=direct.pages.map(page=>Buffer.from(page));
          assert.equal(f(0n,start,epoch,0n,windows[0].budget),0n);
          assert.equal(direct.frame[STOP],1n);
          assert.equal(q.value,0n);
          assert.deepEqual(direct.frame.slice(0,STOP),inputs);
          assert.deepEqual(direct.pages,pages);
        }});
      assert.equal(trial.candidate.tier2.floatLeaves,1);
      assert.equal(trial.candidate.tier2.leafExits,2);
      assert.deepEqual(trial.candidate.tier1.map(x=>x.sha256),trial.tier1.map(x=>x.sha256));
      assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
      assert(trial.trips>=23);
      if(atCall) {
        assert.equal(trial.afterReturn,(start+10n).toString(16));
        assert.equal(trial.head,start.toString(16));
        assert(trial.ranges.every(r=>r.lengths[0]===13 || r.lengths[0]===15));
      }
      assert.equal(trial.cuts,trial.instructions);
      const q=trial.timings.find(v=>v.mode==="candidateTier2").trips;
      if(reject) {
        assert(q.warm>0 && q.warm<trial.trips);
        if(fpFunctions==="count-retry") assert(q.warm>6);
        else assert(q.warm<=6);
      }
      else assert.equal(q.warm,trial.trips);
      assert(trial.audit.every(a=>!a.repairs && !a.misses && a.jit===trial.instructions));
    }
  }
});

for(const fpFunctions of ["count-loop","count-local","count-retry"])
test("an observed caller respects a rewritten RET, an aliased input and an epoch change ("+fpFunctions+")",()=>{
  const {space,frame,data,capture,sample}=callerFixture();
  // Make the normal continuation exactly representable by a normal
  // binary32. The callee stores ST(0) over the CALL word before RET.
  const base=0x3f800000n;
  space.map(base,65536n,5);
  space.map(base+4096n,69632n,5);
  frame[PC]=base+10n;
  data[69632+9]=data[69632+32]=0; // FST and its other arm's FLD use [esp].
  for(let i=1;i<=32;++i) data.writeUInt32LE(Number(base+10n),0x15000+i*4);
  assert.equal(capture(37*12+1).retired,445n);
  assert.equal(frame[7],24n);
  let saved;
  benchCycles(module,sample,{lengths:[18,19],mode:"shared",fpFunctions,compare:module,
    rounds:0,warmup:0,save:wasm=>{if(wasm.candidateTier2) saved=wasm.candidateTier2;},
    inspect({part,windows}) {
      const w=windows[0],direct=directMemory(module,part,false,"shared");
      const {env,epoch}=direct;
      const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(saved),{env}).exports;
      const {config,pages}=memoryFor(module,part,false,"shared",false);
      const ref=new ReferenceCpu(config);
      // The first run populates the translation tags.
      for(let i=0;i<2;++i) {
        direct.reset(w);
        assert.equal(f(0n,base,epoch,0n,w.budget),w.budget);
      }
      assert(q.value>0n);
      function run(change,budget,n,pc,reason,commits) {
        direct.reset(w);
        ref.frame.set(w.before);
        pages.forEach((page,i)=>page.set(w.pages[i].initial));
        for(const target of [direct,{frame:ref.frame,pages}]) {
          if(change==="ret") target.pages[part.map.get(0x9000n).index].writeFloatLE(2,12);
          // The load from EBX+4 observes the return address just pushed.
          if(change==="alias") target.frame[3]=0x8fb0n;
        }
        const before=q.value;
        const actual=f(0n,base,change==="epoch"?epoch+1n:epoch,0n,budget);
        assert.equal(actual,n,change);
        assert.equal(q.value-before,commits,change);
        assert.equal(direct.frame[PC],pc,change);
        assert.equal(direct.frame[STOP],reason,change);
        direct.frame[STOP]=0n;
        assert.equal(ref.run(n),n);
        assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK),change);
        assert.deepEqual(direct.pages,pages,change);
      }
      run("ret",100n,56n,0x40000000n,1n,3n);
      run("alias",19n,19n,base+10n,0n,0n);
      run("epoch",100n,10n,base+4096n,9n,0n);
    }});
});

for(const fpFunctions of ["count-feasible","count-continuation"])
test("a weighted CALL leaves at the caller's real branch / "+fpFunctions,()=>{
  const {capture,data,sample}=callerFixture();
  for(let i=1;i<=32;++i) data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(39*12+1).retired,469n);
  for(const mode of ["exclusive","shared"]) {
    let saved;
    benchCycles(module,sample,{lengths:[18,19,20,21],mode,rounds:0,warmup:0,compare:module,
      fpFunctions,callerEntry:[start,start+4096n,start+10n],
      save:wasm=>{if(wasm.candidateTier2) saved=wasm.candidateTier2;},
      inspect({part,windows}) {
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(saved),{env}).exports;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        direct.reset(w);
        assert.equal(f(0n,start,epoch,0n,w.budget),w.budget);
        const bound=w.before[4]+36n,slot=part.map.get(bound&-4096n).index;
        let at=w.entry;
        for(let i=0;i<4;++i) {
          at=part.pcs.indexOf(start,at+1);
          assert(at>w.entry && at<w.end);
          direct.reset(w);
          direct.pages[slot].writeUInt32LE(Number(w.before[7])+i+1,Number(bound&4095n));
          ref.frame.set(w.before);
          pages.forEach((page,j)=>page.set(direct.pages[j]));
          const before=q.value,n=BigInt(at-w.entry);
          assert.equal(f(0n,start,epoch,0n,w.budget),n);
          assert.equal(q.value-before,BigInt(i+Number(fpFunctions==="count-continuation")));
          assert.equal(direct.frame[PC],start+29n);
          assert.equal(direct.frame[STOP],1n);
          direct.frame[STOP]=0n;
          assert.equal(ref.run(n),n);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
        }
      }});
  }
});

test("an observed caller can resume at the callee without replaying the incoming CALL",()=>{
  const {frame,data,capture,sample}=callerFixture();
  for(let i=1;i<=32;++i) data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(39*12+1).retired,469n);
  assert.equal(frame[7],24n);
  const head=start+4096n,afterReturn=start+10n;
  for(const mode of ["exclusive","shared"]) {
    let saved;
    const trial=benchCycles(module,sample,{lengths:[18,19,20,21],mode,checkpoints:true,
      calleeEntry:[head,afterReturn],fpFunctions:"count-feasible",inlineBaseline:"retry",
      compare:module,rounds:0,warmup:0,
      save:wasm=>{if(wasm.candidateTier2) saved=wasm.candidateTier2;},
      inspect({part,windows}) {
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(saved),{env}).exports;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        for(let i=0;i<2;++i) {
          direct.reset(w);
          assert.equal(f(0n,head,epoch,0n,w.budget),w.budget);
        }
        assert(q.value>0n);
        for(const altered of [false,true]) {
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((page,i)=>page.set(w.pages[i].initial));
          const dst=altered?afterReturn+320n:afterReturn;
          const sp=w.before[4],slot=part.map.get(sp&-4096n).index;
          for(const p of [direct.pages,pages]) p[slot].writeUInt32LE(Number(dst),Number(sp&4095n));
          const before=q.value,n=BigInt(w.lengths[0]);
          const retired=f(0n,head,epoch,0n,altered?w.budget:n);
          assert.equal(retired,n);
          assert.equal(q.value,before);
          assert.equal(direct.frame[PC],dst);
          assert.equal(direct.frame[STOP],altered?1n:0n);
          direct.frame[STOP]=0n;
          assert.equal(ref.run(n),n);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
        }
      }});
    assert.equal(trial.candidate.tier2.floatLeaves,1);
    assert(trial.candidate.tier2.leafExits>=2);
    assert.deepEqual(trial.calleeEntry,[head,afterReturn].map(v=>v.toString(16)));
    assert.equal(trial.head,head.toString(16));
    assert.equal(trial.site,afterReturn.toString(16));
    assert.equal(trial.cuts,trial.instructions);
    assert(trial.trips>=23);
    assert.equal(trial.trainingTrips,trial.trips);
    assert(trial.ranges.every(r=>r.lengths[0]===9 || r.lengths[0]===11));
    const short=benchCycles(module,sample,{lengths:[18,19,20,21],limit:4,mode,rounds:0,warmup:0,
      calleeEntry:[head,afterReturn],compare:module,fpFunctions:"feasible"});
    assert.equal(short.trainingTrips,trial.trainingTrips);
    assert.equal(short.tier2.sha256,trial.tier2.sha256);
    assert.deepEqual(short.ranges.flatMap(r=>r.lengths).length,short.trips);
    assert(short.ranges.every(r=>r.lengths.length<=4));
    assert.throws(()=>benchCycles(module,sample,{lengths:[18,19,20,21],mode,
      calleeEntry:[head,afterReturn+1n]}),/Missing observed callee and return/);
    assert.equal(trial.timings.find(v=>v.mode==="candidateTier2").trips.warm,
      trial.trips-trial.ranges.length);
    assert(trial.audit.every(a=>!a.repairs && !a.misses && a.jit===trial.instructions));
  }
});

test("pruning a weighted loop preserves the votes on both sides of a dropped label",()=>{
  for(const wide of [false,true]) {
    // The first split takes both arms even with a fixed trip length.
    // The second contributes one extra instruction every other pair.
    const {space,frame,sample,capture,data}=setup("f6c101 750b ff03 eb17",wide);
    space.map(0x300000n,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    data.write("830302eb0b",65536+16,"hex");
    data.write("f6c102750bff03e9d40f0000",65536+32,"hex");
    data.write("83030483c600e9c50f0000",65536+48,"hex");
    data.write("ffc139d10f82f6efffff",69632,"hex");
    frame[2]=1000n;
    frame[3]=0x300000n;
    assert.equal(capture(23*60).retired,1380n);
    for(const length of [11,12]) {
      const cycles=benchCycles(module,sample,{lengths:[length],rounds:0,warmup:0});
      // Branches at 0, 32 and 4096 plus two pairs of arms.
      assert.equal(cycles.tier2.blocks,7);
      assert.equal(cycles.fixed.blocks,6);
      assert.equal(cycles.identical,false);
      assert(cycles.trips>=59);
      assert.equal(cycles.audit[2].tier2,length*cycles.trips);
    }
  }
});

test("prepared leaf calls include RET and use the recorded caller and stack for each visit",()=>{
  for (const wide of [false,true]) {
    // Two calls to the same leaf with distinct return PCs. The third
    // starts but its RET is outside the recorded budget.
    const {space,frame,sample,capture}=setup("e80b000000 e806000000 e801000000 cc 830301 c3",wide);
    space.map(0x8000n,0x14000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[4]=0x9000n;
    frame[3]=0x8100n;
    assert.equal(capture(8).retired,8n);
    const pageCall=[start+16n,start+19n];
    const result=benchCycles(module,sample,{pageCall,lengths:[2],rounds:0,warmup:0});
    assert.equal(result.trips,2);
    assert.deepEqual(result.ranges.map(w=>[w.entry,w.end]),[[1,3],[4,6]]);
    assert.equal(result.instructions,4);
    assert.ok(result.audit.every(a=>a.jit===4 && a.repairs===0));
    assert.throws(()=>benchCycles(module,sample,{pageCall:[pageCall[0],pageCall[0]],lengths:[1]}),/No complete/);
    assert.throws(()=>benchCycles(module,sample,{pageLoop:start,pageCall,lengths:[2]}),/one valid/);
    const two=setup("e80b000000 e806000000 cc9090909090 83c001 83f801 7401 c3 c3",wide);
    two.space.map(0x8000n,0x14000n,3);
    two.space.mappingEpoch=()=>1n;
    two.space.codeCurrent=()=>true;
    two.frame[4]=0x9000n;
    two.frame[0]=0n;
    assert.equal(two.capture(10).retired,10n);
    const exits=[start+24n,start+25n];
    const calls=sites=>benchCycles(module,two.sample,
      {pageCall:[start+16n,...sites],lengths:[4],rounds:0,warmup:0});
    assert.equal(calls([exits[1]]).trips,1);
    const joined=calls(exits);
    assert.deepEqual(joined.returnSites,exits.map(x=>x.toString(16)));
    assert.deepEqual(joined.ranges.map(w=>[w.entry,w.end]),[[1,5],[6,10]]);
    const outer=setup("e801000000 cc e801000000 c3 90 c3",wide);
    outer.space.map(0x8000n,0x14000n,3);
    outer.space.mappingEpoch=()=>1n;
    outer.space.codeCurrent=()=>true;
    outer.frame[4]=0x9000n;
    assert.equal(outer.capture(5).retired,5n);
    assert.throws(()=>benchCycles(module,outer.sample,{pageCall:[start+6n,start+11n],lengths:[4]}),/No complete/);
  }
});

test("whole function replay counts both x87 returns and checks every interior budget",()=>{
  const {space,frame,data,sample,capture,memory}=setup("e8fb0f0000 83c104 e8f30f0000 83c501 cc",false);
  // Compare 1 against two successive inputs. The second call
  // rewrites one more word through the definition on the stack.
  Buffer.from("d901d9542408d9e8ded9dfe0f6c4057a08c390909090909090d9442408d95c240cc3","hex").copy(data,69632);
  space.map(0x8000n,0x14000n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  space.tagOffset=2048;
  const tags=new BigUint64Array(memory.buffer,space.tagOffset,128);
  tags[8]=0x8003n;
  tags[8+64]=0x14000n;
  frame[1]=0x8100n;
  frame[4]=0x8fc0n;
  frame[FCW]=0x7fn;
  frame[FSW]=32n;
  data.writeFloatLE(2,0x14100);
  data.writeFloatLE(0.5,0x14104);
  assert.equal(capture(22).retired,22n);
  assert.equal(data.readFloatLE(0x14fc8),0.5);
  const head=start+4096n,pageCall=[head,head+17n,head+33n];
  const options={pageCall,lengths:[8,10],rounds:0,warmup:0,checkpoints:true,compare:module};
  const mapping=sample.parts[0].mappings.find(([va])=>va==="8000");
  assert.equal(mapping[3],3);
  for(const cache of [3,7])for(const mode of ["exclusive","shared"]) {
    // The PE32 direct index can service every private access
    // without populating the shared reader's small tag cache.
    mapping[3]=cache;
    const trial=benchCycles(module,sample,{...options,mode,fpFunctions:"count"});
    assert.deepEqual(trial.counts,{8:1,10:1});
    assert.equal(trial.cuts,18);
    assert.equal(trial.candidate.tier2.floatLeaves,1);
    assert.equal(trial.candidate.tier2.leafExits,2);
    assert.equal(trial.candidate.tier1[0].sha256,trial.tier1[0].sha256);
    assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
    assert.equal(trial.timings.find(r=>r.mode==="candidateTier2").trips.warm,2,[cache,mode].join("/"));
    assert(trial.audit.every(a=>a.jit===18 && !a.repairs));
    const direct=benchCycles(module,sample,{...options,mode,autoPasses:true,countPasses:true,
      inspect(ctx){ return countCycleMappings(ctx,ctx.other.wasm.tier2); }});
    const {warm}=direct.inspection;
    assert.equal(warm.magnitudes,2);
    assert.equal(warm.pathChecks,0);
    assert.equal(warm.magnitudeExits,0);
    assert.equal(warm.preciseInstructions,0);
    assert.equal(direct.cuts,18);
    assert.equal(direct.candidate.tier2.selection.budget,"function");
    assert.equal(direct.candidate.tier2.selection.applied,"function");
    assert.equal(direct.candidate.tier2.leafExits,2);
    assert.equal(direct.timings.find(r=>r.mode==="candidateTier2").trips.warm,2);
    assert.equal(direct.tier1[0].sha256,trial.tier1[0].sha256);
    assert.equal(direct.fixed.sha256,trial.fixed.sha256);
    assert(direct.audit.every(a=>a.jit===18 && !a.repairs));
    // The original path budgets the short return plus one caller
    // instruction (9). Compare the 10-step arm that would leave it.
    // Both page calls, including the short arm, are checked above.
    const counts=[[0,7,256,64],[17,1,192,-1],[25,3,64,-1]];
    const leafSite=start+5n;
    const leafProfile={entries:[
      ...counts.map(([offset],linkIndex)=>({thread:"1",bodyId:1,links:3,tier:1,
        pc:String(head+BigInt(offset)),linkIndex,...(!linkIndex && {blockCounts:counts})})),
      {thread:"1",bodyId:2,links:1,tier:1,pc:String(leafSite),linkIndex:0,
        blockCounts:[[5,1,192,-1]]},
    ]};
    if(cache===3 && mode==="exclusive") assert.throws(
      ()=>benchCycles(module,sample,{...options,mode,leafSite,leafProfile,fpFunctions:"count"}),
      /shorter than the sampled path budget \(9\)/);
    const traced=benchCycles(module,sample,{...options,lengths:[10],mode,leafSite,leafProfile,fpFunctions:"count"});
    assert.equal(traced.cuts,10);
    assert.equal(traced.tier2.leafPath.continuations,1);
    assert.equal(traced.candidate.tier2.precisePath.continuations,1);
    assert.equal(traced.candidate.tier2.floatLeaves,1);
    assert.equal(traced.timings.find(r=>r.mode==="candidateTier2").trips.warm,1);
    assert.equal(traced.candidate.tier1[0].sha256,traced.tier1[0].sha256);
    assert.equal(traced.candidate.fixed.sha256,traced.fixed.sha256);
    const selected=benchCycles(module,sample,{...options,mode,leafSite,leafProfile,
      autoPasses:true,functionBaseline:true,countPasses:true,
      inspect(ctx){ return countCycleMappings(ctx,ctx.other.wasm.tier2); }});
    assert.equal(selected.cuts,18);
    for(const probe of Object.values(selected.inspection)) {
      assert.equal(probe.commits+probe.bailouts,2);
      assert.equal(probe.continuationInstructions,0);
      assert.equal(probe.preciseInstructions,probe.bailouts*8);
    }
    assert.equal(selected.candidate.tier2.selection.tried,"function");
    assert.equal(selected.candidate.tier2.selection.applied,"function");
    assert.equal(selected.candidate.tier2.selection.closed,false);
    assert.equal(selected.candidate.tier2.floatLeaves,1);
    assert.equal(selected.candidate.tier2.leafExits,2);
    assert.equal(selected.timings.find(r=>r.mode==="candidateTier2").trips.warm,2);
    assert.equal(selected.candidate.tier1[0].sha256,selected.tier1[0].sha256);
    assert.equal(selected.candidate.fixed.sha256,selected.fixed.sha256);
    assert(selected.audit.every(a=>a.jit===18 && !a.repairs));
    const measured=benchCycles(module,sample,{...options,mode,leafSite,leafProfile,
      lengths:[10],autoPasses:true,countPasses:true,
      inspect(ctx){ return countCycleMappings(ctx,ctx.other.wasm.tier2); }});
    // A cold miss on the long arm executes seven precise instructions
    // followed by three in the original Tier 1 module.
    for(const [phase,probe] of Object.entries(measured.inspection)) {
      const cold=Number(phase==="cold" && (cache===3 || mode==="shared"));
      assert.equal(probe.commits,1-cold);
      assert.equal(probe.preciseInstructions,7*cold);
      assert.equal(probe.continuations,cold);
      assert.equal(probe.continuationInstructions,3*cold);
    }
    assert.equal(measured.tier2.sha256,traced.tier2.sha256);
    assert.equal(measured.candidate.tier2.selection.applied,"function");
    assert.equal(measured.audit.find(a=>a.mode==="candidateTier2").tier2,10);
  }
  assert.throws(()=>benchCycles(module,sample,{...options,rounds:1,fpFunctions:"count"}),/separately/);
});

test("a sampled leaf can leave at an x87 split and rejoin with the same retired prefix",()=>{
  for (const wide of [false,true]) {
    const {space,frame,data,sample,capture}=setup("e8fb0f0000 83c501 cc",wide);
    // FLD / TEST / JZ. This input takes the side that adds a second
    // term and writes a field before both arms reach FSTP / RET.
    Buffer.from("d90385c97407d803894704eb00d91fc3","hex").copy(data,69632);
    space.map(0x8000n,0x14000n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[0]=42n;
    frame[1]=1n;
    frame[3]=0x8100n;
    frame[4]=0x8ff0n;
    frame[7]=0x8200n;
    frame[FCW]=0x7fn;
    frame[FSW]=32n;
    data.writeFloatLE(3.125,0x14100);
    assert.equal(capture(10).retired,10n);
    assert.equal(data.readFloatLE(0x14200),6.25);
    assert.equal(data.readUInt32LE(0x14204),42);
    const head=start+4096n,leafSite=start+5n,pageCall=[head,head+15n];
    const counts=[[0,3,256,192],[6,3,64,-1],[13,2,256,-1]];
    const leaf=counts.map(([offset],linkIndex)=>({thread:"1",bodyId:4,links:3,tier:1,
      pc:String(head+BigInt(offset)),linkIndex,...(!linkIndex && {blockCounts:counts})}));
    const caller={thread:"1",bodyId:5,links:1,tier:1,pc:String(leafSite),linkIndex:0,
      blockCounts:[[5,1,256,-1]]};
    const leafProfile={entries:[...leaf,caller]};
    const options={pageCall,leafSite,leafProfile,lengths:[8],rounds:0,warmup:0,checkpoints:true};
    for (const mode of ["exclusive","shared"]) {
      const trial=benchCycles(module,sample,{...options,mode,compare:module,floatArms:true});
      assert.equal(trial.trips,1);
      assert.equal(trial.cuts,8);
      assert.equal(trial.tier2.leafPath.retired,3);
      assert.equal(trial.tier2.leafPath.continuations,1);
      assert.equal(trial.candidate.tier2.leafPath.retired,8);
      // The caller vote can request an inspection. A single-return body
      // with a nonempty x87 stack on its early edge cannot attest a leaf.
      const fallback=benchCycles(module,sample,{...options,mode,compare:module,autoPasses:true});
      assert.equal(fallback.candidate.tier2.selection.tried,wide?"path":"function");
      assert.equal(fallback.candidate.tier2.selection.applied,"path");
      assert.equal(fallback.candidate.tier2.floatLeaves,undefined);
      assert.equal(fallback.candidate.tier2.leafPath.continuations,1);
      assert.equal(fallback.cuts,8);
      assert.equal(trial.candidate.tier2.leafPath.continuations,0);
      assert.equal(trial.candidate.tier1[0].sha256,trial.tier1[0].sha256);
      assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
      assert.deepEqual(trial.audit.map(r=>[r.calls,r.jit,r.tier2]),
        [[1,8,0],[2,8,3],[1,8,8],[1,8,0],[1,8,8],[1,8,8]]);
    }
    // The rarely sampled arm still has a valid continuation. Do
    // not add it just because the input is available at compile time.
    counts[0][3]=242;
    const rare=benchCycles(module,sample,{...options,compare:module,floatArms:true});
    assert.equal(rare.tier2.sha256,rare.candidate.tier2.sha256);
    assert.equal(rare.candidate.tier2.leafPath.continuations,1);
    counts[0][3]=192;
    const bad=entries=>()=>benchCycles(module,sample,{...options,leafProfile:{entries}});
    assert.throws(bad([...leaf,{...caller,thread:"2"}]),/same thread/);
    assert.throws(bad([leaf[0],leaf[2],caller]),/Incomplete/);
    assert.throws(bad([...leaf,{...caller,blockCounts:[[5,1,20,21]]}]),/Invalid leaf counter/);
    assert.throws(bad([...leaf,{...caller,pageKey:"1/2/2/4096/0"}]),/Changed loop window/);
    assert.throws(()=>benchCycles(module,sample,{...options,leafSite:head+64n}),/cross-page/);
  }
});

test("private PE32 call costs verify the stack and both x87 base registers",()=>{
  // Three stores, then three forward branches to independent labels.
  const body="d903 d84604 d95c2404 d94304 d806 d95c2408 d9442404 d826 d95c240c eb01 cc eb01 cc eb01 cc";
  const {space,data,frame,sample,capture}=setup("e801000000 cc "+body+" c3",false);
  space.map(0x8000n,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  frame[4]=0x8100n;
  frame[3]=0x8200n;
  frame[6]=0x8300n;
  frame[FCW]=0x7fn;
  frame[FSW]=32n;
  for(const [at,value] of [[512,1],[516,2],[768,3],[772,5]])
    data.writeFloatLE(value,81920+at);
  assert.equal(capture(14).retired,14n);
  const head=start+6n,ret=head+BigInt(Buffer.from(body.replaceAll(" ",""),"hex").length);
  const options={pageCall:[head,ret],costs:decompose("plane"),lengths:[13],rounds:0,warmup:0};
  const mapping=sample.parts[0].mappings.find(m=>m[0]==="8000");
  assert.equal(mapping[2],3);
  mapping[3]=7;
  const result=benchCycles(module,sample,options);
  assert.equal(result.trips,1);
  assert.equal(result.audit[2].tier2,13);
  assert(result.costs.indexed>=3);
  assert(result.costs.choices.mapping.executions>=result.costs.indexed*2);
  assert.equal(result.costs.reads+result.costs.writes,0);
  assert(result.timings.some(t=>t.mode==="address"));
  mapping[3]=0;
  const cold=benchCycles(module,sample,options);
  assert.equal(cold.costs.indexed,0);
  assert.equal(cold.costs.unindexed,10);
  assert.deepEqual([cold.costs.reads,cold.costs.writes],[7,3]);
});

test("physical width replay only narrows arithmetic under a complete low-word projection",()=>{
  const code=["local.get $l1","i64.const 4294967295","i64.add","i64.const 4294967295","i64.and"];
  const other=["local.get $l2","i64.const 4294967295","i64.gt_u"];
  assert.deepEqual(projectLowWord([...code,...other]),{arithmetic:1,masks:0,
    lines:["local.get $l1","i32.wrap_i64","i32.const -1","i32.add","i64.extend_i32_u",...other]});
  for (const wide of [false,true]) {
    const {space,frame,sample,capture}=setup("90 ff03 ffc1 39d1 72f8 cc",wide);
    // Above 4 GiB in the 64-bit guest. Both physical indices are small.
    const address=wide?0x100300000n:0x300000n;
    space.map(address,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[2]=1000n;
    frame[3]=address;
    assert.equal(capture(1+4*16).retired,65n);
    for (const mode of ["exclusive","shared"]) {
      const result=benchCycles(module,sample,{pageLoop:start+1n,lengths:[4],rounds:0,warmup:0,mode,costs:physicalWidths});
      assert.equal(result.trips,15);
      for (const width of ["M32","M64"]) {
        const has=label=>result.timings.some(t=>t.mode===label+width && t.bytes>0);
        assert.ok(has("body"));
        assert.equal(has("projected"),!wide);
      }
    }
  }
});

test("a prepared page loop has a single-entry control and keeps the terminating arm cold",()=>{
  for (const wide of [false,true]) {
    // The prefix can steal the loop binding if it is compiled first.
    const {space,frame,sample,capture}=setup("90 ff03 ffc1 39d1 72f8 cc",wide);
    space.map(0x300000n,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[2]=1000n;
    frame[3]=0x300000n;
    assert.equal(capture(1+4*16).retired,65n);
    const options={pageLoop:start+1n,lengths:[4],rounds:2,repeats:2,warmup:1};
    const {timings,trips,fixed,audit}=benchCycles(module,sample,options);
    assert.deepEqual(audit.map(t=>[t.jit,t.tier2]),[[60,0],[60,60],[60,60]]);
    assert.equal(trips,15);
    assert.equal(timings.length,6);
    assert.equal(fixed.blocks,1);
    const cut=benchCycles(module,sample,{...options,costs:boundaries});
    assert.deepEqual(cut.timings.map(r=>r.mode),
      ["fixed","publishOnce","publishEach","dispatchOnce","dispatchEach","dispatchSplit"]);
    assert.equal(cut.costs.dispatchOnce.calls,1);
    assert.equal(cut.costs.dispatchEach.tier2,60);
    assert.equal(cut.costs.dispatchEach.calls,15);
    assert.equal(cut.costs.dispatchSplit.stops,30);
    assert.equal(cut.costs.dispatchSplit.shortBudget,15);
    assert.equal(cut.costs.dispatchSplit.jit,45);
    assert.equal(cut.costs.dispatchSplit.repairs,0);
    const compared=benchCycles(module,sample,{...options,compare:module,probe:probeSlots});
    assert.equal(compared.candidate.tier2.bytes,compared.tier2.bytes);
    assert.equal(compared.timings.length,12);
    assert.deepEqual(compared.audit.map(a=>a.tier2),[0,60,60,0,60,60]);
    assert.deepEqual(compared.slots.map(s=>s.mode),compared.audit.map(a=>a.mode));
    assert.deepEqual(compared.slots.slice(0,3).map(s=>s.reads),compared.slots.slice(3).map(s=>s.reads));
    assert.throws(()=>benchCycles(module,sample,{...options,compare:module,costs:boundaries}),
      /separately from diagnostic/);
    assert.throws(()=>benchCycles(module,sample,{...options,pageLoop:start+2n}),/backward branch/);
  }
});

// Sum a pair of signed words, convert to a scalar float and write
// it to a second array. The two walks may run out of room on
// different trips, or meet through an alias on another page.
function strideRecording({step=12,advance=4,src=512,dst=128,alias=false}={}) {
  const inc=n=>(n&255).toString(16).padStart(2,"0");
  const {space,frame,data,sample,capture}=setup(
    "90 0fbf06 0fbf5602 01d0 0f57c0 f30f2ac0 f30f1107 4883c6"+inc(step)+" 4883c7"+inc(advance)+" ffc9 75e0 cc");
  const base=0x100300000n,out=base+16384n;
  // Make each successive guest page point at a nonconsecutive
  // physical frame. Fill the intervening pages with sentinel values.
  for(const i of [0n,1n]) {
    space.map(base+4096n*i,81920n+8192n*i,3);
    space.map(out+4096n*i,(alias?81920n:86016n)+8192n*i,3);
  }
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  for(let i=81920;i<98304;i+=2)data.writeUInt16LE((i*79)&65535,i);
  frame[1]=128n;
  frame[6]=base+BigInt(src);
  frame[7]=out+BigInt(dst);
  frame[MXCSR]=0x1fa0n;
  assert.equal(capture(1+10*18).retired,181n);
  // The recording fixture maps these as ordinary private RAM.
  // Admit only the access bits observed by the reference recorder.
  for(const row of sample.parts[0].mappings) if(!(row[2]&4)) row[3]=row[2]&3;
  return sample;
}

test("automatic pass selection proves a PE32 x87 graph and an AMD64 array window independently",()=>{
  const {frame,data,capture,sample}=callerFixture();
  for(let i=1;i<=32;++i) data.writeFloatLE(i%2?0.5:2,0x15000+i*4);
  assert.equal(capture(39*12+1).retired,469n);
  const head=start+1n;
  const pageProfile={entries:[{pc:String(head),tier:"tier1",bodyId:2,links:1,
    blockCounts:[[Number(head&4095n),10,30000,28000]]}]};
  const profile={pageLoop:head,pageProfile,lengths:[10]};
  const options={autoPasses:true,compare:module,rounds:0,warmup:0,checkpoints:true};
  for(const mode of ["exclusive","shared"]) {
    const call=benchCycles(module,sample,{...options,mode,lengths:[18,19,20,21]});
    assert.equal(call.cuts,call.instructions);
    assert.equal(call.candidate.tier2.selection.applied,"feasible");
    assert.equal(call.candidate.tier2.selection.x87,true);
    assert.equal(call.candidate.tier2.selection.call,true);
    assert.equal(call.candidate.tier2.floatLeaves,1);
    const callerEntry=[start,start+4096n,start+10n];
    const rotate=extra=>benchCycles(module,sample,{...options,mode,callerEntry,
      lengths:[18,19,20,21],...extra});
    const caller=rotate({autoBaseline:true});
    assert.equal(caller.candidate.tier2.selection.tried,"continuation");
    assert.equal(caller.candidate.tier2.selection.applied,"continuation");
    assert.equal(caller.candidate.tier2.sha256,caller.tier2.sha256);
    assert.equal(caller.candidate.tier2.floatLeaves,1);
    assert.equal(caller.cuts,caller.instructions);
    assert.throws(()=>rotate({autoPasses:false,autoBaseline:true}),/same automatic policy/);
    const loop=benchCycles(module,strideRecording({src:4048}),{...options,...profile,mode});
    assert.equal(loop.cuts,loop.instructions);
    assert.equal(loop.candidate.tier2.selection.applied,"window");
    assert.equal(loop.candidate.tier2.selection.x87,false);
    assert.equal(loop.candidate.tier2.selection.call,false);
    assert.equal(loop.candidate.tier2.loopBodies,1);
    const counted=rotate({countPasses:true});
    const window=benchCycles(module,strideRecording({src:4048}),{...options,...profile,mode,countPasses:true});
    for(const [normal,probe] of [[caller,counted],[loop,window]]) {
      const body=p=>p.timings.find(t=>t.mode==="candidateTier2");
      assert.equal(body(normal).trips,undefined);
      assert(body(probe).trips.warm>0 && body(probe).trips.warm<=probe.trips);
      assert.equal(probe.cuts,normal.cuts);
      assert.deepEqual(probe.candidate.tier2.selection,normal.candidate.tier2.selection);
    }
    assert.throws(()=>rotate({countPasses:true,rounds:1}),/separately from timing/);
    for(const trial of [call,caller,loop,counted,window]) {
      assert.deepEqual(trial.tier1.map(x=>x.sha256),trial.candidate.tier1.map(x=>x.sha256));
      assert.equal(trial.fixed.sha256,trial.candidate.fixed.sha256);
      assert(trial.audit.every(row=>!row.misses && !row.repairs && row.jit===trial.instructions));
    }
  }
  assert.equal(frame[7],24n);
  assert.throws(()=>benchCycles(module,strideRecording(),{...options,...profile,loopBodies:true}),
    /automatic selection/);
});

test("a Region SSA loop stops a mixed-stride window at the first page or physical alias",()=>{
  for(const input of [
    {},{src:4048},{dst:4076},{src:4144,step:-12},{dst:4112,advance:-4},
    {src:360,step:-12,dst:4080,advance:4},
    {src:512,dst:560,alias:true},
  ]) {
    const sample=strideRecording(input);
    const mode="shared",head=start+1n;
    const files={};
    const result=benchCycles(module,sample,{pageLoop:head,lengths:[10],mode,checkpoints:true,
      loopBaseline:"shared",loopBodies:"count-window",compare:module,rounds:0,warmup:0,
      save:wasm=>Object.assign(files,wasm),
      inspect({part,windows,plan}) {
        const direct=directMemory(module,part,true,mode),{env,epoch}=direct;
        const w=windows[0];
        const base=plan.variants.find(v=>v.name==="tier2").bindings[0].base;
        function probes(bytes) {
          let count=0;
          const {f}=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env:{...env,
            probe:(...args)=>{count++;return env.probe(...args);}}}).exports;
          for(let i=0;i<2;++i){
            direct.reset(w);
            count=0;
            assert.equal(f(0n,base,epoch,0n,w.budget),w.budget);
          }
          return count;
        }
        const counts=[probes(files.tier2),probes(files.candidateTier2)];
        // Shift the fifth pair across the page. With -1 the first
        // word splits, with -2 only the aggregate interval splits.
        // A standalone baseline correctly stops at SPLIT, so check
        // the resumed run separately from the all-JIT comparison.
        if(input.src===4048) for(const delta of [1n,2n]) {
          const control=memoryFor(module,part,true,mode,false);
          const ref=new ReferenceCpu(control.config);
          const old=new WebAssembly.Instance(plan.variants[0].bindings[0].module,{env}).exports;
          const fast=new WebAssembly.Instance(new WebAssembly.Module(files.candidateTier2),{env}).exports;
          ref.frame.set(w.before);
          ref.frame[6]-=delta;
          control.pages.forEach((p,i)=>p.set(w.pages[i].initial));
          direct.reset(w);
          direct.frame[6]-=delta;
          const done=old.f(0n,base,epoch,0n,w.budget);
          assert.equal(done,40n);
          assert.equal(direct.frame[STOP],26n);
          assert.equal(direct.frame[PC],head);
          assert.equal(direct.frame[FAULT],head);
          direct.frame[STOP]=direct.frame[FAULT]=0n;
          assert.equal(ref.run(done),done);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,control.pages);
          const left=w.budget-done;
          assert.equal(ref.run(left),left);
          assert.equal(fast.f(0n,base,epoch,0n,left),left);
          assert.equal(fast.q.value,BigInt(w.lengths.length-5));
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,control.pages);
          direct.reset(w);
          direct.frame[6]-=delta;
          const before=fast.q.value;
          assert.equal(fast.f(0n,base,epoch,0n,w.budget),w.budget);
          assert.equal(fast.q.value-before,BigInt(w.lengths.length-1));
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,control.pages);
        }
        return counts;
      }});
    assert.equal(result.candidate.tier2.loopBodies,1);
    assert.equal(result.cuts,result.instructions);
    const [before,after]=result.inspection;
    assert.equal(before,2*result.trips);
    assert(after>0);
    const completed=result.timings.find(t=>t.mode==="candidateTier2").trips.warm;
    assert.equal(completed,result.trips-Number(!!input.alias));
    if(input.alias)assert.equal(after,before);
    else assert(after<before,JSON.stringify({input,before,after}));
    assert.equal(result.tier1[0].sha256,result.candidate.tier1[0].sha256);
  }
});

test("leased array walks require an explicit page-loop comparison",()=>{
  for (const wide of [false,true]) {
    const p=wide?"48":"";
    const {space,frame,data,sample,capture}=setup("90 8b0416 0303 8906 "+p+"83c604 "+p+
      "3b7308 72"+(wide?"ef":"f1")+" cc",wide);
    const dest=wide?0x100300000n:0x300000n;
    for(let i=0n;i<3n;i++)space.map(dest+i*4096n,81920n+i*4096n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[2]=4096n;
    frame[3]=dest+8192n;
    frame[6]=dest;
    data.writeUInt32LE(11,90112);
    data.writeBigUInt64LE(dest+2048n,90120);
    assert.equal(capture(1+6*16).retired,97n);
    const options={pageLoop:start+1n,lengths:[6],rounds:0,warmup:0,arrayWalks:true};
    assert.throws(()=>benchCycles(module,sample,options),/Compare array walks/);
    const row={pc:String(start+1n),tier:"tier1",bodyId:4,links:1,bodyBytes:1500,
      blockCounts:[[Number((start+1n)&4095n),6,80000,60001]]};
    const pageProfile={entries:[{...row,links:2},{...row,blockCounts:[[1,6,2,1]]},row]};
    const observed={...options,compare:module,pageProfile};
    const saved={};
    const inspect=()=>["tier2","candidateTier2"].map(k=>saved[k].length);
    const traced=benchCycles(module,sample,{...observed,inspect,save:files=>Object.assign(saved,files)});
    assert.deepEqual(traced.inspection,[traced.tier2.bytes,traced.candidate.tier2.bytes]);
    assert.notDeepEqual(saved.tier2,saved.candidateTier2);
    for(const timing of [{rounds:1},{warmup:1}])
      assert.throws(()=>benchCycles(module,sample,{...observed,...timing,inspect}),
        /separately from diagnostic/);
    assert.deepEqual(traced.observed,{offset:Number((start+1n)&4095n),size:6,
      visits:80000,taken:60001,bodyBytes:1500});
    assert.equal(traced.tier1[0].sha256,traced.candidate.tier1[0].sha256);
    assert.equal(traced.candidate.tier1[0].arrayLoops,0);
    assert.equal(traced.candidate.tier2.arrayLoops,1);
    assert.deepEqual(traced.audit.map(t=>t.jit),[90,90,90,90,90,90]);
    assert.throws(()=>benchCycles(module,sample,{...observed,lengths:[5]}),/observed loop length/);
    assert.throws(()=>benchCycles(module,sample,{...observed,arrayWalks:false,pageLoop:undefined}),
      /profile needs a page loop/);
    assert.throws(()=>benchCycles(module,sample,{...observed,
      pageProfile:{entries:[{...row,pageKey:"1/2/1/4096/0"}]}}),/Changed loop window/);
    for (const bad of [{links:2},{pc:String(start+2n)},{tier:2},{blockCounts:[]},
        {blockCounts:[[1,6,3,4]]},{blockCounts:[[1,6,3,0]]},{blockCounts:[[1,6,3.2,2]]}])
      assert.throws(()=>benchCycles(module,sample,{...observed,pageProfile:{entries:[{...row,...bad}]}}),
        /Missing a single-entry/);
    for(const mode of ["exclusive","shared"]) {
      const r=benchCycles(module,sample,{...options,mode,compare:module});
      assert.equal(r.trips,15);
      assert.equal(r.candidate.fixed.arrayLoops,1);
      assert.equal(r.candidate.tier1[0].arrayLoops,1);
      assert.deepEqual(r.audit.map(t=>t.jit),[90,90,90,90,90,90]);
    }
  }
});

test("a prepared page loop keeps every visited arm inside the fixed body",()=>{
  for (const wide of [false,true]) {
    // inc ecx, test cl,1, jz .next, inc eax, .next: cmp ecx,edx, jb .head.
    const {space,frame,sample,capture}=setup("90 ffc1 f6c101 7402 ffc0 39d1 72f3 cc",wide);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[2]=1000n;
    assert.equal(capture(89).retired,89n);
    for(const [lengths,blocks,trips,steps] of [[[5,6],3,15,83],[[5],2,7,35]]) {
      const result=benchCycles(module,sample,{pageLoop:start+1n,lengths,rounds:0,warmup:0});
      assert.equal(result.trips,trips);
      assert.equal(result.fixed.blocks,blocks);
      assert.equal(result.instructions,steps);
      assert.deepEqual(result.audit.map(v=>[v.jit,v.tier2,v.repairs]),
        [[steps,0,0],[steps,steps,0],[steps,steps,0]]);
    }
  }
});

test("cycle decomposition witnesses the conversions and refuses shared or unproven input",()=>{
  assert.throws(()=>decompose("scan"),/call loop or a stereo/);
  const costs=decompose("stereo");
  assert.throws(()=>costs({mode:"shared"}),/isolated exclusive/);
  const options={costs,pageLoop:start,lengths:[6],rounds:2,repeats:2,warmup:1};
  function loop(mxcsr) {
    // A non-exact integer followed by three zero lanes. The precision
    // flag must already be sticky when substituting a bare conversion.
    const {space,frame,sample,capture,data}=setup("8b03 660f6ec0 0f5bc0 ffc1 39d1 72f1");
    space.map(0x300000n,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[MXCSR]=mxcsr;
    frame[2]=1000n;
    frame[3]=0x300000n;
    data.writeInt32LE(-16777217,81920);
    assert.equal(capture(6*8).retired,48n);
    return sample;
  }
  assert.throws(()=>benchCycles(module,loop(0x1f80n),options),/masked scalar/);
  const result=benchCycles(module,loop(0x1fa0n),options);
  assert.equal(result.trips,7);
  // All 28 lanes stay in Wasm. Clearing PE above still reaches the
  // complete helper and is rejected by the diagnostic substitution.
  assert.deepEqual(result.costs.helper,{});
  assert.equal(result.costs.reads,1); // One translation, seven uses.
  assert(result.timings.some(t=>t.mode==="combined"));
});

test("direct Wasm gaps pair rounds before taking differences, ratios and MAD",()=>{
  const rows=[{mode:"scan",ns:[2,20,4]}];
  for (const key of ["tier1","tier2","fixed"]) {
    const name="candidate"+key[0].toUpperCase()+key.slice(1);
    rows.push({mode:key,ns:[10,20,8]},{mode:key+"Dispatch",ns:[8,19,11]},
      {mode:name,ns:[8,21,6]},{mode:name+"Dispatch",ns:[12,24,10]});
  }
  const {directNs,baseline,candidate,change}=pairedGaps(rows,"scan");
  assert.deepEqual(directNs,{median:4,mad:2});
  for (const key of ["tier1","tier2","fixed"]) {
    assert.deepEqual(baseline[key].ratio,{median:2,mad:1});
    assert.deepEqual(baseline[key].gapNs,{median:4,mad:4});
    assert.deepEqual(baseline[key].boundaryNs,{median:-1,mad:1});
    assert.deepEqual(baseline[key].dispatchedRatio,{median:11/4,mad:4-11/4});
    assert.deepEqual(candidate[key].ratio,{median:1.5,mad:1.5-21/20});
    assert.deepEqual(candidate[key].dispatchedRatio,{median:2.5,mad:2.5-24/20});
    assert.deepEqual(change[key].bodyNs,{median:-2,mad:0});
    assert.deepEqual(change[key].ratio,{median:-0.5,mad:0.5});
    assert.deepEqual(change[key].boundaryNs,{median:4,mad:2});
    assert.equal(change[key].faster,2);
  }
  assert.throws(()=>pairedGaps(rows.slice(1),"scan"),/direct Wasm/);
  assert.throws(()=>pairedGaps([...rows,rows[0]],"scan"),/direct Wasm/);
  assert.throws(()=>pairedGaps(rows.slice(0,-1),"scan"),/Unmatched samples/);
  assert.throws(()=>pairedGaps([{mode:"scan",ns:[2,0,4]},...rows.slice(1)],"scan"),/direct Wasm/);
  assert.throws(()=>pairedGaps([{mode:"scan",ns:[2,1]},...rows.slice(1)],"scan"),/Unmatched samples/);
});

test("direct record scan preserves full 64-bit comparisons, status and every byte",()=>{
  for (const base of [0x300000n,0x7ffffffffffff000n]) {
    // Load field, form the next pointer, skip the rare equality arm.
    const {space,frame,sample,capture,data}=setup("4d8b5318 4d8d4b08 4c3bd3 7504",true,4083);
    data.write("4983c3284c3bde75e6",69632+4,"hex");
    space.map(base,81920n,1);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    frame[3]=123n;
    frame[6]=base+2048n;
    frame[11]=base+16n;
    for (let i=0;i<16;i++) data.writeBigUInt64LE(0x100000000n+BigInt(i),81920+40+i*40);
    assert.equal(capture(7*16).retired,112n);
    const options={lengths:[7],limit:4,rounds:2,repeats:1,warmup:0};
    const result=benchCycles(module,sample,{...options,extra:calculation("scan"),compare:module});
    const {timings,trips,gap}=result;
    assert.equal(trips,15);
    assert.equal(timings[3].mode,"scan");
    assert.equal(gap.reference,"scan");
    assert.match(gap.sha256,/^[0-9a-f]{64}$/);
    assert.equal(result.tier1[0].sha256,result.candidate.tier1[0].sha256);
    assert.equal(result.tier2.sha256,result.candidate.tier2.sha256);
    assert(gap.baseline.tier1.ratio.median>0);
    assert(gap.candidate.tier2.bodyNs.median>0);
    assert(gap.clock.callNs.median>=gap.clock.perTripNs.median);
    const cold=benchCycles(module,sample,{...options,rounds:0,extra:calculation("scan")});
    assert.deepEqual(cold.gap,{reference:"scan",sha256:gap.sha256});
    assert.throws(()=>benchCycles(module,sample,{...options,extra:calculation("plane")}),/Unexpected architecture/);
  }
  assert.throws(()=>calculation("constructor"),/Unknown cycle/);
});

test("exit ranges require both exact transfers on the last uninterrupted trip",()=>{
  const edge=[1n,2n,3n,4n];
  const pcs=[1n,2n,1n,2n,3n,8n,4n];
  const find=(pcs,inputs=new Map())=>exitRanges({pcs,inputs},edge,1,2);
  assert.deepEqual(find(pcs),[{entry:2,arm:4,end:6,lengths:[4]}]);
  for (const at of [3,4,5,6]) assert.deepEqual(find(pcs,new Map([[at,[]]])),[]);
  assert.deepEqual(find([1n,5n,2n,3n,8n,4n]),[]);
  assert.deepEqual(find([1n,2n,3n,8n,5n,4n]),[]);
  assert.deepEqual(find([1n,2n,3n,3n,8n,4n]),[]);
});

test("replay checks a loop departure through a real CALL after every possible cut",()=>{
  for (const wide of [true,false]) {
    const {space,frame,sample,capture,data}=setup("e9fb0f0000",wide);
    const site=start+4096n,target=site+4096n;
    space.map(target,73728n,5);
    space.map(0x300000n,81920n,3);
    space.mappingEpoch=()=>1n;
    space.codeCurrent=()=>true;
    // Test CL, increment ESI or EDI, rejoin, loop until ECX=8.
    data.write("f6c101750bffc6eb17",69632,"hex");
    data.write("ffc7eb0c",69632+16,"hex");
    data.write("ffc183f9080f82d5efffffffc0e8ce0f0000",69632+32,"hex");
    data.write("90cc",73728,"hex");
    frame[4]=0x300800n;
    assert.equal(capture(67).retired,67n);
    assert.equal(frame[PC],target+1n);
    assert.equal(data.readUInt32LE(81920+2048-(wide?8:4)),Number(site+50n));
    const edge=[start,site,site+43n,target];
    const options={edge,compare:module,mode:wide?"shared":"exclusive",pairOnly:true,
      checkpoints:true,slots:true,rounds:2,warmup:1,repeats:2};
    const result=benchExit(module,sample,options);
    assert.equal(result.selected.crossings,8);
    assert.deepEqual(result.ranges,[{entry:56,arm:64,end:66,lengths:[10]}]);
    assert.equal(result.cuts,10);
    // The baseline already links the last two blocks on one page.
    const path=[10,8,2];
    assert.deepEqual(result.audit.map(a=>[a.mode,a.jit,a.tier2,a.calls]),
      [["tier1",10,0,2],["tier2",...path],["candidate",...path]]);
    for (const [index,slots] of result.slots.entries()) {
      assert.equal(slots.writes[PC],result.audit[index].calls);
      assert.equal(slots.writes[STOP],result.audit[index].calls);
      assert.equal(slots.reads.length,LOCK);
      assert.equal(slots.writes.length,LOCK);
    }
    assert.deepEqual(result.slots[1].reads,result.slots[2].reads);
    assert.deepEqual(result.slots[1].writes,result.slots[2].writes);
    const trial=benchExit(module,sample,{...options,rounds:0,extendExit:true});
    assert.deepEqual(trial.audit.map(a=>[a.tier2,a.calls]),[[0,2],[8,2],[10,1]]);
    assert.equal(trial.slots[2].writes[PC],1);
    assert.deepEqual(result.orders[0],result.orders[1].toReversed());
    assert.throws(()=>benchExit(module,sample,{...options,edge:[start,start,site,target]}),
      /four different/);
    assert.throws(()=>benchExit(module,sample,{...options,edge:[...edge.slice(0,3),target+1n]}),
      /No complete exit/);
  }
});

test("field control preserves the prologue and two-channel update for both bit widths above 4 GiB",()=>{
  const page=0x100010000n,base=page+4096n,caller=page+1536n,site=page+2048n,consumer=caller+42n;
  const code=Buffer.alloc(4096);
  function relative(pc,prefix,table) {
    const at=Number(pc-page);
    code.set(prefix,at);
    code.writeInt32LE(Number(table-pc)-prefix.length-4,at+prefix.length);
  }
  relative(site+9n,[0x4c,0x8d,0x05],base+1536n);
  relative(caller-0x125n,[0x48,0x8b,0x05],base+960n);
  for (const [prefix,delta] of [[0,0n],[63,22n],[14,0x140n]]) for (const wideField of [false,true]) {
    const head=caller-delta,n=prefix+(wideField?40:33);
    const outer=prefix===63,prologue=prefix===14;
    const offset=wideField?6:1,width=wideField?5:4;
    const input=Buffer.alloc(4096);
    const obj=base+128n,stream=base+224n,s=2000,bp=base+2088n;
    const before=new BigUint64Array(LOCK);
    before[PC]=head;
    before[1]=obj;
    before[2]=stream;
    before[3]=83n;
    before[4]=base+2048n;
    before[5]=bp;
    before[6]=61n;
    before[7]=95n;
    before[12]=base+640n;
    before[13]=base+704n;
    before[15]=2n;
    before[MXCSR]=0x1fa0n;
    input[128+52]=2;
    input[128+53]=9;
    input[128+58]=width;
    input.writeUInt32LE(offset,224);
    input.writeBigUInt64LE(base+256n,232);
    input.writeUInt32LE(8,240);
    input[256]=0xc0;
    input[257]=0x02;
    input.writeUInt32LE((1<<width)-1,1536+4*width);
    input.fill(0xa5,s,s+80);
    if (prologue) {
      before[4]+=64n;
      before[5]=0x123456789abcn;
      before[8]=0xabcdeffedcban;
      before[14]=47n;
      before[15]=59n;
      before[MXCSR]=0x1f80n;
      input.fill(0xa5,s+80,s+152);
      input.writeBigUInt64LE(33n,960);
    }
    if (outer) {
      input.writeBigUInt64LE(base+352n,s+104);
      input.writeBigUInt64LE(caller+0x49fn,s+112);
      input.writeBigUInt64LE(1n,s+120);
      input.writeBigUInt64LE(obj,s+144);
      input.writeBigUInt64LE(3n,352);
      input.writeBigUInt64LE(stream,448);
      input.writeBigUInt64LE(base+768n,640);
      input.writeBigUInt64LE(base+832n,648);
      input.writeFloatLE(1,704);
      input.writeFloatLE(3,708);
      input.writeFloatLE(2,772);
      input.writeFloatLE(4,836);
      input.writeBigUInt64LE(33n,960);
    }
    const frame=new BigUint64Array(FRAME_BYTES/8),data=Buffer.from(input);
    frame.set(before);
    frame[LOCK]=4096n;
    frame[LOCK_MASK]=255n*64n;
    if (prologue) {
      frame[3]=stream;
      frame[4]-=64n;
      data.writeBigUInt64LE(caller-0x109n,s+48);
      data.writeBigUInt64LE(33n^bp,s+88);
      for(const [at,reg] of [[104,5],[120,3],[128,6],[136,7],[144,14]])
        data.writeBigUInt64LE(before[reg],s+at);
    }
    if (outer) {
      frame[3]=stream;
      frame[14]=obj;
      frame[26]=0x40e00000n;
      data.writeFloatLE(3,772);
      data.writeFloatLE(7,836);
      data.writeBigUInt64LE(caller-0x109n,s+48);
      data.writeBigUInt64LE(33n^bp,s+88);
      data.writeBigUInt64LE(2n,s+120);
    }
    data.writeBigUInt64LE(consumer,s);
    data.writeBigUInt64LE(frame[3],s+8);
    data.writeBigUInt64LE(prefix?obj:before[7],s+40);
    data.writeBigUInt64LE(frame[3],s+56);
    data.writeBigUInt64LE(bp,s+64);
    data.writeBigUInt64LE(outer?before[13]:prologue?before[8]:before[6],s+72);
    frame[0]=frame[8]=wideField?11n:0n;
    frame[1]=wideField?2n:1n;
    frame[2]=BigInt(offset+width);
    frame[4]-=40n;
    frame[5]=stream;
    frame[6]=obj;
    frame[7]=9n;
    frame[9]=base+256n;
    frame[10]=BigInt(offset);
    frame[PC]=consumer+4n;
    frame[18]=frame[20]=wideField?0n:1n;
    const pcs=[head],budget=BigInt(n);
    if (prefix) {
      pcs[7]=prologue?caller-0x125n:caller+0x49fn;
      pcs[prefix-1]=caller-0x10en;
      pcs[prefix]=caller;
    }
    pcs[prefix+10]=consumer-5n;
    pcs[prefix+11]=site;
    pcs[n-3]=site+0x180n;
    pcs[n-2]=consumer;
    pcs[n-1]=consumer+2n;
    const part={map:new Map([[page,{index:0,rights:5,immutable:true}],[base,{index:1,rights:3}]]),
      pages:[{initial:code},{}],pcs};
    const w={entry:0,before,budget,lengths:[n],pages:[{initial:code},{initial:input}],
      expected:{frame,retired:budget,pages:[code,data]}};
    const config={module,part,wide:true,head,via:prefix?caller:undefined,site,consumer,mode:"shared",windows:[w]};
    const [row]=calculation("field")(config);
    row.reset(w);
    assert.equal(row.run(w.budget),budget);
    assert.deepEqual(row.frame,frame);
    assert.deepEqual(row.pages,w.expected.pages);
    if(!prefix) {
      // The public leaf receives the stream and width directly.
      // Only its own save word may change. Use a different dynamic RET.
      const args=before.slice(),stack=Buffer.from(input),out=frame.slice();
      args[PC]=site;
      args[1]=stream;
      args[2]=BigInt(width);
      args[4]=base+BigInt(s);
      args[5]=stream;
      args[6]=obj;
      args[7]=9n;
      stack.writeBigUInt64LE(page+800n,s);
      out[PC]=page+800n;
      const bytes=Buffer.from(stack);
      bytes.writeBigUInt64LE(args[3],s+8);
      const window={entry:11,before:args,budget:budget-13n,lengths:[n-13],pages:[{initial:code},{initial:stack}],
        expected:{frame:out,retired:budget-13n,pages:[code,bytes]}};
      const leaf={module,part,wide:true,head:site,site:site+0x180n,mode:"shared",leafOnly:true,windows:[window]};
      const [single]=calculation("field")(leaf);
      single.reset(window);
      assert.equal(single.run(window.budget),window.budget);
      assert.deepEqual(single.frame,out);
      assert.deepEqual(single.pages,window.expected.pages);
      pcs[n-3]++;
      assert.throws(()=>calculation("field")(leaf),/ending at RET/);
      pcs[n-3]--;
    }
    if (outer) {
      before[MXCSR]=0x1f80n;
      assert.throws(()=>calculation("field")(config),/field lookup/);
      before[MXCSR]=0x1fa0n;
    }
    if (prologue) {
      pcs[7]++;
      assert.throws(()=>calculation("field")(config),/field lookup/);
      pcs[7]--;
      before[4]=base+16n;
      assert.throws(()=>calculation("field")(config),/range for stack/);
      before[4]=base+2112n;
    }
    pcs[n-1]++;
    assert.throws(()=>calculation("field")(config),/field lookup/);
  }
});

test("box overlap control preserves early returns, equality, stack scratch and popped x87 values",()=>{
  const code=Buffer.alloc(4096),base=0x20000,sp=base+272,site=start+256n,consumer=start+18n;
  const part={map:new Map([[start,{index:0,rights:5,immutable:true}],
    [BigInt(base),{index:1,rights:3}]]),pages:[{initial:code},{}],pcs:[]};
  function make(axis,value) {
    const before=new BigUint64Array(LOCK),input=Buffer.alloc(4096);
    before[0]=BigInt(base+60);
    before[4]=BigInt(sp);
    before[PC]=start;
    before[FCW]=0x7fn;
    before[FSW]=0x122n;
    before[FTW]=0xffffn;
    input.writeFloatLE(value,64+4*axis);
    for(let i=0;i<3;i++){
      input.writeFloatLE(1,76+4*i);
      input.writeFloatLE(1,sp-base+360+4*i);
    }
    const hit=Math.abs(value)<=2,n=hit?55:55-axis*15;
    const data=Buffer.from(input),frame=new BigUint64Array(FRAME_BYTES/8);
    data.writeUInt32LE(Number(consumer),sp-base-8);
    data.writeFloatLE(2,sp-base-4);
    frame.set(before);
    frame[6]=before[0];
    frame[0]=BigInt(hit);
    frame[1]=BigInt(sp+348);
    frame[2]=before[0]+4n;
    frame[PC]=consumer+(hit?11n:4n);
    frame[18]=frame[20]=BigInt(!hit);
    frame[FSW]=0x22n+(hit?(Math.abs(value)===2?0x4000n:0n):0x100n);
    frame[68]=site+[0x86n,0x59n,0x2an][axis];
    frame[69]=BigInt(sp-4);
    frame[70]=0x6d9n;
    frame[84]=1n<<63n;
    frame[85]=16384n;
    if(value!==0) {
      frame[86]=1n<<63n;
      frame[87]=BigInt(16383+Math.log2(Math.abs(value)));
    }
    frame[LOCK]=4096n;
    frame[LOCK_MASK]=255n*64n;
    const entry=part.pcs.length,budget=BigInt(n);
    part.pcs[entry]=start;
    part.pcs[entry+5]=site;
    part.pcs[entry+n-2]=consumer;
    part.pcs[entry+n-1]=consumer+2n;
    return {entry,lengths:[n],budget,before,pages:[{initial:code},{initial:input}],
      expected:{retired:budget,frame,pages:[code,data]}};
  }
  const windows=[make(2,4),make(1,-4),make(0,4),make(0,-2),make(0,0)];
  const config={module,part,wide:false,head:start,site,consumer,windows,mode:"shared"};
  const [run]=calculation("overlap")(config);
  for(const w of windows) {
    run.reset(w);
    assert.equal(run.run(w.budget),w.budget);
    assert.deepEqual(run.frame,w.expected.frame);
    assert.deepEqual(run.pages,w.expected.pages);
  }
  const reject=(change,re)=>{
    const w=make(0,2);
    change(w);
    assert.throws(()=>calculation("overlap")({...config,windows:[w]}),re);
  };
  reject(w=>w.before[FCW]=0x37fn,/24-bit/);
  reject(w=>w.before[DATA_BASES+2]=16n,/flat/);
  reject(w=>w.before[0]=BigInt(sp-12),/Aliased/);
  reject(w=>w.before[0]=BigInt(base+4096-8),/Unproven/);
  reject(w=>w.pages[1].initial.writeFloatLE(Infinity,64),/normal finite/);
});

test("vector call control rejects on each axis, returns through the stack and retains popped cells",()=>{
  // Equal extents and a diagonal direction put four of the cross
  // products right on the limit. Equality must continue the search.
  const code=Buffer.alloc(4096),base=0x20000,sp=base+272,site=start+220n;
  code.writeUInt16LE(0x05dd,65);
  code.writeUInt32LE(base+768,67);
  const part={map:new Map([[start,{index:0,rights:5,immutable:true}],
    [BigInt(base),{index:1,rights:3}]]),pages:[{initial:code},{}],pcs:[]};
  const before=new BigUint64Array(LOCK);
  before[0]=0x1234n;
  before[1]=BigInt(base+512);
  before[4]=BigInt(sp);
  before[PC]=start;
  before[FCW]=0x7fn;
  before[FSW]=32n;
  before[FTW]=0xffffn;
  function vector(n,x,y,z,cells) {
    const input=Buffer.alloc(4096),budget=BigInt(n);
    input.writeDoubleLE(0.5,768);
    [x,y,z,1,1,1].forEach((v,i)=>input.writeFloatLE(v,512+4*i));
    for(let i=0;i<3;i++)input.writeFloatLE(2,720+4*i);
    input.writeUInt32LE(0xabcdef,256);
    input.writeUInt32LE(0x10080,272);
    input.writeUInt32LE(base+640,276);
    input.writeUInt32LE(base+720,280);
    const data=Buffer.from(input),frame=new BigUint64Array(FRAME_BYTES/8);
    frame.set(before);
    frame[0]=0n;
    frame[2]=BigInt(base+720);
    frame[4]+=12n;
    frame[PC]=0x10080n;
    frame[FSW]|=256n;
    frame[68]=start+(n===143?409n:213n);
    frame[69]=BigInt(sp+(n>=124?4:8));
    frame[70]=n===143?0x6d9n:0x5d8n;
    frame[LOCK]=4096n;
    frame[LOCK_MASK]=255n*64n;
    for(const [i,v] of cells.entries()) {
      if (v===0)continue;
      frame[86-2*i]=1n<<63n;
      frame[87-2*i]=BigInt(16383+Math.log2(Math.abs(v))+(v<0?32768:0));
    }
    if(n!==36)data.writeFloatLE(2,256);
    [x,y,z].forEach((v,i)=>data.writeFloatLE(v,260+4*i));
    data.writeFloatLE(n>=124?4:2,276);
    data.writeFloatLE(n<99?2:n===124?8:4,280);
    return {entry:0,lengths:[n],budget,before,pages:[{initial:code},{initial:input}],
      expected:{retired:budget,frame,pages:[code,data]}};
  }
  const windows=[
    vector(36,4,0,0,[0.5,0.5,2,1]),vector(57,0,4,0,[2,4,2,2,2]),
    vector(78,0,0,4,[2,0,2,4,4,2,1]),vector(99,0,2,-2,[2,2,2,-2,8,4,2]),
    vector(124,-2,0,2,[2,0,2,-2,8,4,2]),vector(143,2,-2,0,[8,4,2,1,2,4,2]),
  ];
  for(const w of windows)part.pcs[Number(w.budget)-1]=site;
  const config={module,part,wide:false,head:start,site,windows,mode:"checked"};
  const [direct]=calculation("vector")(config);
  for(const w of windows) {
    direct.reset(w);
    assert.equal(direct.run(w.budget),w.budget);
    assert.deepEqual(direct.frame,w.expected.frame);
    assert.deepEqual(direct.pages,w.expected.pages);
  }
  // The last position word ends at a virtual page boundary. Its
  // adjacent extents vector starts on a non-adjacent physical frame.
  const split=vector(57,0,4,0,[2,4,2,2,2]);
  const padding=Buffer.alloc(4096,0xa5),radii=Buffer.alloc(4096);
  split.before=before.slice();
  split.before[1]=split.expected.frame[1]=BigInt(base+4084);
  for(const page of [split.pages[1].initial,split.expected.pages[1]])
    page.copy(page,4084,512,524);
  split.pages[1].initial.copy(radii,0,524,536);
  split.pages.push({initial:padding},{initial:radii});
  split.expected.pages.push(padding,radii);
  const map=new Map(part.map);
  map.set(BigInt(base+4096),{index:3,rights:1});
  const across={...config,windows:[split],part:{...part,map,pages:[...part.pages,{},{}]}};
  const [edge]=calculation("vector")(across);
  edge.reset(split);
  assert.equal(edge.run(split.budget),split.budget);
  assert.deepEqual(edge.frame,split.expected.frame);
  assert.deepEqual(edge.pages,split.expected.pages);
  map.get(BigInt(base+4096)).rights=2;
  assert.throws(()=>calculation("vector")(across),/range for radii/);
  // Overlap on every axis takes the other epilogue. The length
  // matches a late miss but the result and x87 comparison differ.
  const hit=vector(143,0,0,0,[0,4,2,1,2,4,2]);
  hit.expected.frame[0]=1n;
  hit.expected.frame[FSW]=32n;
  hit.expected.pages[1].writeFloatLE(0,280);
  const joined={...config,windows:[hit],site:start+430n,part:{...part,pcs:part.pcs.slice()}};
  joined.part.pcs[142]=joined.site;
  const [both]=calculation("vector")(joined);
  both.reset(hit);
  assert.equal(both.run(143n),143n);
  assert.deepEqual(both.frame,hit.expected.frame);
  assert.deepEqual(both.pages,hit.expected.pages);
  hit.pages[1].initial.writeUInt32LE(sp,276);
  assert.throws(()=>calculation("vector")({...config,windows:[hit]}),/overlaps a spill/);
  assert.throws(()=>calculation("vector")({...config,site:site+1n}),/vector call/);
  assert.throws(()=>calculation("vector","unused"),/No native/);

  // Materialize the vector from two disjoint corners in the caller.
  // Check the actual ADD and RET 8, including a different return PC.
  {
    const head=start+1024n,consumer=head+0x72n;
    code.writeUInt16LE(0x05dd,1024+0x29);
    code.writeUInt32LE(base+768,1024+0x2b);
    const w=vector(36,4,0,0,[0.5,0.5,2,1]);
    w.before=before.slice();
    w.before[PC]=head;
    w.before[4]+=36n;
    w.expected.retired=w.budget=74n;
    w.lengths=[74];
    const {frame,pages}=w.expected;
    frame[2]=BigInt(base+296);
    frame[4]=BigInt(base+320);
    frame[19]=1n; // The stack adjustment carries out of the low nibble.
    const data=w.pages[1].initial,expected=pages[1];
    for(const buf of [data,expected]) {
      buf.writeUInt32LE(base+608,312);
      buf.writeUInt32LE(base+624,316);
      for(let i=0;i<3;++i) {
        buf.writeFloatLE(-1,608+4*i);
        buf.writeFloatLE(1,624+4*i);
      }
    }
    data.fill(0xcd,272,308);
    expected.writeUInt32LE(Number(consumer),272);
    for(let i=0;i<3;++i)expected.writeFloatLE(2,296+4*i);
    const pcs=[head];
    pcs[35]=consumer-5n;
    pcs[36]=start;
    pcs[71]=site;
    pcs[72]=consumer;
    pcs[73]=consumer+3n;
    const ctx={...config,head,consumer,site:start,part:{...part,pcs},windows:[w]};
    for(const back of [0x12345,0xfedca987]) {
      data.writeUInt32LE(back,308);
      expected.writeUInt32LE(back,308);
      frame[PC]=BigInt(back);
      const [body]=calculation("bounds")(ctx);
      body.reset(w);
      assert.equal(body.run(w.budget),74n);
      assert.deepEqual(body.frame,frame);
      assert.deepEqual(body.pages,pages);
    }
    pcs[73]++;
    assert.throws(()=>calculation("bounds")(ctx),/bounds transform/);
    pcs[73]--;
    data.writeUInt32LE(base+288,312);
    assert.throws(()=>calculation("bounds")(ctx),/Aliased bounds stack/);
  }

  // Continue from a prior hit through two box checks. The first
  // result is a miss, so the second trip advances by the skip count.
  const sweep=vector(36,4,0,0,[0.5,0.5,2,1]);
  sweep.before=before.slice();
  sweep.before[0]=1n;
  sweep.before[PC]=0x10080n;
  sweep.before[4]+=12n;
  sweep.before[6]=BigInt(base+448);
  sweep.before[7]=1n;
  const out=sweep.expected.frame;
  out[3]=sweep.before[3]=BigInt(base+864);
  out[5]=sweep.before[5]=BigInt(base+720);
  out[6]=BigInt(base+572);
  out[7]=4n;
  out[1]=out[6]+4n;
  for(const p of [sweep.pages[1].initial,sweep.expected.pages[1]]) {
    p.writeUInt32LE(5,320);
    p.writeUInt32LE(base+508-2*32,900);
    p.writeUInt32LE(2,508);
    p.writeUInt32LE(0xffffffff,536);
    p.copy(p,572,508,540);
  }
  // None of the arguments or the return address is pre-filled.
  sweep.pages[1].initial.fill(0xcd,272,284);
  sweep.lengths=[52,53];
  sweep.expected.retired=sweep.budget=105n;
  const pcs=[];
  for(const [at,prefix] of [[0,16],[52,17]]) {
    pcs[at]=0x10080n;
    pcs[at+2]=at?0x10084n:0x1004bn;
    pcs[at+prefix-1]=0x1007bn;
    pcs[at+prefix]=start;
    pcs[at+prefix+35]=site;
  }
  const loop={...config,head:0x10080n,site:start,part:{...part,pcs},windows:[sweep]};
  const [body]=calculation("sweep")(loop);
  body.reset(sweep);
  assert.equal(body.run(sweep.budget),105n);
  assert.deepEqual(body.frame,sweep.expected.frame);
  assert.deepEqual(body.pages,sweep.expected.pages);
  // Rotate the two branches as well. Both calls now end with the next
  // TEST/JNZ. A miss falls through and sets both PF and ZF.
  for (const missed of [false,true]) {
    const n=missed?53:52,consumer=loop.head,via=consumer-14n;
    const head=consumer+(missed?4n:-0x35n);
    const registers=sweep.before.slice(),frame=out.slice();
    registers[PC]=head;
    if (missed) {
      registers[0]=0n;
      registers[6]=BigInt(base+508);
      registers[7]=2n;
    } else {
      frame[6]=BigInt(base+508);
      frame[7]=2n;
      frame[1]=frame[6]+4n;
    }
    frame[PC]=consumer+4n;
    frame.fill(0n,17,23);
    frame[18]=frame[20]=1n;
    const budget=BigInt(n),expected={...sweep.expected,retired:budget,frame};
    const interval={...sweep,before:registers,expected,lengths:[n],budget};
    const path=[head];
    path[n-43]=via;
    path[n-39]=consumer-5n;
    path[n-38]=start;
    path[n-3]=site;
    path[n-2]=consumer;
    path[n-1]=consumer+2n;
    const ctx={...loop,head,via,consumer,part:{...part,pcs:path},windows:[interval]};
    const [shifted]=calculation("sweep")(ctx);
    shifted.reset(interval);
    assert.equal(shifted.run(budget),budget);
    assert.deepEqual(shifted.frame,frame);
    assert.deepEqual(shifted.pages,expected.pages);
    assert.throws(()=>calculation("sweep")({...ctx,via:via+1n}),/result branch/);
    // Enter at the CALL block with the node already chosen. There is
    // no prior TEST, so the consumer contributes two additional steps.
    const input=registers.slice();
    input[PC]=via;
    input[6]=frame[6];
    input[7]=frame[7];
    const single={...interval,before:input,budget:43n,lengths:[43],expected:{...expected,retired:43n}};
    const plain={...ctx,head:via,via:undefined,part:{...part,pcs:path.slice(n-43)},windows:[single]};
    const [short]=calculation("sweep")(plain);
    short.reset(single);
    assert.equal(short.run(43n),43n);
    assert.deepEqual(short.frame,frame);
    assert.deepEqual(short.pages,expected.pages);
    plain.part.pcs[4]++;
    assert.throws(()=>calculation("sweep")(plain),/result branch/);
    // An unrelated predecessor can reach the same entry with stale EAX.
    registers[0]^=1n;
    const [other]=calculation("sweep")(ctx);
    other.reset(interval);
    assert.equal(other.run(budget),budget);
    assert.deepEqual(other.frame,frame);
    path[n-1]++;
    assert.throws(()=>calculation("sweep")(ctx),/result branch/);
  }
  // A rotated body enters after the caller has advanced once.
  // This shorter first prefix must not skip a second node.
  const rotated={...sweep,entry:11,before:sweep.before.slice(),lengths:[41,53],budget:94n,
    expected:{...sweep.expected,retired:94n}};
  const block=pcs[11]=rotated.before[PC]=0x10072n;
  rotated.before[6]=BigInt(base+508);
  rotated.before[7]=2n;
  const caller={...loop,head:block,caller:{afterReturn:loop.head},windows:[rotated]};
  const [fromCall]=calculation("sweep")(caller);
  fromCall.reset(rotated);
  assert.equal(fromCall.run(rotated.budget),94n);
  assert.deepEqual(fromCall.frame,sweep.expected.frame);
  assert.deepEqual(fromCall.pages,sweep.expected.pages);
  assert.throws(()=>calculation("sweep")({...caller,head:block+1n}),/traversal/);
  // Start after the first CALL using the saved words. Reissuing the
  // pushes or advancing the traversal again would change SP.
  const first=rotated.before.slice();
  first[PC]=start;
  first[1]=BigInt(base+512);
  first[4]=BigInt(sp);
  const active={...rotated,entry:16,before:first,lengths:[36,53],budget:89n,
    pages:sweep.pages.map(p=>({...p,initial:Buffer.from(p.initial)})),expected:{...sweep.expected,retired:89n}};
  const words=active.pages[1].initial;
  words.writeUInt32LE(Number(loop.head),272);
  words.writeUInt32LE(base+300,276);
  words.writeUInt32LE(Number(first[5]),280);
  const inside={...caller,head:start,site:loop.head,caller:{afterReturn:loop.head,atCallee:true},windows:[active]};
  const [fromCallee]=calculation("sweep")(inside);
  fromCallee.reset(active);
  assert.equal(fromCallee.run(active.budget),89n);
  assert.deepEqual(fromCallee.frame,sweep.expected.frame);
  assert.deepEqual(fromCallee.pages,sweep.expected.pages);
  words.writeUInt32LE(Number(loop.head)+1,272);
  assert.throws(()=>calculation("sweep")(inside),/return address/);
  // The two epilogues retire the same number of instructions.
  pcs[51]=start+430n;
  assert.throws(()=>calculation("sweep")(loop),/box test result/);
  pcs[51]=site;
  const next=sweep.before[5];
  sweep.before[5]=BigInt(sp);
  assert.throws(()=>calculation("sweep")(loop),/overlaps a spill/);
  sweep.before[5]=next;
  pcs[68]=start;
  assert.throws(()=>calculation("sweep")(loop),/traversal/);
  assert.throws(()=>calculation("sweep","unused"),/No native/);
});

test("projected triangle control checks the limit and three barycentric exits",()=>{
  // Independent inputs, with a unit right triangle in the xy plane.
  // The two helper calls and three absolute operands are relocated.
  const code=Buffer.alloc(4096),base=0x20000,site=start+0x800n,sp=base+104;
  for(const [at,dest] of [[0xa7,0x300],[0x23e,0x400]]) {
    code[at]=0xe8;
    code.writeInt32LE(dest-at-5,at+1);
  }
  for(const [at,opcode,offset] of [[0x320,0x0ddc,1104],[0x434,0x0dd8,1112],[0x278,0x1ddc,1120]]) {
    code.writeUInt16LE(opcode,at);
    code.writeUInt32LE(base+offset,at+2);
  }
  const part={map:new Map([[start,{index:0,rights:5,immutable:true}],
    [BigInt(base),{index:1,rights:3}]]),pages:[{initial:code},{}],pcs:[]};
  part.pcs[13]=start+21n;
  const before=new BigUint64Array(LOCK);
  before.set([base+1024,base+256,base+1088,base+256,sp,base+1040,base+640,0].map(BigInt));
  before[PC]=start;
  before[FCW]=0x7fn;
  before[FSW]=32n;
  before[FTW]=0xffffn;
  function sample(n,x,y) {
    const input=Buffer.alloc(4096),budget=BigInt(n);
    const limit=n===117?0.25:1;
    for(const [pos,value] of [[104,Number(site)],[108,base+1024],[112,base+1040],[120,base+1088],
      [160,base+1024],[164,2],[168,base+1088],[268,base+400],[276,base+512],[292,base+640],
      [532,1],[536,2]])input.writeUInt32LE(value,pos);
    for(const [pos,value] of [[412,1],[428,1],[520,1],[1024,x],[1028,y],[1032,1],
      [1048,-2],[1088,limit],[1112,16]])input.writeFloatLE(value,pos);
    input.writeDoubleLE(1/256,1104);
    input.writeDoubleLE(1,1120);
    const data=Buffer.from(input),frame=new BigUint64Array(FRAME_BYTES/8);
    frame.set(before);
    frame[6]+=32n;
    frame[7]=1n;
    frame[17]=frame[19]=1n; // CMP 0,-1
    frame[FSW]|=n===352?0n:256n;
    frame[68]=start+138n;
    frame[69]=BigInt(n===117?base+1088:n===340?sp+4:n===346?sp-52:base+1120);
    frame[70]=0x5d8n;
    frame[LOCK]=4096n;
    frame[LOCK_MASK]=255n*64n;
    // All surviving x87 values here are signed powers of two.
    const cells=n===117?[0.5,limit,1,1/256]:[x,x,n===352?x+y:n===346?y:x,1,Math.abs(y),x,x,y];
    for(const [i,v] of cells.entries()) {
      frame[86-2*i]=1n<<63n;
      frame[87-2*i]=BigInt(16383+Math.log2(Math.abs(v))+(v<0?32768:0));
    }
    for(const [pos,v] of [[36,base+256],[44,base+640],[48,base+1040]])data.writeUInt32LE(v,pos);
    if(n===117) {
      data.writeUInt32LE(Number(start)+0xac,20);
      data.writeUInt32LE(sp+8,24);
      data.writeFloatLE(1,28);
      data.writeFloatLE(1/256,32);
    } else {
      data.writeUInt32LE(Number(start)+0x243);
      data.writeUInt32LE(sp+4,4);
      data.writeUInt32LE(sp-52,8);
      for(const [pos,v] of [[12,1],[16,y],[20,x],[28,x],[32,y],[52,y],[56,x],[60,y],
        [68,x],[72,y],[84,1],[92,1]])data.writeFloatLE(v,pos);
    }
    return {entry:0,lengths:[n],budget,before,pages:[{initial:code},{initial:input}],
      expected:{retired:budget,frame,pages:[code,data]}};
  }
  const windows=[sample(117,0,0),sample(340,-1,1),sample(346,1,-1),sample(352,1,1)];
  const config={module,part,wide:false,head:start,site,windows,mode:"checked"};
  const [direct]=calculation("triangle")(config);
  for(const w of windows) {
    direct.reset(w);
    assert.equal(direct.run(w.budget),w.budget);
    assert.deepEqual(direct.frame,w.expected.frame);
    assert.deepEqual(direct.pages,w.expected.pages);
  }
  const rejected=(w,reason)=>assert.throws(()=>calculation("triangle")({...config,windows:[w]}),reason);
  const wrongOrder=sample(340,-1,1);
  wrongOrder.lengths=[117,340];
  wrongOrder.budget=457n;
  rejected(wrongOrder,/path length/);
  const alias=sample(117,0,0);
  alias.pages[1].initial.writeUInt32LE(sp-8,108);
  rejected(alias,/overlaps a spill/);
  const clean=sample(117,0,0);
  clean.before=before.slice();
  clean.before[FSW]=0n;
  rejected(clean,/sticky precision/);
  // An interior hit, a changed instruction and a double that does
  // not fit the single-precision proof cannot enter the comparison.
  assert.throws(()=>calculation("triangle")({...config,windows:[sample(352,0.25,0.25)]}),WebAssembly.RuntimeError);
  windows[0].pages[1].initial.writeDoubleLE(1/10,1104);
  assert.throws(()=>calculation("triangle")(config),WebAssembly.RuntimeError);
  code[0xa7]=0;
  assert.throws(()=>calculation("triangle")(config),/projection instruction/);
  assert.throws(()=>calculation("triangle","unused"),/No native/);
});

test("cycle timing never crosses external inputs or accepts stale results",()=>{
  const part={pcs:[1n,2n,1n,2n,1n,2n,1n,2n,1n],inputs:new Map([[2,[]],[7,[]]])};
  const {ranges,counts}=cycleRanges(part,{head:1n,site:2n},[2]);
  assert.deepEqual(ranges,[{entry:2,end:6,lengths:[2,2]}]);
  assert.deepEqual(counts,{2:4});
  const expected={retired:2n,frame:[1n],pages:[Buffer.alloc(1)]};
  const window={entry:0,budget:2n,lengths:[2],expected};
  const options={rounds:2,repeats:1,warmup:1};
  const row={name:"test",frame:[1n],pages:[Buffer.alloc(1)],reset(){},run:n=>n};
  let n=0;
  row.run=budget=>{ if (++n===3) row.pages[0][0]=1; return budget; };
  assert.throws(()=>compareCycles([row],[window],options),/page 0 differs/);
  row.pages[0][0]=0;
  row.run=budget=>budget;
  row.work=()=>++n;
  assert.throws(()=>compareCycles([row],[window],options),/during timing/);
});

function nestedCycle(body,labels,stride) {
  const {space,memory,frame,sample,capture,data}=setup("e8fb0f0000 83c6"+stride+" 41 39d1 72f3 cc",false);
  // The return address is also a normal binary32, so loading
  // through an alias tests overlap independently of exponent guards.
  const site=0x40000000n,base=0x300000n,head=site+4096n;
  space.map(site,65536n,5);
  space.map(head,69632n,5);
  frame[PC]=site;
  space.map(base,81920n,3);
  space.tagOffset=2048;
  const tags=new BigUint64Array(memory.buffer,2048,128);
  const slot=Number(((base>>12n)^(base>>18n))&63n);
  tags[slot]=base|3n;
  tags[64+slot]=81920n;
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  // The inner call consumes the argument just pushed. The outer
  // function overwrites its old return slot only after the inner RET.
  data.fill(0xcc,69632,73728);
  data.write(body,69632,"hex");
  data.write("8b442404d900c3",69632+64,"hex");
  frame[FCW]=0x7fn;
  frame[FSW]=32n;
  frame[2]=1000n;
  frame[4]=base+4088n;
  frame[6]=base+256n;
  const entries=[...[...labels,64].map(k=>({pc:head+BigInt(k),bodyId:1})),
    ...[0,5,13].map(k=>({pc:site+BigInt(k),bodyId:2}))]
    .map(e=>({...e,tier:"tier1",thread:1,calls:"10"}));
  const groups=loopEntries(entries,head,site+5n);
  return {space,frame,sample,capture,data,site,base,head,groups};
}

test("a PE32 x87 return in a split repair validates the stack and output buffer together",()=>{
  // Load two pointers from [ESP+4] and [ESP+8]. Use two stack scratch
  // words, write [ECX] before the final read from [EAX+8], then RET 8.
  const code=Buffer.alloc(128,0xcc);
  code.write("8b4424048b542408d900d80ad95c24fcd94424fcd84004d919"+
    "d94204d84808d95c24f8d94424f8d8400cd95904c20800",0,"hex");
  code.write("ebfe",64,"hex");
  const compiler=new Compiler(module);
  compiler.load(code,start,false);
  const image=compiler.compile([start,start+64n],66n,{
    tier:1,paged:true,relocate:true,deopt:false,shared:2,splitRepair:true,follow:false,
  });
  const lines=disassemble(image);
  const head=lines.findIndex(s=>s.startsWith("(func $f "));
  const first=lines.findIndex((s,i)=>i>head && s.startsWith("i64.atomic.rmw.cmpxchg"));
  const publish=lines.findIndex((s,i)=>i>first && s.startsWith("f32.store"));
  assert.ok(head>=0 && first>head && publish>first);
  for(const mode of ["exclusive","shared"]) {
    function check({out=0xb010n,race=false,missing=false,readonly=false,aliasSegment=false,alternate=false,expect=0}={}) {
      const map=new Map([[start,{rights:5,index:0,cache:0,immutable:true}]]);
      for(const [i,index] of [1,2,3,4,5,2,1].entries()) {
        if(missing && index===5)continue;
        map.set(0x8000n+4096n*BigInt(i),{rights:3,index,cache:7});
      }
      if(readonly)map.set(0xb000n,{rights:1,index:4,cache:1});
      const part={map,pages:Array.from({length:6},()=>({}))};
      const data=directMemory(module,part,false,mode);
      const {config,pages}=memoryFor(module,part,false,mode,false);
      const cpu=new ReferenceCpu(config);
      const {env,frame,scope,epoch}=data;
      code.copy(data.pages[0]);
      data.pages[1].writeUInt32LE(Number(start+64n),0x100);
      data.pages[1].writeUInt32LE(0x9020,0x104);
      data.pages[1].writeUInt32LE(0xa020,0x108);
      for(let i=0;i<4;i++)data.pages[2].writeFloatLE(i+1,32+4*i);
      data.pages[3].writeFloatLE(2,32);
      data.pages[3].writeFloatLE(3,36);
      frame[PC]=alternate?start+64n:start;
      frame[FCW]=0x7fn;
      frame[FSW]=0x20n;
      frame[FTW]=0xffffn;
      frame[4]=0x8100n;
      frame[1]=out;
      if(aliasSegment)frame[DATA_BASES+3]=16n;
      const before=frame.slice(0,LOCK);
      const initial=data.pages.map(p=>Buffer.from(p));
      cpu.frame.set(frame);
      initial.forEach((p,i)=>p.copy(pages[i]));
      if(readonly)env.page(out,1);
      const stripe=i=>{
        const a=data.pages[i].byteOffset;
        return 4096+(((a>>>6)^(a>>>14))&16320);
      };
      const body=lines.slice();
      body.splice(publish,0,"(global.set $fast (i32.const 1))");
      if(race) {
        // An external writer updates the input after the stack claim.
        // Undo both claims before any scalar store executes.
        const addr=data.pages[2].byteOffset+32;
        body.splice(first+1,0,"(f32.store (i64.const "+addr+") (f32.const 9))",
          "(drop (i64.atomic.rmw.add (i64.const "+stripe(2)+") (i64.const 2)))");
        pages[2].writeFloatLE(9,32);
      }
      body.splice(head,0,'(global $fast (export "fast") (mut i32) (i32.const 0))');
      const probed=new WebAssembly.Module(assemble(body.join("\n")));
      const {f,fast}=new WebAssembly.Instance(probed,{env}).exports;
      const budget=alternate?1n:15n;
      const run=()=>f(0n,start,epoch,0n,budget);
      const n=scope?scope(run):run();
      assert.equal(fast.value,expect);
      if(missing || readonly) {
        // The raw body returns to the beginning of the failing x87
        // expression. Check that prefix before letting the real CPU
        // resume the expression and report the fault at its store.
        assert.equal(n,readonly?5n:11n);
        assert.equal(frame[STOP],26n);
        assert.equal(cpu.run(n),n);
        assert.deepEqual(frame.slice(0,STOP),cpu.frame.slice(0,STOP));
        assert.deepEqual(data.pages,pages);
        const linked=memoryFor(module,part,false,mode,false);
        const jit=new PagedCpu(module,{...linked.config,tier:1,trace:true,pages:{
          promotions:false,hotPaths:false,
          observe(_bytes,_wide,_limit,offer) {
            offer({module:new WebAssembly.Module(image),tier:1,starts:[0,64],deopt:false,splitRepair:true});
            return {publish(){},close(){}};
          },
        }});
        jit.frame.set(before);
        initial.forEach((p,i)=>p.copy(linked.pages[i]));
        assert.equal(jit.run(budget),n+cpu.run(budget-n));
        assert.equal(jit.counters().retired,n);
        assert.equal(jit.counters().misses,1n);
        assert.equal(jit.frame[STOP],8n);
        assert.equal(jit.frame[FAULT],readonly?out:0xc000n);
        assert.deepEqual(jit.frame.slice(0,LOCK),cpu.frame.slice(0,LOCK));
        assert.deepEqual(linked.pages,pages);
      } else {
        assert.equal(n,cpu.run(budget));
        assert.deepEqual(frame.slice(0,LOCK),cpu.frame.slice(0,LOCK));
        assert.deepEqual(data.pages,pages);
      }
      const locks=new DataView(env.memory.buffer);
      for(const i of [1,2,3,4])assert.equal(locks.getBigUint64(stripe(i),true)&1n,0n);
    }
    check({expect:1});
    check({out:0xe040n,expect:1}); // Different ranges on the stack stripe.
    check({out:0xd028n}); // Physical alias of a later read via another guest page.
    check({out:0xbffcn});
    check({out:0xbffcn,missing:true});
    check({readonly:true});
    check({alternate:true});
    check({aliasSegment:true});
    if(mode==="shared")check({race:true});
  }
});

test("an automatic x87 window revalidates lifted loads and guards the first argument",()=>{
  // The first invocation reads [ESI]. Each return copies EBX to ESI
  // before the next invocation. The shorter arm sees a value above 1.
  const {space,frame,sample,capture,data,base,head,groups}=nestedCycle(
    "56e83a000000d95424fcd9e8ded9dfe0f6c4057a045e8bf3c3475e8bf3c3",[0,6,21,25],"00");
  const input=base+4096n;
  space.map(input,86016n,3);
  const tags=new BigUint64Array(data.buffer,2048,128);
  const slot=Number(((input>>12n)^(input>>18n))&63n);
  tags[slot]=input|1n;
  tags[64+slot]=86016n;
  frame[6]=frame[3]=input;
  data.writeFloatLE(2,86016);
  data.writeFloatLE(0.5,86020);
  const trips=60;
  assert.equal(capture(2+19*trips).retired,BigInt(2+19*trips));
  for(const mode of ["exclusive","shared"]) {
    const trial=benchCycles(module,sample,{groups,mode,lengths:[19,20],autoPasses:true,countPasses:true,
      compare:module,rounds:0,warmup:0,checkpoints:true,inspect({part,windows,other}){
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        const reader=part.map.get(input).index;
        const host=BigInt(direct.pages[reader].byteOffset);
        const stripe=addr=>config.lock+(((addr>>6n)^(addr>>14n))&config.lockMask);
        const writer=stripe(BigInt(direct.pages[part.map.get(base).index].byteOffset));
        const version=new BigUint64Array(env.memory.buffer,Number(writer),1);
        const lines=disassemble(other.wasm.tier2);
        const at=lines.indexOf("global.set $q");
        assert(at>0);
        const instantiate=()=>new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env}).exports;
        const normal=instantiate();
        function reset(){
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((p,i)=>p.set(w.pages[i].initial));
        }
        function run(body,n){
          const call=()=>body.f(0n,head,epoch,0n,n);
          return direct.scope?direct.scope(call):call();
        }
        reset();
        assert.equal(run(normal,w.budget),w.budget);
        reset();
        const before=version[0],q=normal.q.value;
        assert.equal(run(normal,w.budget),w.budget);
        assert.equal(normal.q.value-q,BigInt(trips));
        assert.equal(version[0]-before,mode==="shared"?4n:0n);
        reset();
        ref.frame[6]=direct.frame[6]=input+4n;
        const first=normal.q.value;
        assert.equal(run(normal,39n),39n);
        assert.equal(normal.q.value-first,1n);
        assert.equal(ref.run(39n),39n);
        assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
        assert.deepEqual(direct.pages,pages);
        if(mode!=="shared")return;
        assert.notEqual(stripe(host),writer);
        // Change the read stripe after a committed trip. Its cached
        // operand must fail validation before the next stack write.
        lines.splice(at+1,0,"(if (i64.eq (global.get $q) (i64.const 1)) (then",
          "(i32.store (i64.const "+host+") (i32.const 0x3f000000))",
          "(drop (i64.atomic.rmw.add (i64.const "+stripe(host)+") (i64.const 2)))))");
        const changed=instantiate();
        reset();
        assert.equal(run(changed,39n),39n);
        assert.equal(changed.q.value,1n);
        assert.equal(version[0]&1n,0n);
        assert.equal(ref.run(19n),19n);
        pages[reader].writeFloatLE(0.5,0);
        assert.equal(ref.run(20n),20n);
        assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
        assert.deepEqual(direct.pages,pages);
      }});
    assert.equal(trial.candidate.tier2.selection.applied,"feasible");
    assert.equal(trial.cuts,19*trips);
  }
});

test("a batched x87 loop carries stack pointers and validates every touched page",()=>{
  // [ESP+4] follows a list on every return. In addition to the
  // fixed load through EBX, the slower arm dereferences EBP. The
  // fifth float lies on a new page, so the shared reader must
  // retain the old stamp until the group commits.
  const {space,frame,sample,capture,data,base,head,groups}=nestedCycle(
    "8b7424048b0356e834000000d95424fcd9e8ded9dfe0f6c4057a095e8b760489742404c38b450085c078255e8b760489742404c3",
    [0,12,27,36,43,80],"00");
  // A negative dword through EBP adds a third, expensive return.
  data.write("47".repeat(28)+"5e8b760489742404c3",69632+80,"hex");
  const input=base+4096n;
  const tags=new BigUint64Array(data.buffer,2048,128);
  for(let i=0;i<3;++i){
    const va=input+4096n*BigInt(i);
    const host=86016n+4096n*BigInt(i);
    space.map(va,host,3);
    const slot=Number(((va>>12n)^(va>>18n))&63n);
    tags[slot]=va|1n;
    tags[64+slot]=host;
  }
  frame[3]=base+256n;
  frame[5]=input+8192n;
  const trips=16;
  data.writeUInt32LE(Number(input)+4064,81920+4088);
  for(let i=0;i<trips;++i) {
    data.writeFloatLE(i&1?2:0.5,86016+4064+8*i);
    data.writeUInt32LE(i+1===trips?0:Number(input)+4064+8*(i+1),86016+4068+8*i);
  }
  const budget=trips*47/2;
  assert.equal(capture(2+budget).retired,BigInt(2+budget));
  for(const mode of ["exclusive","shared"]) {
    const trial=benchCycles(module,sample,{groups,mode,lengths:[22,25,53],autoPasses:true,countPasses:true,
      compare:module,rounds:0,warmup:0,checkpoints:true,inspect({part,windows,other}){
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        const reader=part.map.get(input).index;
        const stripe=addr=>config.lock+(((addr>>6n)^(addr>>14n))&config.lockMask);
        const writer=stripe(BigInt(direct.pages[part.map.get(base).index].byteOffset));
        const version=new BigUint64Array(env.memory.buffer,Number(writer),1);
        const lines=disassemble(other.wasm.tier2);
        const at=lines.indexOf("global.set $s");
        const instantiate=()=>new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env}).exports;
        const normal=instantiate();
        function reset(){
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((p,i)=>p.set(w.pages[i].initial));
        }
        function run(body,n){
          const call=()=>body.f(0n,head,epoch,0n,n);
          return direct.scope?direct.scope(call):call();
        }
        reset();
        assert.equal(run(normal,w.budget),w.budget);
        reset();
        const before=version[0],q=normal.q.value;
        assert.equal(run(normal,w.budget),w.budget);
        assert.equal(normal.q.value-q,BigInt(trips));
        assert.equal(version[0]-before,mode==="shared"?2n:0n);
        // Tag completions of the independent bounded entry. Keep the
        // cursor on a single page and enter the long arm only after
        // four successful short trips. A miss must replay the whole
        // budget with the original frame, memory and counters.
        const end=lines.lastIndexOf("global.set $q");
        assert(end>lines.indexOf("global.set $q"));
        lines.splice(end+1,0,"(global.set $q (i64.add (global.get $q) (i64.const 1000)))");
        const tagged=instantiate();
        lines.splice(end+1,1);
        for(const long of [false,true]) {
          reset();
          for(const arr of [direct.pages,pages]) {
            arr[part.map.get(base).index].writeUInt32LE(Number(input)+3904,4088);
            for(let i=0;i<trips;++i) {
              arr[reader].writeFloatLE(i<4||(i&1)?2:0.5,3904+8*i);
              arr[reader].writeUInt32LE(Number(input)+3904+8*(i+1),3908+8*i);
            }
            arr[part.map.get(input+8192n).index].writeInt32LE(long?-1:0,0);
          }
          const amount=BigInt(22*trips+6*(long?31:3));
          const q0=tagged.q.value,r0=tagged.r.value;
          assert.equal(run(tagged,amount),amount);
          assert.equal(tagged.q.value-q0,long?16n:1016n);
          assert.equal(tagged.r.value-r0,16n);
          assert.equal(ref.run(amount),amount);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
        }
        // Alternate pages on every link. The second displacement
        // must finish a shared group before overwriting its saved stamp.
        reset();
        for(const arr of [direct.pages,pages]) {
          arr[part.map.get(base).index].writeUInt32LE(Number(input),4088);
          arr[reader].writeFloatLE(0.5,0);
          arr[reader].writeUInt32LE(Number(input)+4096,4);
          const second=part.map.get(input+4096n).index;
          arr[second].writeFloatLE(2,0);
          arr[second].writeUInt32LE(Number(input),4);
        }
        const start=version[0],prior=normal.q.value;
        assert.equal(run(normal,w.budget),w.budget);
        assert.equal(normal.q.value-prior,BigInt(trips));
        assert.equal(version[0]-start,mode==="shared"?16n:0n);
        assert.equal(ref.run(w.budget),w.budget);
        assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
        assert.deepEqual(direct.pages,pages);
        if(mode!=="shared")return;
        assert(at>0);
        // The final arm doesn't use EBP. Changing either an input
        // from the first page or that optional operand still invalidates
        // all sixteen pending iterations, even after the page turn.
        for(const optional of [false,true]) {
          const index=optional?part.map.get(input+8192n).index:reader;
          const offset=optional?0:4072,word=optional?-1:0x3f000000;
          const page=BigInt(direct.pages[index].byteOffset);
          assert.notEqual(stripe(page),writer);
          lines.splice(at+1,0,"(if (i64.eq (global.get $s) (i64.const 16)) (then",
            "(i32.store (i64.const "+(page+BigInt(offset))+") (i32.const "+word+"))",
            "(drop (i64.atomic.rmw.add (i64.const "+stripe(page)+") (i64.const 2)))))");
          const changed=instantiate();
          lines.splice(at+1,3);
          reset();
          const amount=w.budget+(optional?8n*28n:3n);
          assert.equal(run(changed,amount),amount);
          assert.equal(changed.s.value-changed.q.value,16n);
          assert.equal(changed.q.value,15n);
          assert.equal(version[0]&1n,0n);
          pages[index].writeInt32LE(word,offset);
          assert.equal(ref.run(amount),amount);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
        }
      }});
    assert.equal(trial.candidate.tier2.selection.applied,"feasible");
    assert.equal(trial.cuts,budget);
  }
});

for (const fpFunctions of ["count-spine","count-fork","count-comparisons"])
test("call loop inlining commits the predicted trip and rechecks the real RET / "+fpFunctions,()=>{
  const {frame,sample,capture,data,site,base,head,groups}=nestedCycle(
    "56e83a000000d95424fcd9e8ded9dfe0f6c4057a025ec3475ec3",[0,6,21,23],"04");
  for(let i=0;i<24;++i)
    data.writeFloatLE(i===3?0.5:i===7?2**-33:2,81920+256+i*4);
  assert.equal(capture(435).retired,435n);
  assert.equal(frame[PC],head);
  assert.equal(frame[7],2n);
  for(const mode of ["exclusive","shared"]) {
    let saved;
    const trial=benchCycles(module,sample,{groups,lengths:[18,19],mode,rounds:0,warmup:0,
      compare:module,fpFunctions,checkpoints:true,
      save:wasm=>{if(wasm.candidateTier2) saved=wasm.candidateTier2;},
      inspect({part,windows}) {
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(saved),{env}).exports;
        for(let i=0;i<2;++i) {
          direct.reset(w);
          assert.equal(f(0n,head,epoch,0n,w.budget),w.budget);
        }
        assert(q.value>0n,mode);
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        const stack=part.map.get(base).index;
        function checkExit(change,budget,n,pc,reason) {
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((page,i)=>page.set(w.pages[i].initial));
          for(const target of [direct,{frame:ref.frame,pages}]) {
            if(change==="ret") target.pages[stack].writeUInt32LE(0x123456,4084);
            if(change==="end") target.frame[2]=1n;
            if(change==="alias") {
              // An argument points at the just-pushed inner return.
              target.frame[6]=base+4076n;
              target.pages[stack].writeFloatLE(0.5,4076);
            }
          }
          const before=q.value;
          assert.equal(f(0n,head,change==="epoch"?epoch+1n:epoch,0n,budget),n,change);
          assert.equal(q.value,before,change);
          assert.equal(direct.frame[STOP],reason,change);
          assert.equal(direct.frame[PC],pc,change);
          direct.frame[STOP]=0n;
          assert.equal(ref.run(n),n);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK),change);
          assert.deepEqual(direct.pages,pages,change);
        }
        checkExit("ret",18n,13n,0x123456n,1n);
        checkExit("epoch",18n,13n,site+5n,9n);
        checkExit("end",18n,17n,site+13n,1n);
        checkExit("alias",18n,18n,head,0n);
        if (fpFunctions==="count-comparisons") {
          // A comparison-only input has to survive its stack copy,
          // the branch and the image of the popped x87 cell.
          for (const bits of [0x00800000,0x80800000,0x7f7fffff,0xff7fffff,0,0x80000000,
              1,0x007fffff,0x7f800000,0xff800000,0x7fc00123,0x7f800001]) {
            const exponent=bits>>>23&255;
            const supported=exponent>0 && exponent<255 || !(bits&0x7fffffff);
            const n=bits>0x3f800000 && bits<0x7f800000 ? 18n : 19n;
            direct.reset(w);
            ref.frame.set(w.before);
            pages.forEach((page,i)=>page.set(w.pages[i].initial));
            for(const group of [direct.pages,pages]) group[stack].writeUInt32LE(bits,256);
            const before=q.value,done=f(0n,head,epoch,0n,n);
            assert.equal(q.value-before,supported?1n:0n,bits.toString(16));
            if(supported) assert.equal(done,n);
            assert(done>0n && done<=n);
            assert.equal(ref.run(done),done);
            if (supported) {
              assert.equal(direct.frame[STOP],0n);
              assert.equal(direct.frame[PC],head);
            }
            // The reference has no Tier 2 exit metadata. Compare
            // the whole architectural frame including vacated cells.
            direct.frame[STOP]=direct.frame[FAULT]=0n;
            assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK),bits.toString(16));
            assert.deepEqual(direct.pages,pages);
          }
        }
      }});
    assert.equal(trial.candidate.tier2.floatLeaves,1);
    const branched=fpFunctions!=="count-spine";
    assert.equal(trial.candidate.tier2.leafExits,branched?2:1);
    assert.equal(trial.candidate.tier2.leafChecks,1);
    assert.equal(trial.cuts,trial.instructions);
    assert.equal(trial.timings.find(r=>r.mode==="candidateTier2").trips.warm,trial.trips-(fpFunctions==="count-comparisons"?0:branched?1:2));
    assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
    assert.deepEqual(trial.candidate.tier1.map(x=>x.sha256),trial.tier1.map(x=>x.sha256));
  }
});

test("call loop inlining distinguishes different returns from the same nested function",()=>{
  // Each miss makes two extra calls to the same function with
  // different return addresses. They must retire separately.
  const {frame,sample,capture,data,head,groups}=nestedCycle(
    "56e83a000000d95424fcd9e8ded9dfe0f6c4057a025ec3"+
    "e834000000ddd8e82d000000ddd8475ec3",[0,6,21,23,28,35,80],"04");
  data.write("8b442404d900c3",69632+80,"hex");
  for(let i=0;i<16;++i) data.writeFloatLE(i%2?0.5:2,81920+256+i*4);
  const steps=1+8*(18+29);
  assert.equal(capture(steps).retired,BigInt(steps));
  assert.equal(frame[PC],head);
  assert.equal(frame[7],8n);
  for(const mode of ["exclusive","shared"]) {
    const trial=benchCycles(module,sample,{groups,lengths:[18,29],mode,rounds:0,warmup:0,
      compare:module,fpFunctions:"count-complete",inlineBaseline:"deferred",checkpoints:true});
    assert.equal(trial.tier2.leafExits,1);
    assert.equal(trial.candidate.tier2.leafExits,2);
    assert.equal(trial.cuts,trial.instructions);
    // The last CALL lands just beyond the recorded PC sequence.
    assert.equal(trial.trips,15);
    assert.equal(trial.timings.find(v=>v.mode==="candidateTier2").trips.warm,trial.trips);
    assert(trial.audit.every(a=>!a.repairs && !a.misses && a.jit===trial.instructions));
  }
});

// The same code instance sees a remap, an alternate register input,
// a revoked permission and an external change just before commit.
// The recorded stack and the two object fields begin on one page.
function checkX87Bounds(code,labels,stride,values,probes,priorHits) {
  const {sample,capture,data,base,head,groups,frame}=nestedCycle(
    "56e83a000000"+code+"d95424fcd9e8ded9dfe0f6c4057a025ec3475ec3",
    labels,stride);
  let steps=1;
  for(let i=0;i<24;++i) {
    const row=values[i%values.length],at=81920+256+i*row.length*4;
    row.forEach((v,j)=>data.writeFloatLE(v,at+j*4));
    const result=row.length===1 ? row[0]**2 : Math.abs(row[0])/row[1];
    steps+=result<1?21:20;
  }
  // Include the next header in the log to close all 24 trips.
  assert.equal(capture(steps+1).retired,BigInt(steps+1));
  assert.equal(frame[PC],head+1n);
  for (const mode of ["exclusive","shared"]) for(const fpFunctions of ["count-feasible","count-ranges"]) {
    let saved;
    const trial=benchCycles(module,sample,{groups,lengths:[20,21],mode,rounds:0,warmup:0,
      compare:module,fpFunctions,checkpoints:true,
      save:files=>{if(files.candidateTier2) saved=files.candidateTier2;},
      inspect({part,windows}) {
        if(fpFunctions!=="count-ranges")return;
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const run=new WebAssembly.Instance(new WebAssembly.Module(saved),{env:direct.env}).exports;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config),slot=part.map.get(base).index;
        const resume=memoryFor(module,part,false,mode,false);
        const cpu=new PagedCpu(module,{...resume.config,tier:0});
        // Populate translation entries before checking the arithmetic guard.
        direct.reset(w);
        assert.equal(run.f(0n,head,direct.epoch,0n,w.budget),w.budget);
        for(const [bits,miss] of probes) {
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((p,i)=>p.set(w.pages[i].initial));
          for(const page of [direct.pages[slot],pages[slot]])
            bits.forEach((v,j)=>page.writeUInt32LE(v,256+j*4));
          const ok=run.q.value,input=run[5].value,guard=run[6].value;
          const done=run.f(0n,head,direct.epoch,0n,21n);
          const label=mode+" "+bits.map(x=>x.toString(16)).join("/");
          assert.equal(run.q.value-ok,BigInt(!miss),label);
          assert.equal(run[5].value-input,BigInt(miss==="input"),label);
          assert.equal(run[6].value-guard,BigInt(miss==="result"),label);
          assert(done>0n && done<=21n);
          assert.equal(ref.run(done),done);
          direct.frame[STOP]=direct.frame[FAULT]=0n;
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
          // Continue through another push, compare and pop. A rejected
          // exponent must leave the original 80-bit path usable.
          cpu.frame.set(direct.frame.slice(0,LOCK));
          resume.pages.forEach((page,i)=>page.set(direct.pages[i]));
          assert.equal(ref.run(45n-done),45n-done);
          assert.equal(cpu.run(45n-done),45n-done);
          assert.deepEqual(cpu.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(resume.pages,pages);
        }
      }});
    assert.equal(trial.cuts,trial.instructions);
    assert.equal(trial.trips,24);
    const hits=trial.timings.find(t=>t.mode==="candidateTier2").trips.warm;
    assert.equal(hits,fpFunctions==="count-ranges"?trial.trips:priorHits);
  }
}

test("x87 input bounds cover a signed square and reject unproved products before the first store",()=>{
  // FCHS / FMUL ST,ST. A product of two inputs with unit -63 has unit
  // -126. The same SSA value occupies both slots, so the tighter top wins.
  checkX87Bounds("d9e0d8c8",[0,6,25,27],"04",
    [2,2**-40,-(2**-33),2**25,-(2**63),-0,0,-2].map(v=>[v]),[
      [[0x2b800000]],[[0xdf000000]],
      ...[0x2b7fffff,0x5f000001,0x17800000,0x5f800000,1,0x007fffff,
        0x7f800000,0x7fc01234,0x7f800001].map(bits=>[[bits],"input"]),
    ],12);
});

test("x87 input bounds permit a checked division only with an exact zero or a safe normal result",()=>{
  // FABS / FDIV [ESI+4]. The result check stays in place as the
  // input test expands. Rounding to zero and overflow need x87.
  checkX87Bounds("d9e1d87604",[0,6,26,28],"08",
    [[-(2**-100),2**-99],[2**100,2**99]],[
      [[0x00800000,0x00800000]],[[0xff7fffff,0x7f7fffff]],[[0x80000000,0x00800000]],
      [[0x00800000,0x7f7fffff],"result"],[[0x7f7fffff,0x00800000],"result"],
      [[0x00800000,0x3f800000],"result"],[[0x00800001,0x3f800000]],
      [[0x3f800000,0],"result"],[[0,0],"result"],
      // The quotient guard can reject a bad input first. Isolate the
      // input checks with a normal quotient and an exact zero.
      [[1,0x00800000],"input"],[[0,0x7f800000],"input"],
      [[1,0x3f800000],"result"],[[0x3f800000,0x7f800000],"result"],
    ],0);
});

for (const fpFunctions of ["count-pinned","count-fields"])
test("an x87 operand can share its page and address root with an earlier input / "+fpFunctions,()=>{
  // The long arm's divisor is [esi+4], on the same base as the
  // comparison in the common prefix. Short returns never load it.
  const {frame,sample,capture,data,base,head,groups}=nestedCycle(
    "56e83a000000d9e8d8d1dfe0f6c4057a06ddd8ddd85ec3"+
    "ddd8d9eed8d1dfe0f6c4057a07ddd8ddd8475ec3"+
    "ddd8d87604d80ed80ed80ed80ed95c24fc455ec3",[0,6,17,23,36,43],"08");
  for(let i=0;i<12;i++) {
    const p=81920+256+8*i;
    data.writeFloatLE([2,0.5,-0.25][i%3],p);
    if(i%3===2) data.writeFloatLE(3,p+4);
    else data.writeUInt32LE(i%3 ? 0x7f800001 : 1,p+4);
  }
  const steps=1+4*(19+26+31);
  assert.equal(capture(steps).retired,BigInt(steps));
  assert.equal(frame[PC],head);
  sample.parts[0].mappings.find(([v])=>v===base.toString(16))[3]=7;
  for (const mode of ["exclusive","shared"]) {
    let saved;
    const trial=benchCycles(module,sample,{groups,lengths:[19,26,31],mode,rounds:0,warmup:0,
      compare:module,fpFunctions,checkpoints:true,
      save:wasm=>{if(wasm.candidateTier2) saved=wasm.candidateTier2;},
      inspect(context) {
        const {part,windows}=context,w=windows[0];
        const direct=directMemory(module,part,false,mode);
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config),slot=part.map.get(base).index;
        const out=new WebAssembly.Instance(new WebAssembly.Module(saved),{env:direct.env}).exports;
        for (const bits of [1,0x7fc01234,0x7f800001,0x7f800000,0x4c000000]) {
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((page,i)=>page.set(w.pages[i].initial));
          for(const p of [direct.pages[slot],pages[slot]]) {
            p.writeFloatLE(-1,256);
            p.writeUInt32LE(bits,260);
          }
          const before=out.q.value,bad=out[5].value;
          const done=out.f(0n,head,direct.epoch,0n,31n);
          assert.equal(out.q.value,before);
          assert.equal(out[5].value,bad+1n);
          assert(done>0n && done<=31n);
          assert.equal(ref.run(done),done);
          direct.frame[STOP]=direct.frame[FAULT]=0n;
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,pages);
        }
      }});
    assert.equal(trial.cuts,trial.instructions);
    const ok=trial.timings.find(t=>t.mode==="candidateTier2").trips.warm;
    if(fpFunctions==="count-fields") assert.equal(ok,trial.trips);
    else assert(ok<trial.trips);
  }
});

// The denominator is on neither the stack nor the first input's
// physical page. Run the same body with separate and colliding stripes.
function verifyReadStripes({part,w,head,base,saved}) {
  const x=base+8192n,y=x+4096n,n=part.pages.length;
  const model={...part,pages:[...part.pages,{},{}],map:new Map(part.map)
    .set(x,{index:n,rights:1,cache:1}).set(y,{index:n+1,rights:1,cache:1})};
  const {config,pages}=memoryFor(module,model,false,"shared",false);
  const ref=new ReferenceCpu(config),direct=directMemory(module,model,false,"shared");
  const zero={initial:Buffer.alloc(4096)};
  const snapshot={...w,pages:[...w.pages,zero,zero]};
  const xHost=BigInt(direct.pages[n].byteOffset),yHost=BigInt(direct.pages[n+1].byteOffset);
  for (const mask of [config.lockMask,0n]) {
    const stripe=h=>config.lock+(((h>>6n)^(h>>14n))&mask);
    assert.equal(stripe(xHost)===stripe(yHost),mask===0n);
    for(const changed of [false,true]) {
      direct.reset(snapshot);
      direct.frame[LOCK_MASK]=mask;
      ref.frame.set(w.before);
      pages.forEach((page,i)=>page.set(snapshot.pages[i].initial));
      for(const f of [direct.frame,ref.frame]) {
        f[6]=x+256n;
        f[3]=y+256n;
      }
      for(const p of [pages,direct.pages]) {
        p[n].writeFloatLE(-1,256);
        p[n+1].writeFloatLE(changed && p===direct.pages?2:4,260);
      }
      let wasm=saved;
      if(changed) {
        // Invalidate only the last input between loads and the claim.
        const lines=disassemble(saved),at=lines.indexOf("i64.atomic.rmw.cmpxchg");
        assert(at>0);
        lines.splice(at,0,"(i32.store (i64.const "+(yHost+260n)+") (i32.const 0x40800000))",
          "(drop (i64.atomic.rmw.add (i64.const "+stripe(yHost)+") (i64.const 2)))");
        wasm=assemble(lines.join("\n"));
      }
      const {f,q,s}=new WebAssembly.Instance(new WebAssembly.Module(wasm),{env:direct.env}).exports;
      // Reuse a warm mapping tag, never a previous data generation.
      assert.equal(direct.space.page(x,1),xHost);
      assert.equal(direct.space.page(y,1),yHost);
      assert.equal(f(0n,head,direct.epoch,0n,31n),31n);
      assert.equal(s.value,1n);
      assert.equal(q.value,changed?0n:1n);
      assert.equal(ref.run(31n),31n);
      assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
      assert.deepEqual(direct.pages,pages);
    }
  }
  // The read-only operand first appears on the second arm. A warm
  // permission tag can be checked without a page service, even while
  // a previous trip owns an unrelated stack stripe. A change after
  // the read must invalidate this trip, never the preceding one.
  const stripe=h=>config.lock+(((h>>6n)^(h>>14n))&config.lockMask);
  const stack=stripe(BigInt(direct.pages[part.map.get(base).index].byteOffset));
  assert.notEqual(stack,stripe(yHost));
  for(const changed of [false,true]) {
    direct.reset(snapshot);
    direct.frame[LOCK_MASK]=config.lockMask;
    ref.frame.set(w.before);
    pages.forEach((page,i)=>page.set(snapshot.pages[i].initial));
    for(const f of [direct.frame,ref.frame]) {
      f[6]=x+256n;
      f[3]=y+256n;
    }
    for(const p of [pages,direct.pages]) {
      p[n].writeFloatLE(2,256);
      p[n].writeFloatLE(-1,264);
      p[n+1].writeFloatLE(changed && p===direct.pages?2:4,260);
    }
    let wasm=saved;
    if(changed) {
      const lines=disassemble(saved),at=lines.indexOf("global.set $s");
      assert(at>0);
      lines.splice(at+1,0,"(if (i64.eq (global.get $s) (i64.const 2)) (then",
        "(i32.store (i64.const "+(yHost+260n)+") (i32.const 0x40800000))",
        "(drop (i64.atomic.rmw.add (i64.const "+stripe(yHost)+") (i64.const 2)))))");
      wasm=assemble(lines.join("\n"));
    }
    const {f,q,s}=new WebAssembly.Instance(new WebAssembly.Module(wasm),{env:direct.env}).exports;
    assert.equal(direct.space.page(x,1),xHost);
    assert.equal(direct.space.page(y,1),yHost);
    assert.equal(f(0n,head,direct.epoch,0n,50n),50n);
    assert.equal(s.value,2n);
    assert.equal(q.value,changed?1n:2n);
    assert.equal(new BigUint64Array(direct.env.memory.buffer,Number(stack),1)[0]&1n,0n);
    assert.equal(ref.run(50n),50n);
    assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
    assert.deepEqual(direct.pages,pages);
  }
}

// A private test module samples the writer immediately after each
// commit. No host call is needed while holding the stripe.
function verifyStackWindow({part,w,base,head,saved}) {
  const direct=directMemory(module,part,false,"shared");
  const {frame,env,epoch}=direct;
  const {config,pages}=memoryFor(module,part,false,"shared",false);
  const ref=new ReferenceCpu(config);
  const stack=part.map.get(base).index;
  const host=BigInt(direct.pages[stack].byteOffset);
  const stripe=config.lock+(((host>>6n)^(host>>14n))&config.lockMask);
  const version=new BigUint64Array(env.memory.buffer,Number(stripe),1);
  const code=new BigUint64Array(env.memory.buffer,Number(env.epochAddress),1);
  const logs=new BigUint64Array(env.memory.buffer,24576,128);
  function run(n,change) {
    direct.reset(w);
    ref.frame.set(w.before);
    pages.forEach((p,i)=>p.set(w.pages[i].initial));
    for (const set of [direct.pages,pages]) {
      for(let i=0;i<128;i++) set[stack].writeFloatLE(2,256+i*8);
      if(change==="budget") set[stack].writeFloatLE(-1,264);
    }
    code[0]=epoch;
    logs.fill(0n);
    const original=version[0];
    assert.equal(original&1n,0n);
    const lines=disassemble(saved),at=lines.indexOf("global.set $q");
    assert(at>0);
    lines.splice(at+1,0,
      "(i64.store (i64.add (i64.const 24568) (i64.shl (global.get $q) (i64.const 3))) "+
      "(i64.atomic.load (i64.const "+stripe+")))");
    if(change==="epoch") lines.splice(at+2,0,
      "(i64.atomic.store (i64.const "+env.epochAddress+") (i64.const "+(epoch+1n)+"))");
    const {f,q}=new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env}).exports;
    const done=f(0n,head,epoch,0n,n);
    assert.equal(logs[0],original+1n);
    assert.equal(version[0]&1n,0n);
    if(change) {
      // The second arm exceeds the remaining fuel, or the code epoch
      // changed just as the first one committed. Never lose that prefix.
      assert.equal(q.value,1n);
      if(change==="epoch") {
        assert.equal(done,19n);
        assert.equal(frame[STOP],9n);
        assert.equal(version[0],original+2n);
      } else {
        assert(done>=19n && done<50n);
      }
      frame[STOP]=frame[FAULT]=0n;
    } else {
      assert.equal(done,n);
      assert.equal(q.value,128n);
      // The longest arm costs 31. After 53 short trips (1,007
      // instructions) the next arm could exceed 1,024.
      for (let i=0;i<128;i++) {
        const expected=2n*BigInt(Math.floor((i+1)/53))+BigInt((i+1)%53!==0);
        assert.equal(logs[i]-original,expected,"trip "+(i+1));
      }
      assert.equal(version[0],original+6n);
    }
    assert.equal(ref.run(done),done);
    assert.deepEqual(frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
    assert.deepEqual(direct.pages,pages);
  }
  run(128n*19n);
  run(38n,"epoch");
  run(49n,"budget");
}

function verifySecondRead({part,w,head,base,saved,original,shifted,cached,resident}) {
  const va=base+8192n, extra=part.pages.length;
  const model={...part,pages:[...part.pages,{}],
    map:new Map(part.map).set(va,{index:extra,rights:1,cache:1})};
  const stack=part.map.get(base).index;
  const snapshot={...w,pages:[...w.pages,w.pages[stack]]};
  const actual=directMemory(module,model,false,"shared");
  const {space,env}=actual;
  const control=memoryFor(module,model,false,"shared",false);
  const ref=new ReferenceCpu(control.config);
  const probe=env.probe;
  const tags=[];
  const instantiate=bytes=>new WebAssembly.Instance(new WebAssembly.Module(bytes),
    {env:{...env,probe:(frame,key)=>{tags.push(key);return probe(frame,key);}}}).exports;
  const optimized=instantiate(saved),slow=instantiate(original);
  const physical=i=>BigInt(actual.pages[i].byteOffset);

  function bind(s,index,rights) {
    // The page service invalidates translations *between* calls.
    // Mapping lifetime and data generation have independent checks.
    new BigUint64Array(s.memory.buffer,s.tagOffset,192).fill(0n);
    s.map(va,physical(index),rights);
    if (resident) {
      // Only ordinary resident RW pages appear in this index.
      const low=new Uint32Array(s.memory.buffer,Number(s.lowPages()),1<<20);
      low[Number(va>>12n)]=rights===3?Number(physical(index)>>12n):0;
    }
    new BigUint64Array(s.memory.buffer,Number(s.epochAddress),1)[0]=s.epoch();
    assert.equal(s.page(base,2),physical(stack));
    if(rights&1) assert.equal(s.page(va,1),physical(index));
    else assert.equal(s.page(va,1),-1n);
    if (resident && rights===3)
      new BigUint64Array(s.memory.buffer,s.tagOffset,192).fill(0n);
  }
  function run(body,index,y,{changed=false,offset=256,other=false,rights=1}={}) {
    actual.reset(snapshot);
    ref.frame.set(w.before);
    control.pages.forEach((p,i)=>p.set(snapshot.pages[i].initial));
    for(const s of [space,control.config.space]) bind(s,index,rights);
    for(const f of [actual.frame,ref.frame]) {
      f[6]=va+BigInt(offset);
      f[3]=other?base+128n:f[6];
    }
    for(const pages of [actual.pages,control.pages]) {
      pages[index].writeFloatLE(-1,offset);
      if(offset<4092)pages[index].writeFloatLE(changed&&pages===actual.pages?2:y,offset+4);
      pages[stack].writeFloatLE(3,132);
    }
    const before=body.q?.value,ready=body.s?.value;
    tags.length=0;
    const done=body.f(0n,head,space.epoch(),0n,31n);
    const commits=before===undefined ? 0n : body.q.value-before;
    if(!(rights&1) || offset===4092) {
      assert.equal(commits,0n);
      assert(done>0n && done<31n);
      assert.notEqual(actual.frame[STOP],0n);
      return [done,actual.frame.slice(0,LOCK),actual.pages.map(p=>Buffer.from(p))];
    }
    assert.equal(done,31n);
    assert.equal(commits,changed?0n:1n);
    assert.equal(body.s.value-ready,1n);
    if(!changed) {
      // A different object takes the checked probe on its own page.
      assert.equal(tags.length,resident?(rights===3?0:1):other?3:2);
      assert.equal(tags.filter(t=>t===(va|1n)).length,rights===3?0:1);
    }
    assert.equal(ref.run(done),done);
    assert.deepEqual(actual.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
    assert.deepEqual(actual.pages,control.pages);
    return actual.pages[stack].toString("hex",4056,4096);
  }

  const first=run(optimized,extra,2);
  assert.notEqual(run(optimized,stack,4),first);
  if (resident) {
    assert.equal(run(optimized,extra,2,{rights:3}),first);
    assert.notEqual(run(optimized,stack,4,{rights:3}),first);
    // Revocation removes the entry. A previous translation of this
    // virtual address must not satisfy a read on the next invocation.
    assert.deepEqual(run(optimized,extra,2,{rights:2}),run(slow,extra,2,{rights:2}));
  }
  run(optimized,extra,2,{other:true});
  for(const option of [{offset:4092},{rights:2}])
    assert.deepEqual(run(optimized,extra,2,option),run(slow,extra,2,option));

  // Force a writer between the speculative reads and the first
  // compare-exchange. All earlier reads must be rolled back, including
  // the read that borrowed the page. Only the precise path may commit.
  const lines=disassemble(saved);
  const point=lines.findIndex(line=>line==="i64.atomic.rmw.cmpxchg");
  assert(point>0);
  if(shifted)assert(lines.slice(0,point).some(line=>line.startsWith("i64.load32_u offset=4 ")));
  const host=physical(extra),word=actual.frame[LOCK]+(((host>>6n)^(host>>14n))&actual.frame[LOCK_MASK]);
  lines.splice(point,0,"(i32.store (i64.const "+(host+260n)+") (i32.const 0x40800000))",
    "(drop (i64.atomic.rmw.add (i64.const "+word+") (i64.const 2)))");
  run(instantiate(assemble(lines.join("\n"))),extra,4,{changed:true,rights:resident?3:1});
  if (!cached) return;

  // Change the next input after the first publication. The mapping
  // and stripe stay live, the sampled generation and payload do not.
  const update=disassemble(saved);
  const commit=update.indexOf("global.set $q");
  assert(commit>0);
  update.splice(commit+1,0,"(if (i64.eq (global.get $q) (i64.const 1)) (then",
    "(i32.store (i64.const "+(host+264n)+") (i32.const 0x3f000000))",
    "(drop (i64.atomic.rmw.add (i64.const "+word+") (i64.const 2)))))");
  const live=instantiate(assemble(update.join("\n")));
  function two(body,edge) {
    actual.reset(snapshot);
    ref.frame.set(w.before);
    control.pages.forEach((p,i)=>p.set(snapshot.pages[i].initial));
    for (const s of [space,control.config.space]) bind(s,extra,resident?3:1);
    const offset=edge?4088:256;
    for (const f of [actual.frame,ref.frame]) f[6]=f[3]=va+BigInt(offset);
    for (const pages of [actual.pages,control.pages]) {
      pages[extra].writeFloatLE(2,offset);
      if (!edge) pages[extra].writeFloatLE(pages===actual.pages?2:0.5,264);
    }
    tags.length=0;
    const done=body.f(0n,head,space.epoch(),0n,45n);
    if (edge) {
      // Only the second trip crosses to an unmapped page. Preserve
      // the first trip and any precise prefix of the second one.
      assert(done>=19n && done<45n);
      assert.notEqual(actual.frame[STOP],0n);
      return [done,actual.frame.slice(0,LOCK),actual.pages.map(p=>Buffer.from(p))];
    }
    assert.equal(done,45n);
    assert.equal(body.q.value,2n);
    assert.equal(tags.filter(t=>t===(va|1n)).length,resident?0:1);
    assert.equal(tags.filter(t=>t===(base|3n)).length,resident?0:1);
    assert.equal(ref.run(done),done);
    assert.deepEqual(actual.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
    assert.deepEqual(actual.pages,control.pages);
  }
  two(live,false);
  assert.deepEqual(two(optimized,true),two(slow,true));
}

// The reader advances eight bytes per trip. Two different virtual
// pages can map the same bytes, including the four bytes written by
// CALL and the two stack words directly below the entry SP.
function verifyReadIntervals({part,w,base,head,saved,mode}) {
  const stack=part.map.get(base).index;
  const va=base+8192n;
  const top=0xfffff000n, extra=part.pages.length;
  const model={...part,pages:[...part.pages,{},{}],map:new Map(part.map)
    // Resident mappings let even the first trip enter the fast path.
    // A separate alias starts with neither a low entry nor a warm tag.
    .set(va+8192n,{index:stack,rights:3,cache:3})
    .set(va,{index:stack,rights:3,cache:7})
    .set(top,{index:extra,rights:3,cache:7})
    .set(0n,{index:extra+1,rights:3,cache:7})};
  const fresh=()=>({initial:Buffer.alloc(4096)});
  const snapshot={...w,pages:[...w.pages,fresh(),fresh()]};
  const direct=directMemory(module,model,false,mode);
  const {config,pages}=memoryFor(module,model,false,mode,false);
  const ref=new ReferenceCpu(config);
  const out=new WebAssembly.Instance(new WebAssembly.Module(saved),{env:direct.env}).exports;
  function run(offset,count,cold=false) {
    direct.reset(snapshot);
    ref.frame.set(w.before);
    pages.forEach((page,i)=>page.set(snapshot.pages[i].initial));
    const from=Number(w.before[4]-base);
    const wrap=offset===4092;
    for(const frame of [direct.frame,ref.frame]) {
      frame[4]=base+2048n;
      frame[6]=(wrap?top:cold?va+8192n:va)+BigInt(offset);
    }
    for(const mem of [direct.pages,pages]) {
      const p=mem[stack];
      p.copy(p,2048,from,from+4);
      if(wrap) {
        mem[extra].writeFloatLE(2,4092);
        mem[extra+1].writeFloatLE(2,4);
      } else {
        p.writeFloatLE(2,offset);
        p.writeFloatLE(2,offset+8);
      }
    }
    const before=out.q.value,alias=out[3].value,miss=out[2].value;
    const call=()=>out.f(0n,head,direct.epoch,0n,38n);
    const done=direct.scope?direct.scope(call):call();
    assert.equal(out.q.value-before,count,mode+"/"+offset);
    assert.equal(out[2].value-miss,cold?1n:0n);
    assert.equal(out[3].value-alias,cold?0n:2n-count);
    assert(done>=19n && done<=38n);
    assert.equal(ref.run(done),done);
    direct.frame[STOP]=direct.frame[FAULT]=0n;
    assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
    assert.deepEqual(direct.pages,pages);
  }
  run(2028,1n,true); // The first load populates a missing translation.
  run(2028,2n); // Ends exactly at the first byte of the writer.
  run(2029,1n); // Overlaps a single byte on the second trip.
  run(2032,1n); // The inner CALL replaces the next input.
  run(2052,2n); // Starts exactly after the last stack write.
  run(4092,2n); // Wrap into a different physical page at guest zero.
}

for(const fpFunctions of ["automatic","count-checked","count-deferred","count-reuse","count-offset","count-translations","count-resident","count-comparisons","count-stamps","count-pinned","count-publish","count-intervals"])
test("call loop inlining checks products and division on their selected arm / "+fpFunctions,()=>{
  // The inner call returns x on ST0. Two comparisons give x>1, x>0
  // and x<=0 paths. Only the last writes (x/y)*x*x*x*x to the stack.
  const {frame,sample,capture,data,base,head,groups}=nestedCycle(
    "56e83a000000d9e8d8d1dfe0f6c4057a06ddd8ddd85ec3"+
    "ddd8d9eed8d1dfe0f6c4057a07ddd8ddd8475ec3"+
    "ddd8d87304d80ed80ed80ed80ed95c24fc455ec3",[0,6,17,23,36,43],"08");
  for(let i=0;i<12;++i) {
    data.writeFloatLE([2,0.5,-0.25][i%3],81920+256+i*8);
  }
  // A separate base for the denominator lets a short arm run even
  // when the long arm's read would fault or alias a PUSH.
  frame[3]=base+256n;
  data.writeFloatLE(3,81920+260);
  const steps=1+4*(19+26+31);
  assert.equal(capture(steps).retired,BigInt(steps));
  assert.equal(frame[PC],head);
  const automatic=fpFunctions==="automatic";
  const publish=fpFunctions==="count-publish";
  const intervals=fpFunctions==="count-intervals";
  const sharedChecks=fpFunctions==="count-stamps" || fpFunctions==="count-pinned" || publish || intervals;
  const resident=fpFunctions==="count-resident" || sharedChecks;
  if (resident) sample.parts[0].mappings.find(([v])=>v===base.toString(16))[3]=7;
  for(const mode of ["exclusive","shared"]) {
    let saved,original;
    const trial=benchCycles(module,sample,{groups,lengths:[19,26,31],mode,rounds:0,warmup:0,
      compare:module,checkpoints:true,
      ...(automatic?{autoPasses:true,countPasses:true}:{fpFunctions}),
      save:wasm=>{
        if(wasm.candidateTier2) saved=wasm.candidateTier2;
        if(wasm.tier2) original=wasm.tier2;
      },
      inspect(context) {
        const {part,windows}=context;
        const w=windows[0],direct=directMemory(module,part,false,mode);
        const {env,epoch}=direct;
        if(fpFunctions==="count-offset" || fpFunctions==="count-translations" || resident) {
          const {warm}=countCycleMappings(context,saved);
          assert(warm.commits && warm.loads && warm.stores);
          assert.equal(warm.claims,mode==="exclusive"?0:publish?windows.length:warm.commits);
          assert.equal(warm.claims,warm.releases);
          assert.equal(warm.rechecks,warm.samples-warm.claims);
          if (resident) {
            assert.equal(warm.tagChecks,0);
            assert(warm.indexChecks>0 && warm.indexChecks<warm.commits);
            assert.equal(warm.indexMisses,0);
            if (mode==="shared" && sharedChecks) {
              // Every operand lives on the stack page. The common
              // base needs its own sample unless SP protects it too.
              assert.equal(warm.rechecks,publish?0:warm.commits);
              assert.equal(warm.samples,publish?windows.length:2*warm.commits);
              if (publish) verifyStackWindow({part,w,base,head,saved});
              // Only SP is invariant on every arm. ESI advances on
              // every trip. The long arm opens its own divisor since
              // ESI and EBX name different words by that point.
              const divisors=windows.flatMap(w=>w.lengths).filter(n=>n===31).length;
              assert(divisors>0);
              const stackChecks=fpFunctions==="count-pinned" || publish ? windows.length : warm.commits;
              if(intervals) {
                // One checked page for SP, one for the advancing reader
                // and another for the divisor when its arm first runs.
                assert.equal(warm.bounds,2*windows.length+windows.filter(w=>w.lengths.includes(31)).length);
                assert.equal(warm.intervals,warm.commits+divisors);
                assert.equal(warm.intervalHits,warm.intervals-(warm.bounds-windows.length));
              } else assert.equal(warm.bounds,warm.commits+divisors+stackChecks);
            }
          }
          if(mode==="shared" && fpFunctions==="count-translations") {
            assert.equal(warm.commits,windows.reduce((n,w)=>n+w.lengths.length,0),JSON.stringify(warm));
            // The two roots need one translation each. The long
            // arm can still probe its independent denominator.
            assert(warm.tagChecks>=2 && warm.tagChecks<=6,JSON.stringify(warm));
          }
        }
        const graph=new WebAssembly.Module(saved);
        const counters=new WebAssembly.Instance(graph,{env}).exports;
        const {f,q,r,s}=counters;
        const lengths=new DataView(WebAssembly.Module.customSections(graph,"pulmu:arms")[0]);
        assert.equal(lengths.byteLength,6);
        const arms=new Map(Array.from({length:3},(_,i)=>
          [lengths.getUint16(2*i,true),counters[String.fromCharCode(65+i)]]));
        assert.deepEqual([...arms.keys()].sort((a,b)=>a-b),[19,26,31]);
        const precise=new WebAssembly.Instance(new WebAssembly.Module(original),{env}).exports.f;
        const {config,pages}=memoryFor(module,part,false,mode,false);
        const ref=new ReferenceCpu(config);
        const slot=part.map.get(base).index;
        direct.reset(w);
        assert.equal(f(0n,head,epoch,0n,w.budget),w.budget);
        function check(x,y,n,expected,pointer=base+256n) {
          direct.reset(w);
          ref.frame.set(w.before);
          pages.forEach((page,i)=>page.set(w.pages[i].initial));
          direct.frame[3]=ref.frame[3]=pointer;
          for(const p of [direct.pages[slot],pages[slot]]) {
            p.writeFloatLE(x,256);
            p.writeFloatLE(y,260);
          }
          const label=[mode,x,y,n].join("/");
          const before=q.value,started=r.value,ready=s.value;
          const misses=Array.from({length:10},(_,i)=>counters[i].value);
          const arm=arms.get(Number(n)),prior=arm?.value;
          const done=f(0n,head,epoch,0n,n);
          assert.equal(q.value-before,expected,label);
          assert.equal(r.value-started,1n,label);
          assert.equal(s.value-ready,expected,label);
          const rejected=misses.map((n,i)=>counters[i].value-n);
          assert.equal(rejected.reduce((sum,n)=>sum+n,0n),1n-expected,label);
          if(n===30n)assert.equal(rejected[7],1n,label);
          if(!expected && !y && n===31n)assert.equal(rejected[6],1n,label);
          if (arm) assert.equal(arm.value-prior,expected,label);
          assert.equal([...arms.values()].reduce((total,g)=>total+g.value,0n),q.value,label);
          assert(done>0n && done<=n,label);
          if(expected) assert.equal(done,n,label);
          if(done!==n) {
            // The precise x87 path can return at a branch or before
            // the guarded operation. Check the exact stopping point
            // and reason against the original body on the same input.
            const frame=direct.frame.slice(0,LOCK);
            const written=direct.pages.map(p=>Buffer.from(p));
            direct.reset(w);
            direct.frame.set(ref.frame.slice(0,LOCK));
            direct.pages.forEach((page,i)=>page.set(pages[i]));
            assert.equal(precise(0n,head,epoch,0n,n),done,label);
            assert.deepEqual(direct.frame.slice(0,LOCK),frame,label);
            assert.deepEqual(direct.pages,written,label);
            // X87_GUARD carries the owning entry in FAULT. Only
            // the architectural PC is used for the resumed work.
            const short=n===30n;
            assert.equal(frame[STOP],short?24n:27n,label);
            assert.equal(frame[FAULT],short?0n:head,label);
            direct.frame[STOP]=direct.frame[FAULT]=0n;
          }
          assert.equal(direct.frame[STOP],0n,label);
          assert.equal(ref.run(done),done,label);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK),label);
          assert.deepEqual(direct.pages,pages,label);
          if(done!==n) {
            const resume=memoryFor(module,part,false,mode,false);
            const cpu=new PagedCpu(module,{...resume.config,tier:0});
            cpu.frame.set(direct.frame.slice(0,LOCK));
            resume.pages.forEach((page,i)=>page.set(direct.pages[i]));
            assert.equal(cpu.run(n-done),n-done,label);
            assert.equal(ref.run(n-done),n-done,label);
            assert.deepEqual(cpu.frame.slice(0,LOCK),ref.frame.slice(0,LOCK),label);
            assert.deepEqual(resume.pages,pages,label);
          }
        }
        check(2,0,19n,1n);
        check(0.5,0,26n,1n);
        for(const x of [-0,0,-0.25,-1]) check(x,3,31n,1n);
        if(automatic) {
          // The quotient is checked once before further products.
          // The exact lower endpoint is allowed, the next power isn't.
          check(-1,2**40,31n,1n);
          check(-1,2**41,31n,0n);
        }
        check(-(2**-20),2**24,31n,automatic?0n:1n);
        check(-(2**-21),2**21,31n,0n);
        check(-(2**-32),2**24,31n,0n);
        check(-(2**24),2**-32,31n,0n);
        check(-1,0,31n,0n);
        check(0,0,31n,0n);
        check(-1,3,30n,0n);
        if(fpFunctions==="count-comparisons") {
          // A different arm consumes x arithmetically, so the
          // comparison at entry must retain its existing range guard.
          check(2**25,1,19n,0n);
          check(-(2**-33),1,31n,0n);
        }
        const late=fpFunctions==="count-checked"?0n:1n;
        check(2,NaN,19n,late);
        check(2,1,19n,late,0x620000n);
        check(0.5,1,26n,late,base+4072n);
        check(-1,1,31n,0n,base+4072n);
        check(2,1,19n,late,base+4090n);
        for(const pointer of [base+4090n,0x620000n]) {
          // The taken arm must still stop on the precise, faulting
          // instruction, after the earlier stack effects have committed.
          function fault(run) {
            direct.reset(w);
            direct.frame[3]=pointer;
            direct.pages[slot].writeFloatLE(-1,256);
            const before=q.value;
            const done=run(0n,head,epoch,0n,31n);
            assert.equal(q.value,before);
            assert(done>0n && done<31n);
            assert.notEqual(direct.frame[STOP],0n);
            return [done,direct.frame.slice(0,LOCK),direct.pages.map(p=>Buffer.from(p))];
          }
          assert.deepEqual(fault(f),fault(precise));
        }
        if (intervals) verifyReadIntervals({part,w,base,head,saved,mode});
        if (sharedChecks && mode==="shared") verifyReadStripes({part,w,head,base,saved});
        if(mode==="shared" && (resident || ["count-reuse","count-offset","count-translations"].includes(fpFunctions)))
          verifySecondRead({part,w,head,base,saved,original,shifted:fpFunctions==="count-offset",
            cached:fpFunctions==="count-translations" || resident,resident});
      }});
    assert.equal(trial.candidate.tier2.leafExits,3);
    assert.equal(trial.cuts,trial.instructions);
    assert.equal(trial.timings.find(r=>r.mode==="candidateTier2").trips.warm,trial.trips);
    assert.equal(trial.candidate.fixed.sha256,trial.fixed.sha256);
    assert.deepEqual(trial.candidate.tier1.map(x=>x.sha256),trial.tier1.map(x=>x.sha256));
  }
});

test("a weighted PE32 component lifts a nested x87 call and guards the actual return",()=>{
  const {space,frame,sample,capture,data}=setup("e8fb0f0000 83c604 41 39d1 72f3 cc",false);
  const base=0x300000n,head=start+4096n,inner=head+4096n;
  space.map(inner,73728n,5);
  space.map(base,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  data.fill(0xcc,69632,77824);
  data.write("56e8fa0f0000d9e8d8d1dfe0f6c4057a06ddd8ddd85ec3ddd8ddd8475ec3",69632,"hex");
  // The extra stack read at ESP+16 is above the CALL and PUSH
  // stores. A read-only input can legally point into this gap.
  data.write("8b6c24108b442404d900c3",73728,"hex");
  frame[FCW]=0x7fn;
  frame[FSW]=32n;
  frame[2]=1000n;
  frame[6]=base+256n;
  frame[4]=base+4088n;
  for(let i=0;i<64;i++) data.writeFloatLE(i&1?0.5:2,81920+256+i*4);
  const steps=1+32*(20+21);
  assert.equal(capture(steps).retired,BigInt(steps));
  assert.equal(frame[PC],head);
  sample.parts[0].mappings.find(([v])=>v===base.toString(16))[3]=7;
  const nestedEntry=[head,inner,head+6n,start+5n];
  for (const pass of ["count-regions","count-writes","count-feasible","count-restore"])
  for (const mode of ["exclusive","shared"]) {
    let saved,original;
    const result=benchCycles(module,sample,{mode,lengths:[20,21],nestedEntry,
      rounds:0,warmup:0,compare:module,checkpoints:true,fpFunctions:pass,
      save:files=>{
        if(files.candidateTier2) saved=files.candidateTier2;
        if(files.tier2) original=files.tier2;
      },
      inspect({part,windows,plan}) {
        const mirror=base+4096n;
        const map=new Map(part.map).set(mirror,part.map.get(base));
        const direct=directMemory(module,{...part,map},false,mode);
        const {env,epoch}=direct,w=windows[0];
        const run=wasm=>new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}).exports;
        const trial=run(saved),old=run(original);
        const pc=plan.variants[1].bindings[0].base;
        const stack=direct.pages[part.map.get(base).index];
        function mismatch(cpu) {
          direct.reset(w);
          // Already pushed by the caller, outside the graph. A corrupt
          // return must not jump to the continuation assumed by the trace.
          stack.writeUInt32LE(Number(start+128n),4084);
          const done=cpu.f(0n,pc,epoch,0n,21n);
          assert(done>0n && done<21n);
          assert.equal(direct.frame[PC],start+128n);
          return [done,direct.frame.slice(0,LOCK),direct.pages.map(p=>Buffer.from(p))];
        }
        assert.deepEqual(mismatch(trial),mismatch(old));
        assert.equal(trial.q.value,0n);
        function alias(cpu,pointer,offset) {
          direct.reset(w);
          direct.frame[6]=pointer+BigInt(offset);
          stack.writeFloatLE(2,offset);
          const n=cpu.f(0n,pc,epoch,0n,21n);
          return [n,direct.frame.slice(0,LOCK),direct.pages.map(p=>Buffer.from(p))];
        }
        // End of written stack is ESP+4. Test a one-byte overlap
        // at its low end, an exact alias, and a disjoint read at
        // the first byte immediately following the return word.
        for(const ptr of [base,mirror]) for(const at of [4073,4080,4088,4092]) {
          const expected=alias(old,ptr,at);
          alias(trial,ptr,at);
          const before=trial.q.value;
          const fail=trial["3"].value;
          assert.deepEqual(alias(trial,ptr,at),expected);
          const fast=pass!=="count-regions" && at>=4088;
          assert.equal(trial.q.value-before,BigInt(fast),pass+" offset "+at);
          assert.equal(trial["3"].value-fail,BigInt(!fast));
        }
        // A valid return, then a failed x87 read before the next
        // CMP. Recover the last committed flags even with a partially
        // evaluated argument vector and an invalid second pointer.
        if(pass==="count-restore" || pass==="count-feasible") {
          // Force an epoch change after the first irreversible commit.
          // The fast stop must observe the same arithmetic flags.
          const lines=disassemble(saved),at=lines.indexOf("global.set $q");
          assert(at>0);
          lines.splice(at+1,0,
            "(i64.atomic.store (i64.const "+env.epochAddress+") (i64.const "+(epoch+1n)+"))");
          const changed=run(assemble(lines.join("\n")));
          const code=new BigUint64Array(env.memory.buffer,Number(env.epochAddress),1);
          const mem=memoryFor(module,{...part,map},false,mode,false);
          const ref=new ReferenceCpu(mem.config);
          direct.reset(w);
          mem.pages.forEach((page,i)=>page.set(direct.pages[i]));
          ref.frame.set(w.before);
          const n=changed.f(0n,pc,epoch,0n,45n);
          assert.equal(changed.q.value,1n);
          assert.equal(direct.frame[STOP],9n);
          direct.frame[STOP]=direct.frame[FAULT]=0n;
          code[0]=epoch;
          assert.equal(ref.run(n),n);
          assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
          assert.deepEqual(direct.pages,mem.pages);
          const resume=memoryFor(module,{...part,map},false,mode,false);
          const cpu=new PagedCpu(module,{...resume.config,tier:0});
          for(const counter of [0n,15n,254n,0x7fffffffn,0xfffffffdn]) for(const v of [0.5,2]) {
            direct.reset(w);
            direct.frame[1]=counter;
            direct.frame[2]=0xffffffffn;
            direct.frame[6]=mirror+4092n;
            stack.writeFloatLE(v,4092);
            mem.pages.forEach((page,i)=>page.set(direct.pages[i]));
            ref.frame.set(direct.frame.slice(0,LOCK));
            const count=trial.q.value;
            const done=trial.f(0n,pc,epoch,0n,45n);
            assert.equal(trial.q.value-count,1n);
            assert.equal(direct.frame[PC],inner+8n);
            assert.equal(direct.frame[STOP],26n);
            assert.equal(direct.frame[FAULT],head);
            direct.frame[STOP]=direct.frame[FAULT]=0n;
            assert.equal(ref.run(done),done);
            assert.deepEqual(direct.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
            assert.deepEqual(direct.pages,mem.pages);
            cpu.frame.set(direct.frame.slice(0,LOCK));
            resume.pages.forEach((page,i)=>page.set(direct.pages[i]));
            assert.equal(cpu.run(1n),0n);
            assert.equal(ref.run(1n),0n);
            assert.equal(cpu.frame[FAULT],mirror+4096n);
            assert.deepEqual(cpu.frame.slice(0,LOCK),ref.frame.slice(0,LOCK));
            assert.deepEqual(resume.pages,mem.pages);
          }
        }
      }});
    assert.equal(result.cuts,result.instructions);
    assert.equal(result.candidate.tier2.floatLeaves,1);
    assert.equal(result.candidate.tier2.leafExits,2);
    assert.equal(result.timings.find(t=>t.mode==="candidateTier2").trips.warm,result.trips);
    assert.equal(result.candidate.fixed.sha256,result.fixed.sha256);
    assert.deepEqual(result.tier1.map(x=>x.sha256),result.candidate.tier1.map(x=>x.sha256));
  }
});

test("a third baseline page supplies a nested call inside a complete PE32 traversal",()=>{
  const {space,frame,sample,capture,data}=setup("e8fb0f0000 41 39d1 72f6 cc",false);
  const base=0x300000n,head=start+4096n,inner=head+4096n;
  space.map(inner,73728n,5);
  space.map(base,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  data.fill(0xcc,69632,77824);
  data.write("5383ec10e8f70f0000d9e8ddd8ff0383c4105bc3",69632,"hex");
  data.write("8b4424180307c3",73728,"hex");
  frame[2]=1000n;
  frame[3]=frame[7]=base;
  frame[4]=base+4088n;
  const trips=64,steps=1+16*trips;
  assert.equal(capture(steps).retired,BigInt(steps));
  assert.equal(frame[PC],head);
  const nestedEntry=[head,inner,head+9n,start+5n];
  const options={lengths:[16],nestedEntry,rounds:0,warmup:0,checkpoints:true};
  for(const mode of ["exclusive","shared"]) for(const entry of [nestedEntry,[start+5n,head,inner,head+9n]]) {
    const result=benchCycles(module,sample,{...options,nestedEntry:entry,mode});
    assert.deepEqual(result.nestedEntry,entry.map(pc=>pc.toString(16)));
    assert.equal(result.ranges[0].entry,entry===nestedEntry?1:13);
    assert.equal(result.trips,trips-1);
    assert.equal(result.cuts,result.instructions);
    assert.equal(result.tier1.length,3);
    assert.equal(result.audit[0].calls,4*result.trips);
    assert(result.audit[1].calls<result.trips && result.audit[2].calls<result.trips);
    for(const row of result.audit) assert.equal(row.jit,result.instructions);
  }
  const bad=pcs=>()=>benchCycles(module,sample,{...options,nestedEntry:pcs});
  assert.throws(bad([head,inner,inner+9n,start+5n]),/three PE32 pages/);
  assert.throws(bad([head,inner,head+9n,inner+5n]),/three PE32 pages/);
  assert.throws(bad([head,inner,head+1n,start+5n]),/continuation after nested call/);
  assert.throws(bad([head,head+4n,head+9n,start+5n]),/three PE32 pages/);
});

test("recorded PE32 entries compare a prepared call loop with the same baseline regions",()=>{
  // Both bodies come from the recorded pages. The profile contains
  // entry addresses but no executable bytes or compiled modules.
  const {space,frame,sample,capture,data}=setup("e8fb0f0000 41 39d1 72f6 cc",false);
  const base=0x300000n,head=start+4096n;
  space.map(base,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  data.fill(0xcc,69632,73728);
  data.write("5383ec10e837000000d9e8ddd8ff0385f6750583c4105bc3",69632,"hex");
  data.write("8b4424180307c3",69632+64,"hex");
  frame[2]=1000n;
  frame[3]=frame[7]=base;
  frame[4]=base+4088n;
  const entries=[...[0,9,19,24,64].map(k=>({pc:head+BigInt(k),bodyId:1})),
    ...[0,5,10].map(k=>({pc:start+BigInt(k),bodyId:2}))]
    .map(e=>({...e,tier:"tier1",thread:1,calls:"10"}));
  entries.push({...entries[0],thread:2,calls:"1",pc:head+99n});
  const callLoop=loopEntries(entries,head,start+5n);
  assert.equal(callLoop[0].length,5);
  const saved={callLoop:callLoop.map(g=>g.map(String))};
  assert.deepEqual(recordedLoop({entries},head,start+5n),callLoop);
  assert.deepEqual(recordedLoop(saved,head,start+5n),callLoop);
  assert.throws(()=>recordedLoop(saved,start+5n,head),/Unexpected saved/);
  assert.throws(()=>recordedLoop({callLoop:[[],[]]},head,start+5n),/Invalid saved/);
  saved.callLoop[0].push("4294967296");
  assert.throws(()=>recordedLoop(saved,head,start+5n),/Invalid PE32/);
  assert.equal(capture(18*120).retired,18n*120n);
  const result=replay(module,sample,{callLoop,rounds:2,memory:"exclusive",checkpoints:true,loopRepeats:3});
  const {regions:[baseline,loop],checkpoints,loopBudgets}=result.parts[0];
  assert.equal(loopBudgets,18);
  const span=result.parts[0].loopWindow;
  assert.equal(span.entry,1);
  assert.equal(span.retired,119*18);
  assert.equal(span.trips,119);
  const cycles=benchCycles(module,sample,{lengths:[18],groups:callLoop,rounds:2,repeats:2,warmup:1,probe:probeSlots});
  assert.deepEqual(cycles.slots.map(s=>s.writes[PC]),cycles.audit.map(a=>a.calls));
  assert(cycles.slots[0].stores>cycles.slots[1].stores);
  assert.equal(cycles.trips,119);
  assert.equal(cycles.instructions,span.retired);
  assert.equal(cycles.tier2.spine,cycles.fixed.spine);
  const cells={frameCells:true,lengths:[18],groups:callLoop,rounds:0,warmup:0};
  assert.throws(()=>benchCycles(module,sample,cells),/Compare x87 cells/);
  const paired=benchCycles(module,sample,{...cells,compare:module});
  assert.deepEqual(paired.tier1.map(x=>x.sha256),paired.candidate.tier1.map(x=>x.sha256));
  assert.equal(paired.tier2.sha256,cycles.tier2.sha256);
  assert.equal(paired.audit.length,6);
  const fixed={groups:callLoop,lengths:[18],fixedLengths:[18],rounds:0,warmup:0};
  const pinned=benchCycles(module,sample,fixed);
  assert.deepEqual(pinned.ranges,cycles.ranges);
  assert.equal(pinned.fixed.sha256,cycles.fixed.sha256);
  assert.throws(()=>benchCycles(module,sample,{...fixed,fixedLengths:[17]}),/does not cover/);
  assert.throws(()=>benchCycles(module,sample,{...fixed,fixedLengths:[18,17]}),/does not cover/);
  assert.throws(()=>benchCycles(module,sample,{...fixed,groups:undefined}),/fixed lengths/);
  assert.throws(()=>benchCycles(module,sample,{lengths:[17],groups:callLoop}),/No complete/);
  assert.equal(span.repeats,3);
  assert.deepEqual(span.timings.map(t=>[t.tier,t.samples.length,t.jobsDuringTiming]),[["region",2,0],["loop",2,0]]);
  assert.throws(()=>replay(module,sample,{loopRepeats:3}),/prepared call loop/);
  assert.throws(()=>replay(module,sample,{callLoop,rounds:0,loopRepeats:3}),/timing rounds/);
  assert.equal(baseline.tier2,0);
  assert(loop.tier2>1800);
  assert(loop.calls<baseline.calls);
  assert(loop.inputs<baseline.inputs);
  assert(loop.outputs<baseline.outputs);
  assert(checkpoints>10);
  assert.deepEqual(result.regionTimings.map(t=>t.tier),["region","loop"]);
  const history=[...entries,{...entries[0],bodyId:0,calls:"3"}];
  const earlier=loopEntries(history,head,start+5n,0);
  assert.deepEqual(earlier[0],[head]);
  assert.throws(()=>loopEntries(history,head,start+5n,99),/Missing Tier 1 body/);
  const race=replay(module,sample,{callLoop,earlier,rounds:2,loopRepeats:2,checkpoints:true,memory:"exclusive"});
  const [control,large,small,overlap]=race.parts[0].regions;
  assert.equal(overlap.mode,"overlap");
  assert(overlap.tier2>0);
  assert.deepEqual(race.parts[0].loopWindow.timings.map(t=>[t.tier,t.jobsDuringTiming]),
    [["region",0],["loop",0],["early",0],["overlap",0]]);
  assert.equal(control.calls,baseline.calls);
  assert.equal(large.tier2,loop.tier2);
  assert(small.tier2>0 && small.tier2<large.tier2);
  assert(small.calls>large.calls);
  assert.equal(race.parts[0].loopBudgets,loopBudgets);
  const [same]=replay(module,sample,{callLoop,compareTier2:module,memory:"exclusive",
    rounds:2,loopRepeats:2,checkpoints:true}).parts;
  assert.equal(same.comparison.changed,false);
  assert(same.comparison.candidate.wasmBytes>0);
  assert.equal(same.regions[2].tier2,loop.tier2);
  assert(same.regions[2].pathInstallMs>=0);
  assert.equal(same.loopBudgets,loopBudgets);
  assert.deepEqual(same.loopWindow.timings.map(t=>t.tier),["loop","candidate"]);
  assert.throws(()=>replay(module,sample,{earlier}),/same two entries/);
  assert.throws(()=>loopEntries(entries,head,start+1n),/Missing Tier 1/);
  assert.throws(()=>loopEntries(entries,head,head+64n),/different pages/);
  assert.throws(()=>replay(module,sample,{callLoop,promoteAfter:32}),/prepared loop/);
  assert.equal(replay(module,sample,{callLoop:[[head+99n],[start+5n]]}),null);
  const mutable=structuredClone(sample);
  mutable.parts[0].mappings.find(([va])=>va===head.toString(16))[4]=false;
  assert.throws(()=>replay(module,mutable,{callLoop,rounds:0}),/immutable code/);
});

test("a recorded loop can name an unvisited cold callee without supplying its code",()=>{
  const {space,frame,sample,capture,data}=setup("e8fb0f0000 41 39d1 72f6 cc",false);
  const base=0x300000n,head=start+4096n;
  space.map(base,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  data.fill(0xcc,69632,73728);
  data.write("5383ec10e837000000d9e8ddd8ff0385f6750583c4105bc3",69632,"hex");
  data.write("e8e31f000083c4105bc3",69632+24,"hex"); // CALL head+8192, never taken
  data.write("8b4424180307c3",69632+64,"hex");
  frame[2]=1000n;
  frame[3]=frame[7]=base;
  frame[4]=base+4088n;
  const callee=[0,9,19,24,29,64].map(k=>head+BigInt(k)),caller=[start+5n,start,start+10n];
  const {slice}=capture(18*12);
  const cold=head+8192n;
  assert(!slice.mappings.some(([va])=>va===cold.toString(16)));
  const run=group=>replay(module,sample,{callLoop:[group,caller],rounds:0,checkpoints:true});
  assert.throws(()=>run(callee),/does not match the selected loop/);
  const {regions,loopBudgets}=run([...callee,cold]).parts[0];
  assert.equal(loopBudgets,18);
  assert(regions[1].tier2>0);
});

test("loop budget checks restart both arms with the recorded external writes",()=>{
  const {space,frame,sample,capture,data}=setup("e8fb0f0000 41 39d1 72f6 cc",false);
  const base=0x300000n,head=start+4096n;
  space.map(base,81920n,3);
  space.mappingEpoch=()=>1n;
  space.codeCurrent=()=>true;
  data.fill(0xcc,69632,73728);
  // TEST ECX,ECX selects the shorter path only on the first trip.
  data.write("5383ec10e837000000d9e8ddd8ff0385c9750583c4105bc39083c4105bc3",69632,"hex");
  data.write("8b4424180307c3",69632+64,"hex");
  frame[2]=1000n;
  frame[3]=frame[7]=base;
  frame[4]=base+4088n;
  const callLoop=[[0,9,19,24,64].map(k=>head+BigInt(k)),[start+5n,start,start+10n]];
  const {slice}=capture(18+19*8);
  const index=slice.mappings.find(([va])=>va===base.toString(16))[1];
  const zero=Buffer.of(0).toString("base64"),one=Buffer.of(1).toString("base64");
  slice.inputs=[[1,index,8,zero,one],[3,index,8,one,zero],
    [22,index,8,zero,one],[30,index,8,one,zero]];
  const result=replay(module,sample,{callLoop,rounds:2,memory:"shared",checkpoints:true,loopRepeats:2});
  const span=result.parts[0].loopWindow;
  assert.equal(span.entry,38);
  assert.equal(span.retired,19*6);
  assert.equal(span.trips,6);
  assert.equal(result.parts[0].loopBudgets,18+19);
});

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

test("replay checkpoints can resume immutable blocks without changing measured AOT layouts",()=>{
  const {frame,sample,capture}=setup("ffc0 90 90 ffc9 75f8");
  frame[1]=300n;
  const {slice}=capture(1500);
  slice.mappings[0][4]=true;
  const options={rounds:0,memory:"exclusive",observed:true};
  const plain=replay(module,sample,options),checked=replay(module,sample,{...options,checkpoints:true});
  assert.ok(checked.parts[0].checkpoints>30);
  delete checked.parts[0].checkpoints;
  assert.deepEqual(plain,checked);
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
  const r=replay(module,sample,{rounds:0,checkpoints:true});
  assert.equal(r.retired,0);
  assert.equal(r.parts[0].checkpoints,1);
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
  const result=replay(module,sample,{rounds:2,checkpoints:true});
  assert.equal(result.parts[0].checkpoints,5);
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

function workerRecording(game, spacing, extra=[]) {
  const {space,memory,frame,data}=setup("ffc0 ebfc");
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
    ()=>[{base:start,end:start+4096n,name:game==="tm"?"TmForever.exe":"UnityPlayer.dll"},...extra]);
  return {run,space,frame,data,messages,recordControl,original};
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

test("recording preserves PE32 scheduler yields and charges only the committed prefix",()=>{
  const {run,space,frame,messages,recordControl}=workerRecording("tm",{entries:["0x1000"]});
  Atomics.store(recordControl,0,3);
  let total=0n,yields=0;
  for(let i=0n;i<160n;i++) {
    const budget=128n+i;
    const n=run(0n,budget,true,0,0n,space.epoch());
    if(n!==budget) {
      assert(n>=64n&&n<budget&&budget-n<=64n);
      ++yields;
    }
    total+=n;
    assert.equal(frame[0],(total+1n)/2n);
    assert.equal(frame[PC],start+(total%2n)*2n);
  }
  assert(yields>0);
  assert.equal(messages.length,0);
});

test("capture filters use image pages and leave unselected slices and quotas intact",()=>{
  for(const entries of [["0xfff","0"],["4096","0xffffffff"]]) {
    const {run,space,frame,messages,recordControl}=workerRecording("helltaker",{entries});
    assert.equal(run(0n,10000n,false,0,0n,space.epoch()),10000n);
    assert.equal(frame[0],5000n);
    const match=Number(entries[0]==="0xfff");
    assert.equal(messages.length,match);
    assert.equal(recordControl[1],match);
    assert.equal(recordControl[2],match);
  }
  for(const value of ["-1","1.5","0x100000000","", "1e5"])
    assert.throws(()=>workerRecording("tm",{entries:[value]}),RangeError);
  assert.throws(()=>workerRecording("tm",{entries:Array(65).fill("0")}),RangeError);
});

test("a DLL recording keeps its image-relative filter across relocation",()=>{
  for(const displacement of [0n,0x1000n]) {
    const base=start-0x1000n+displacement;
    const entries=["0x101a"];
    const dll={base,end:base+0x2000n,name:"Example.DLL"};
    const rec=workerRecording("tm",{entries,imageName:"example.Dll"},[dll]);
    Atomics.store(rec.recordControl,0,3);
    assert.equal(rec.run(0n,512n,true,0,0n,rec.space.epoch()),512n);
    const hit=Number(!displacement);
    assert.equal(rec.messages.length,hit);
    assert.equal(rec.recordControl[7],hit);
    if(hit) {
      const {sample}=rec.messages[0];
      assert.equal(sample.image,"example.dll");
      assert.equal(sample.rva,4096);
      assert.equal(replay(module,sample,{rounds:0}).retired,512);
    }
  }
  for(const imageName of ["","../test.dll","C:\\x.exe","a.js","a/b.dll",7,null])
    assert.throws(()=>workerRecording("tm",{imageName}),RangeError);
});

test("a recording stride finds an in-slice DLL call and charges the exact prefix once",()=>{
  const base=start+4096n;
  const imageName="example.dll";
  const other={base:0x10000n,end:0x11000n,name:imageName};
  const dll={base,end:base+4096n,name:imageName};
  for(const stride of [undefined,256]) {
    const rec=workerRecording("tm",{imageName,stride,entries:["0"]},[other,dll]);
    // MOV ECX,127 / DEC ECX / JNZ / JMP into the second page. The
    // jump is the 256th instruction. Each following pair adds one.
    Buffer.from("b97f0000004975fde9f30f0000","hex").copy(rec.data,65536);
    Buffer.from("ffc0ebfc","hex").copy(rec.data,69632);
    Atomics.store(rec.recordControl,0,3);
    assert.equal(rec.run(0n,768n,true,0,0n,rec.space.epoch()),768n);
    assert.equal(rec.frame[0],256n);
    assert.equal(rec.frame[PC],base);
    assert.equal(rec.messages.length,Number(!!stride));
    if(stride) {
      const {sample}=rec.messages[0];
      assert.equal(sample.retiredBefore,"256");
      assert.equal(sample.rva,0);
      assert.equal(replay(module,sample,{rounds:0}).retired,512);
    }
  }
  const trap=workerRecording("tm",{imageName,stride:256},[dll]);
  Buffer.from("ffc0cc","hex").copy(trap.data,65536);
  Atomics.store(trap.recordControl,0,3);
  const n=trap.run(0n,768n,true,0,0n,trap.space.epoch());
  assert.equal(n,2n);
  assert.notEqual(trap.frame[STOP],0n);
  assert.equal(trap.frame[0],1n);
  assert.equal(trap.messages.length,0);
  for(const stride of [0,255,1.5,-1,"256",NaN,Number.MAX_SAFE_INTEGER+1])
    assert.throws(()=>workerRecording("tm",{stride}),RangeError);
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

test("linked Tier 1, optimized and AOT entries publish the exact frame at each stop", () => {
  const compiler=new Compiler(module);
  const entries=[0,64,128,192];
  for (const wide of [false,true]) for (const mode of ["exclusive","shared"]) {
    const pc=wide ? 0x140002000n : 0x410000n;
    const dataBase=wide ? 0x400000000n : 0x220000n;
    const code=[pc,pc+0x3000n,pc+0x7000n,pc+0xa000n];
    const map=new Map(), images=[];
    for (const [i,base] of code.entries()) {
      const image=Buffer.alloc(4096,0xcc);
      for (const at of entries) {
        // Carry and ZF are used before the stack adjustment. The next
        // entry can change a different subset of integer and FP state.
        let p=at+image.write("0f94c211d811c18d642404660fefc1d9e0",at,"hex");
        if (at===64) p+=image.write("8b368907",p,"hex");
        if (at===128) p+=image.write("891f",p,"hex");
        if (at===192 && i===1) continue; // INT3 at a private entry.
        image[p++]=0xe9;
        image.writeInt32LE(Number(code[(i+1)%code.length]-base)+at-p-4,p);
      }
      map.set(base,{index:i,rights:5,cache:0,immutable:true});
      images.push(image);
    }
    for (const off of [0n,4096n]) {
      map.set(dataBase+off,{index:images.length,rights:3,cache:7});
      images.push(Buffer.alloc(4096,0x55));
    }
    const part={map,pages:images}, offers=new Map(), hits=new Set();
    const create=reference=>{
      const {config,pages}=memoryFor(module,part,wide,mode,false);
      for (const [i,image] of images.entries()) pages[i].set(image);
      const provider={promotions:false,observe(bytes,_wide,_max,accept,_shared,base) {
        const artifact=offers.get(base);
        assert(artifact);
        assert(Buffer.from(bytes).equals(images[map.get(base).index]));
        accept(artifact);
        return {close(){},publish(){}};
      }};
      const cpu=reference ? new ReferenceCpu(config) : new PagedCpu(module,{
        ...config,tier:1,warmup:2,deopt:true,pages:provider,
        onInstall({tier}) { hits.add(tier); },
      });
      return {cpu,pages,config};
    };
    const ref=create(true), jit=create(false);
    for (const [i,base] of code.entries()) {
      const tier=[1,1,2,3][i];
      compiler.load(images[i],base,wide);
      const bytes=compiler.compile(entries.map(offset=>base+BigInt(offset)),jit.config.maximum,{
        shared:2,tier,paged:true,relocate:true,deopt:true,follow:false,
        hints:tier===3 ? undefined : Uint32Array.from(entries),
      });
      const starts=compiler.blocks().map(p=>Number(p-base));
      for (const offset of entries) assert(starts.includes(offset));
      offers.set(base,{tier,starts,module:new WebAssembly.Module(bytes),deopt:true});
    }
    for (const start of entries) for (const offset of [8,4093,8189]) {
      const initial=new BigUint64Array(128);
      initial.set([0xffffffffn,42n,7n,0x101n,dataBase+1024n,0n,
        dataBase+BigInt(offset),dataBase+BigInt(offset)]);
      initial[PC]=pc+BigInt(start);
      writeFlags(initial,0x8d7n);
      initial[MXCSR]=0x1f80n;
      initial[FCW]=0x37fn;
      initial[72]=0x8000000000000000n;
      initial[73]=0x3fffn;
      initial[26]=13n;
      initial[27]=4n;
      initial[28]=11n;
      initial[29]=66n;
      initial[LOCK]=ref.config.lock;
      initial[LOCK_MASK]=ref.config.lockMask;
      for (let budget=0n; budget<=36n; ++budget) {
        for (const {cpu,pages} of [ref,jit]) {
          cpu.frame.set(initial);
          pages[4].fill(0x55);
          pages[5].fill(0x55);
        }
        const label=[wide,mode,start,offset,budget].join("/");
        assert.equal(jit.cpu.run(budget),ref.cpu.run(budget),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        if (start===0 && budget===28n) {
          // Four complete calls return to the first module. Each adds
          // four to ESP and toggles XMM0 and the sign of ST(0).
          const f=jit.cpu.frame;
          assert.equal(f[PC],pc);
          assert.equal(f[4],BigInt.asUintN(32,initial[4]+16n));
          for (const slot of [26,27,72,73]) assert.equal(f[slot],initial[slot]);
        }
        for (const i of [4,5]) assert(jit.pages[i].equals(ref.pages[i]),label);
      }
    }
    assert.deepEqual(hits,new Set([1,2,3]));
  }
});
