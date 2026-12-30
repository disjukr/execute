// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { once } from "node:events";
import { Worker } from "node:worker_threads";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { Compiler } from "../../pulmu/runtime/js/compiler.mjs";
import { bindEngine, keepPage } from "../../pulmu/runtime/js/engine.mjs";
import { ReferenceCpu, referenceModule } from "../../pulmu/reference/bridge/cpu.mjs";
import { compareFetchBoundaries, compareInstructions, comparePreparedBlocks } from "./pulmu-differential.mjs";
import { analyzePulmuImage, profilePulmuImages, pulmuBlockWeights } from "../../pulmu/tier3/analysis/images.mjs";
import { appendPulmuManifest, packagePulmuCpu } from "../../pulmu/tier3/pack/build.mjs";
import { createPulmuBuildCache } from "../../pulmu/tier3/pack/cache.mjs";
import { optimizePulmuPages } from "../../pulmu/tier3/pack/postprocess.mjs";
import { createPulmuPacks } from "../../pulmu/tier3/pack/packs.mjs";
import { createPulmuPageCache, pulmuExecutableSections, pulmuExecutableWindow, restorePulmuPage, storePulmuPage } from "../../pulmu/runtime/memory/page-cache.mjs";
import { createPulmuOptimizer, preparePulmuEntry } from "../../pulmu/runtime/js/optimize.mjs";
import { createPulmuBaselineBroker, createPulmuBaselineClient } from "../../pulmu/tier1/baseline/broker.mjs";
import { createPulmuCompiler } from "../../pulmu/runtime/js/scheduler.mjs";
import { createPulmuAot } from "../../pulmu/tier3/pack/lookup.mjs";
import { createPulmuPageClient, createPulmuPageRegistry } from "../../pulmu/runtime/js/pages.mjs";
import { pulmuPageKey } from "../../pulmu/runtime/memory/page-key.mjs";
import { omitUnusedMemory, pulmuRunnerSources } from "../../pulmu/runtime/js/build.mjs";
import { PagedCpu, PageSpace } from "../../pulmu/runtime/js/paged.mjs";
import { PC, STOP, FAULT, LOCK, LOCK_MASK, MXCSR, XMM, YMM_HIGH, DATA_BASES, FCW, FSW, FTW, FIP, FDP, ST, writeFlags, readFlags } from "../../pulmu/runtime/js/flat.mjs";
import { checkpoints } from "./pulmu-checkpoints.mjs";
import { bridge, fixture, initialize, names, translated } from "./pulmu-moonbit-fixtures.mjs";

const unsigned = value => BigInt.asUintN(64, value);
const full = process.env.PULMU_FULL === "1";
const modules = ["wasm", "wasm-gc"].map(target => [target, bridge(target)]);

for (const wide of [true,false]) {
  const mode = wide ? "AMD64" : "i386";
  test(mode+" generated decode and Tier 0 match the standalone CPU without a compiler", () => {
    compareInstructions(Compiler.execution(modules[1][1]), wide, full);
  });
  test(mode+" prepared block graphs match the standalone CPU across budgets and eviction", () => {
    comparePreparedBlocks(Compiler.execution(modules[1][1]), wide, full);
  });
  test(mode+" fetch truncation and split instruction errors agree at every byte", () => {
    compareFetchBoundaries(Compiler.execution(modules[1][1]), wide);
  });
}

test("bulk compiler input and output agree with the scalar ABI for every tail and byte alignment", () => {
  for (const [,module] of modules) {
    const fast = new Compiler(module);
    const ref = new WebAssembly.Instance(module).exports;
    for (let n=0;n<32;++n) {
      const start=0x201000n, offset=3*n&15;
      const code=Buffer.alloc(48+n+offset,0x90).subarray(offset);
      // Exercise the high bits of each input word and overwrite the
      // same scratch buffer with a second image of exactly this size.
      for (const pattern of [0xff, 0x0a]) {
        code[0]=0xb8;
        code.writeUInt32LE((pattern*0x01010101)>>>0,1);
        code[code.length-1]=0xcc;
        ref.beginCode(code.length);
        for (const [i,b] of code.entries()) ref.putCode(i,b);
        ref.seal(start,1);
        ref.entry(start);
        const size=ref.compile(1,2n,2,0,0,0,0);
        const expected=Uint8Array.from({length:size},(_,i)=>ref.output(i));
        fast.load(code,start);
        assert.deepEqual(fast.compile([start],2n,{tier:2}),expected);
      }
    }
  }
});

test("specialized successors guard independent entries, untaken arms, loops and call continuations", () => {
  const mod=modules[1][1];
  for(const [hex,offset] of [
    ["b82a000000 eb00 83f82a 7501 cc cc",7],
    ["85c0 7407 b807000000 eb05 b803000000 83f808 7201 cc cc",16],
    ["b805000000 eb00 83e801 75fb cc",7],
    ["b907000000 e804000000 83c107 cc 83c101 c3",14],
    // A call that overwrites the guest return address.
    ["b907000000 e804000000 83c107 cc 4883042403 83c101 c3",14],
    // On guard failure the interpreter can leave this page after a taken jump.
    ["b82a000000 eb00 83f82a 0f85f00f0000 cc",7],
  ]) {
    const input=snippet(hex);
    const ref=paged(mod,input,{tier:0,lock:1024n});
    const jit=paged(mod,input,{tier:3,lock:1024n,warmup:1,deopt:true,trace:true});
    const initial=ref.cpu.frame.slice();
    function trial(entry,value,n) {
      for (const vm of [ref,jit]) {
        vm.cpu.frame.set(initial);
        vm.cpu.frame[0]=vm.cpu.frame[1]=value;
        vm.cpu.frame[PC]+=BigInt(entry);
        vm.data.fill(0,98304,102400);
      }
      const tag=[hex,entry,value,n].join(" ");
      assert.equal(jit.run(n),ref.run(n),tag);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,tag);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),tag);
    }
    trial(0,0n,30n);
    trial(0,0n,30n);
    assert(jit.cpu.profile().some(e=>e.tier===3),hex);
    for(const value of [0n,3n,7n,42n,0x1122334455667788n])
      for(const entry of [0,offset])
        for(let n=1n;n<=15n;++n) trial(entry,value,n);
  }
});

test("a zero-budget JIT entry requires no frame, guest memory or host service", () => {
  for (const [, mod] of modules) {
    const optimize = createPulmuOptimizer(mod);
    for (const longMode of [true, false]) for (const tier of ["tier1","tier2"]) {
      for (const body of ["8b03 034304 894308 ffc9 75f4 cc","f30f6f03 f30f7f01 cc","d900 d91a cc"]) {
        const result = optimize({bytes:snippet(body).bytes, entries:[0], maximum:2n,
          shared:2, longMode, tier, hints:Uint32Array.of(0)});
        assert(result.module instanceof WebAssembly.Module, body);
        preparePulmuEntry(result.module);
      }
    }
    const bytes = Buffer.alloc(8192, 0xcc);
    bytes.write("488903488b13e9f50f0000", 0, "hex");
    bytes.write("ffc7eb00", 4096, "hex");
    for (const tier of ["tier1", "tier2"]) for (const atomicEpoch of [true, false]) {
      const result = optimize({tier, bytes, windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
        edges:[], entries:[0n,4096n], atomicEpoch, longMode:true, shared:2, maximum:2n});
      assert(result.module instanceof WebAssembly.Module);
      preparePulmuEntry(result.module);
    }
  }
});

test("the compiler accounts for preparation only once per Tier 1 module", () => {
  for (const [, mod] of modules) {
    const optimize = createPulmuOptimizer(mod);
    for (const size of [1, 16]) {
      const bytes = Buffer.from("8b03034304894308ffc975f4".repeat(size) + "cc", "hex");
      const entries = Array.from({length:size}, (_, i) => i * 12);
      const request = {tier:"tier1", bytes, entries, maximum:2n, longMode:true,
        shared:2, hints:Uint32Array.from(entries)};
      const measured = optimize({...request, measure:true});
      const actual = measured.metrics;
      assert.equal(actual.preparedModules, 1);
      assert(actual.entrySetupMs >= 0 && actual.entrySetupMs <= actual.browserMs);
      const plain = optimize(request);
      assert.equal(plain.metrics, undefined);
      assert.deepEqual(measured.wasm, plain.wasm);
    }
  }
});

test("opt-in worker timings account for a guided graph without changing the emitted code", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  for (const tier of ["tier1","tier2"]) {
    const request={bytes:snippet("8b03 034304 894308 ffc9 75f4 cc").bytes,
      tier,entries:[0],maximum:2n,shared:2,longMode:true,hints:new Uint32Array([0,12])};
    const measured=optimize({...request,measure:true});
    const plain=optimize(request);
    assert.equal(plain.metrics,undefined);
    assert.deepEqual(plain.wasm,measured.wasm);
    const m=measured.metrics;
    assert.equal(m.wasmBytes,plain.wasm.length);
    assert.equal(m.blocks,plain.starts.length);
    assert.equal(m.checks,3);
    assert.equal(m.loops,1);
    assert(m.nodes>0 && m.instructions>=5 && m.branches>0);
    if (tier==="tier2") assert(m.live>0 && m.guards>=0);
    for (const pass of ["input","discover","prepare","layout","specialize","describe","emit","assemble","output"])
      assert(m.timings[pass]>=0,pass);
    assert(m.browserMs>=0);
    assert.equal(m.preparedModules,Number(tier==="tier1"));
    assert(m.entrySetupMs>=0 && m.entrySetupMs<=m.browserMs);
    if (tier==="tier2") assert.equal(m.entrySetupMs,0);
  }
});

test("a worker can reuse baseline groups for promotion without inheriting roots, guards or sharing", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  const request={bytes:snippet("b801000000 eb00 034304 894308 ffc9 75f6 cc").bytes,
    entries:[0,7],maximum:2n,longMode:true,shared:2,hints:Uint32Array.of(0,7,17),inputHash:5,measure:true};
  function compare(options) {
    const job={...request,...options};
    const result=optimize(job),fresh=optimize({...job,inputHash:undefined});
    assert.deepEqual(result.starts,fresh.starts);
    assert.deepEqual(result.wasm,fresh.wasm);
    return result.metrics;
  }
  const first=compare({tier:"tier1"});
  assert.equal(first.cachedBlocks,0);
  assert.equal(first.cachedGroups,0);
  const next=compare({tier:"tier2",entries:[0]});
  assert(next.cachedBlocks>=2);
  assert(next.cachedGroups>=2);
  assert.equal(compare({tier:"tier2",shared:1}).cachedGroups,0);
  assert.equal(compare({tier:"tier1"}).cachedGroups,0);
  assert(compare({tier:"tier1",entries:[7,0]}).cachedGroups>=2);
  const split=compare({tier:"tier2",entries:[0,7,10]});
  assert(split.cachedGroups>0 && split.cachedGroups<split.blocks);
  compare({tier:"tier1",entries:[7],installed:[10]});
  compare({tier:"tier2",entries:[0],hints:Uint32Array.of(0)});
});

test("changing one instruction, its split suffix or its mode invalidates the affected worker analysis", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const bytes=new Uint8Array(4110).fill(0xcc);
  bytes.set(Buffer.from("31c0ffc0ebfa","hex"));
  bytes.set(Buffer.from("8b4304034308ebf8","hex"),64);
  bytes.set(Buffer.from("48b8efcdab8967452301","hex"),4094);
  const entries=[0,64,4094];
  let hash=0;
  function compile(changes={}) {
    const job={tier:"tier2",entries,hints:Uint32Array.from(entries),measure:true,
      longMode:true,maximum:2n,shared:2,bytes,inputHash:++hash,...changes};
    const result=optimize(job),fresh=optimize({...job,inputHash:undefined});
    assert.deepEqual(result.starts,fresh.starts);
    assert.deepEqual(result.wasm,fresh.wasm);
    return result.metrics;
  }
  const first=compile({tier:"tier1"});
  assert.equal(first.restoredRanges,0);
  assert.equal(first.blocks,3);
  bytes[66]=16;
  const modified=compile();
  assert.equal(modified.restoredRanges,2);
  // A single MOV at 4094 bypasses baseline grouping entirely.
  assert.equal(modified.cachedBlocks,2);
  assert.equal(modified.cachedGroups,1);
  bytes[4103]^=1;
  assert.equal(compile().restoredRanges,2);
  bytes[4104]^=1;
  assert.equal(compile().restoredRanges,3);
  assert.equal(compile({bytes:bytes.subarray(0,4103)}).restoredRanges,2);
  const changedMode=compile({longMode:false});
  assert.equal(changedMode.restoredRanges,0);
  assert.equal(changedMode.cachedBlocks,0);
});

test("worker input reuse checks the suffix and mode and does not inherit another job's indirect exits", () => {
  const opt=createPulmuOptimizer(modules[1][1]);
  const bytes=new Uint8Array(4110);
  bytes.set(snippet("ffe0 ffc1 cc ffc2 cc").bytes);
  const request={bytes,entries:[0],maximum:2n,longMode:true,shared:2,inputHash:27,measure:true};
  function run(at,hit,changes={}) {
    const msg={...request,tier:"tier2",hints:Uint32Array.of(0,2,5,(1<<24)|at),...changes};
    const cached=opt(msg),fresh=opt({...msg,inputHash:undefined});
    assert.equal(cached.metrics.cachedInputs,Number(hit));
    assert.equal(cached.metrics.cachedSteps>0,hit);
    assert.deepEqual(cached.wasm,fresh.wasm);
    assert.deepEqual(cached.starts,fresh.starts);
    return cached.starts;
  }
  assert(run(2,false,{tier:"tier1"}).includes(2));
  assert.deepEqual(run(5,true),[0,5]);
  assert.deepEqual(run(2,true,{hints:Uint32Array.of(0,2,5)}),[0]);
  bytes[4109]=1;
  run(2,false);
  run(2,false,{longMode:false});
  run(2,false);
  run(2,false,{bytes:bytes.subarray(0,4096)});
  run(2,false);
  run(2,true);
});

for (const tier of [1,2]) test("a pointer loop checks each dependent field, generation and budget, tier="+tier,()=>{
  // Follow next, accumulate one byte and the overlapping word, DEC/JNE.
  const input=snippet("488b12 440fb64208 4c01c0 440fb74208 4c01c0 ffc9 75e9 cc");
  input.data=Buffer.alloc(8192);
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const request={tier:"tier"+tier,bytes:input.bytes,entries:[0],hints:new Uint32Array([0]),
    longMode:true,shared:2,maximum:2n,measure:true};
  const artifact=optimize(request);
  assert.equal(artifact.metrics.pointerLoops,1);
  assert(artifact.metrics.reads>0);
  assert.equal(artifact.metrics.loads,3);
  assert.equal(artifact.metrics.stores,0);
  for(const opts of [{shared:true},{bytes:snippet("488b12 48894208 ffc9 75f5").bytes},
    {bytes:snippet("488b12 480fba2a00 ffc9 75f4").bytes},
    {bytes:snippet("488b12 488b4308 ffc9 75f5").bytes}, // Independent base.
    {bytes:snippet("488b12 488b42ff ffc9 75f5").bytes}, // Negative displacement.
    {bytes:snippet("488b12 4883c208 488b02 ffc9 75f2").bytes}]) {
    assert.equal(optimize({...request,...opts}).metrics.pointerLoops,0);
  }
  const pages={observe(_code,_mode,_maximum,receive){
    receive(artifact);
    return {close(){},publish(){}};
  }};
  const locks={lock:1024n,lockMask:0n,versionedLocks:true};
  const ref=paged(mod,input,{...locks,tier:0,reference:true});
  const initial=ref.cpu.frame.slice();
  function check(jit,offset,n,stamp) {
    for (const {cpu,data} of [ref,jit]) {
      const write=(at,value)=>{
        for (let i=0;i<8;i++) {
          const pos=at+i;
          if (pos<8192) data[98304-2*(pos&~4095)+(pos&4095)]=Number(value>>BigInt(i*8)&255n);
        }
      };
      // Reach the boundary only after carrying speculative values for
      // two trips. A failed range check must roll both of them back.
      write(0,input.dataBase+16n);
      write(16,input.dataBase+32n);
      write(32,input.dataBase+48n);
      write(48,input.dataBase+BigInt(offset));
      write(offset,input.dataBase);
      write(8,0x8101n);
      write(24,0x80ffn);
      write(40,0x0202n);
      write(56,0x55n);
      write(offset+8,0x7f03n);
      new BigUint64Array(data.buffer,1024,1)[0]=stamp;
      cpu.frame.set(initial);
      cpu.frame[0]=0xfffffffffffffff0n;
      cpu.frame[1]=300n;
      cpu.frame[2]=input.dataBase;
    }
    const label=[tier,offset,n,stamp].join("/");
    assert.equal(jit.run(n),ref.run(n),label);
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
    assert.equal(new BigUint64Array(jit.data.buffer,1024,1)[0]&1n,0n);
  }
  for (const offset of [64,4086,4087,4088,4095,4112,8183,8192]) {
    const jit=paged(mod,input,{...locks,tier:1,trace:true,warmup:4,deopt:true,pages});
    for (let n=1n;n<=32n;++n) check(jit,offset,n,0n);
    check(jit,offset,2099n,0xfffffffffffffffen);
    check(jit,offset,2100n,8n);
    assert(jit.cpu.counters().retired>0n);
  }
});

test("guided Tier 2 moves stable address arithmetic but rechecks the current frame and page", () => {
  // MOV EAX,[RBX+RDX*4+4] / ADD EDI,EAX / DEC ECX / JNZ loop
  const input=snippet("8b449304 01c7 ffc9 75f6 cc"), mod=modules[1][1];
  const artifact=createPulmuOptimizer(mod)({bytes:input.bytes,entries:[0],tier:"tier2",
    hints:Uint32Array.of(0,10),maximum:2n,longMode:true,shared:2,measure:true});
  assert(artifact.metrics.hoisted>=2);
  const pages={observe(_code,_mode,_maximum,receive) {
    receive(artifact);
    return {close(){}};
  }};
  const lock={lock:1024n,lockMask:192n,versionedLocks:true};
  const ref=paged(mod,input,{tier:0,reference:true,...lock});
  const jit=paged(mod,input,{tier:1,warmup:4,pages,trace:true,...lock});
  const initial=ref.cpu.frame.slice();
  for (const offset of [0,16,4056,4057,4088,4091]) for (let n=1n;n<=36n;++n) {
    for (const vm of [ref,jit]) {
      vm.cpu.frame.set(initial);
      vm.cpu.frame[1]=8n;
      vm.cpu.frame[2]=BigInt(offset%9);
      vm.cpu.frame[3]=input.dataBase+BigInt(offset);
      vm.data.fill(Number(n),98304,102400);
    }
    assert.equal(jit.run(n),ref.run(n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  assert(jit.cpu.counters().tier2Retired>0n);
});

test("guided Tier 2 guards a folded array index before grouped loads and a store", () => {
  // MOV EDI,4 / JMP loop / MOV EAX,[RBX+RDI] / ADD EAX,[RBX+RDI+4]
  // MOV [RBX+RDI+8],EAX / DEC ECX / JNZ loop / INT3
  const input=snippet("bf04000000 eb00 8b043b 03443b04 89443b08 ffc9 75f1 cc");
  const mod=modules[1][1];
  const artifact=createPulmuOptimizer(mod)({
    bytes:input.bytes, entries:[0], hints:new Uint32Array([0,7,22]), tier:"tier2",
    maximum:2n, longMode:true, shared:2,
  });
  assert(artifact.starts.includes(7));
  const pages={observe(_code,_mode,_maximum,receive) {
    receive(artifact);
    return {close(){},publish(){assert.fail("published a private repair");}};
  }};
  const locks={lock:1024n,lockMask:192n,versionedLocks:true};
  const ref=paged(mod,input,{tier:0,...locks});
  const jit=paged(mod,input,{tier:1,warmup:4,pages,trace:true,...locks});
  const initial=ref.cpu.frame.slice();
  for (const [entry,index] of [[0,0],[7,4],[7,7]]) {
    for (const offset of [0,4080,4081,4088,4089,4092]) for(let n=34n;n>0n;--n) {
      for (const vm of [ref,jit]) {
        vm.cpu.frame.set(initial);
        vm.cpu.frame[PC]+=BigInt(entry);
        vm.cpu.frame[1]=6n;
        vm.cpu.frame[3]=input.dataBase+BigInt(offset);
        vm.cpu.frame[7]=BigInt(index);
        for(let i=0;i<32;++i) vm.data[98304+offset+i]=i;
      }
      const tag=[entry,index,offset,n].join(" ");
      assert.equal(jit.run(n),ref.run(n),tag);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,tag);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),tag);
    }
  }
  assert(jit.cpu.counters().tier2Retired>0n);
  assert(jit.cpu.counters().misses>0n);
});

test("Tier 1 supplies completed transfer counts and branch directions only for promotions",()=>{
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // DEC ECX followed by JNZ. Both branches execute a finite prefix,
  // then the fallthrough rejoins the counter without touching ECX.
  const input=snippet("ffc9 75fc ffc0 ebf8");
  const spec={tier:"tier1",bytes:input.bytes,entries:[0,4],hints:Uint32Array.of(0,4),
    longMode:true,shared:2,maximum:2n};
  const baseline=optimize(spec), profile=optimize({...spec,advice:true});
  const exportsOf=m=>WebAssembly.Module.exports(m.module).map(x=>x.name);
  assert(!exportsOf(baseline).includes("p"));
  assert(exportsOf(profile).includes("p"));
  function vote(original,n) {
    const votes=[];
    const pages={promotions:true,observe(_code,_mode,_limit,receive) {
      receive(original);
      return {close(){},promote:(...args)=>votes.push(args)};
    }};
    const opts={tier:1,warmup:4,pages,follow:"observed",deopt:true,promoteAfter:2,
      trace:true,lock:1024n,versionedLocks:true};
    const {cpu}=paged(mod,input,opts);
    cpu.frame[1]=BigInt(n);
    const budget=2n*BigInt(n)+2n;
    assert.equal(cpu.run(budget),budget);
    assert.equal(cpu.frame[0],1n);
    assert.equal(cpu.frame[1],0n);
    assert.equal(cpu.frame[PC],input.start);
    assert.equal(votes.length,1);
    const blocks=()=>cpu.profile({}).flatMap(row=>row.blockCounts??[]).sort((a,b)=>a[0]-b[0]);
    const expected=original===profile?[[0,2,n,n-1],[4,2,1,-1]]:[];
    assert.deepEqual(blocks(),expected);
    assert.deepEqual(blocks(),expected);
    assert(cpu.profile().every(row=>!row.blockCounts));
    cpu.invalidate();
    assert.deepEqual(blocks(),[]);
    return votes[0][4];
  }
  assert.equal(vote(baseline,10),undefined);
  for (const n of [10,1,32768]) {
    const counts=vote(profile,n);
    assert(counts instanceof BigUint64Array);
    const rows=new Map(Array.from(counts,w=>[Number(w&4095n),{
      size:Number(w>>26n&255n), visits:Number(w>>12n&16383n),
      taken:Number(w>>35n&16383n), samples:Number(w>>49n),
    }]));
    const count=Math.min(16383,n);
    assert.deepEqual(rows.get(0),{size:2,visits:count,samples:count,taken:Math.round((n-1)*count/n)});
    assert.deepEqual(rows.get(4),{size:2,visits:1,taken:0,samples:0});
    assert.equal(rows.size,2);
  }
});

test("promotion counters handle both arms, short budgets and the largest advice section",()=>{
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  function run(hex,entries,budget,counter=0) {
    const input=snippet(hex);
    const artifact=optimize({tier:"tier1",bytes:input.bytes,entries,hints:Uint32Array.from(entries),
      longMode:true,shared:2,maximum:2n,advice:true});
    const votes=[];
    const pages={promotions:true,observe(_code,_mode,_limit,receive) {
      receive(artifact);
      return {close(){},promote:(...args)=>votes.push(args)};
    }};
    const opts={tier:1,warmup:4,pages,follow:"observed",deopt:true,promoteAfter:2,
      lock:1024n,versionedLocks:true};
    const {cpu}=paged(mod,input,opts);
    const ref=paged(mod,input,{tier:0,reference:true,lock:1024n,versionedLocks:true});
    cpu.frame[1]=ref.cpu.frame[1]=BigInt(counter);
    assert.equal(cpu.run(budget),ref.cpu.run(budget));
    assert.deepEqual(cpu.frame,ref.cpu.frame);
    assert.equal(votes.length,1);
    return new Map(Array.from(votes[0][4],word=>[Number(word&4095n),word]));
  }
  for (const input of [0,1]) {
    // Both arms rejoin a JMP to the original TEST. A final TEST on
    // its own retires without a JNZ and cannot add another branch.
    const rows=run("85c9 7504 ffc0 eb02 ffc8 ebf4",[0,4,8,10],101n,input);
    const trips=input?25n:20n, first=rows.get(0);
    assert.equal(first>>12n&16383n,trips);
    assert.equal(first>>49n,trips);
    assert.equal(first>>35n&16383n,input?trips:0n);
    assert(!rows.has(input?4:8));
    assert.equal(rows.get(10)>>12n&16383n,trips);
  }
  const entries=Array.from({length:128},(_,i)=>2*i);
  const rows=run("eb00 ".repeat(128)+"cc",entries,128n);
  assert.equal(rows.size,128);
  for (const pc of entries) assert.equal(rows.get(pc),BigInt(pc)|1n<<12n|1n<<26n);
});

test("automatic promotion prices measured Tier 1 time once and preserves explicit thresholds", () => {
  const input=snippet("ffc0 ebfc"),mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const count=32*65536;
  const original=optimize({tier:"tier1",bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),
    maximum:2n,shared:false,longMode:true});
  for(const [ns,rounds,fixed] of [[5,16,false],[0.25,128,false],[0.25,32,true],[0,32,false]]) {
    const requests=[];
    const pages={promotions:true,observe(_code,_mode,_maximum,receive) {
      receive({...original,compileMs:count/8e6});
      return {close(){},promote:(pc,hints,forecast)=>requests.push({pc,hints,forecast})};
    }};
    let clock=0,ticks=0;
    const {cpu}=paged(mod,input,{tier:1,warmup:4,pages,follow:"observed",deopt:true,
      promoteAfter:fixed?count:undefined,promotionClock() {
        ticks++;
        return clock+=ns*65536/1e6;
      }});
    for(let i=0;i<rounds-1;i++) assert.equal(cpu.run(65536n),65536n);
    assert.equal(requests.length,0);
    assert.equal(cpu.run(65536n),65536n);
    assert.equal(requests.length,1);
    assert.equal(requests[0].pc,0);
    assert.equal(cpu.frame[0],BigInt(rounds)*32768n);
    const {forecast}=requests[0];
    if(fixed || !ns) assert.equal(forecast,undefined);
    else {
      assert.equal(ticks,14);
      assert.equal(forecast.costMs,count/8e6);
      assert(Math.abs(forecast.savedMs-rounds*65536*ns*1e-7)<1e-6);
    }
    assert.equal(cpu.run(65536n),65536n);
    assert.equal(requests.length,1);
  }
});

test("a slow first worker job cannot price a small baseline out of automatic promotion", () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc");
  const compiled=createPulmuOptimizer(mod)({tier:"tier1",bytes:input.bytes,entries:[0],
    hints:Uint32Array.of(0),maximum:2n,shared:false,longMode:true});
  for(const explicit of [undefined, 118]) {
    const artifact=Object.freeze({...compiled,compileMs:48});
    const requests=[];
    const pages={promotions:true,observe(_code,_mode,_limit,offer) {
      offer(artifact);
      return {close(){},promote:pc=>requests.push(pc)};
    }};
    const {cpu}=paged(mod,input,{tier:1,warmup:4,pages,follow:"observed",deopt:true,
      promoteAfter:explicit,promotionClock:false});
    const budget=BigInt(explicit ?? 4*8e6);
    assert.equal(cpu.run(budget-2n), budget-2n);
    assert.deepEqual(requests,[]);
    assert.equal(cpu.run(2n),2n);
    assert.deepEqual(requests,[0],String(budget));
    assert.equal(artifact.compileMs,48);
  }
});

test("long-loop promotion compares bounded samples and rolls back only sustained regressions", () => {
  const input=snippet("ffc0 ebfc"), mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const request={bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),maximum:2n,shared:false,longMode:true};
  const original=optimize({...request,tier:"tier1"});
  const promoted=optimize({...request,tier:"tier2"});
  for (const [scale,revert] of [[0.5,false],[1.1,false],[2,true]]) {
    let offer, ticks=0, time=0, cost=0.065536;
    const trials=[];
    const pages={promotions:true,observe(_code,_mode,_maximum,receive) {
      offer=receive;
      receive(original);
      return {close(){},promote(){assert.fail("duplicate promotion");}};
    }};
    const {cpu}=paged(mod,input,{tier:1,warmup:4,pages,follow:"observed",deopt:true,
      trace:true,promoteAfter:2000000,onTrial:t=>trials.push(t),promotionClock(){
        ++ticks;
        // A single large stall during optimized execution is an outlier.
        return time+=ticks===22 ? 10 : cost;
      }});
    const run=()=>assert.equal(cpu.run(65536n),65536n);
    for(let i=0;i<10;++i) run();
    assert.equal(ticks,14);
    offer(promoted);
    cost*=scale;
    for(let i=0;i<10;++i) run();
    assert.equal(trials.length,1);
    assert.equal(trials[0].pc,input.entry);
    assert(Math.abs(trials[0].before-1)<0.001);
    assert(Math.abs(trials[0].after-scale)<0.001);
    assert.equal(trials[0].reverted,revert);
    const usage={};
    assert.equal(cpu.profile(usage).find(e=>e.tier===2).trial.reverted,revert);
    assert.equal(usage.fallbackFunctions,+!revert);
    assert.equal(usage.functions,2);
    assert.equal(usage.called,2);
    assert.equal(cpu.transfers().reverted,Number(revert));
    const before=cpu.counters().tier2Retired;
    offer(promoted);
    run();
    assert.equal(cpu.counters().tier2Retired-before,revert ? 0n : 65536n);
    assert.equal(ticks,28);
    assert.equal(cpu.frame[0],21n*32768n);
  }
});

test("short slices do not call the promotion clock and a flat clock never causes a rollback", () => {
  const input=snippet("ffc0 ebfc"), mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const request={bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),maximum:2n,shared:false,longMode:true};
  let offer,ticks=0;
  const pages={promotions:true,observe(_code,_mode,_maximum,receive) {
    offer=receive;
    receive(optimize({...request,tier:"tier1"}));
    return {close(){},promote(){}};
  }};
  const {cpu}=paged(mod,input,{tier:1,warmup:4,pages,trace:true,promoteAfter:10000000,
    promotionClock(){++ticks; return 0;},onTrial(){assert.fail("no timing evidence");}});
  for (let i=0;i<200;++i) assert.equal(cpu.run(256n),256n);
  assert.equal(ticks,0);
  for (let i=0;i<96;++i) assert.equal(cpu.run(32768n),32768n);
  assert.equal(ticks,128);
  offer(optimize({...request,tier:"tier2"}));
  assert.equal(cpu.run(100000n),100000n);
  assert.equal(cpu.counters().tier2Retired,100000n);
  assert.equal(ticks,128);
});

for (const resumeTier1 of [false,true])
test("a page upgrade of a private join restores the original relocation on a guard miss, one-shot="+resumeTier1, () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  const input = snippet("");
  const [a, b] = [input.start, input.start + 4096n];
  const code = input.bytes = Buffer.alloc(2 * 4096, 0xcc);
  // The two labels have equal offsets, but increment different registers.
  // Enter the CMP directly, bypassing the MOV in a specialized predecessor.
  code.write("b82a000000eb0083f82a750190ffc1ffe3", 0, "hex");
  code.write("b82a000000eb0083f82a750190ffc7ffe2", 4096, "hex");
  const offers = new Map();
  let anchor;
  const baseline = Object.assign((request, receive) => {
    if (request.windows) {
      anchor = request.windows.some(w => w.delta < 0n) ? b : a;
    }
    receive(optimize(request));
  }, {offload:true});
  const pages = {promotions:false, observe(bytes, longMode, maximum, receive, shared, base) {
    offers.set(base, () => receive(optimize({tier:"tier2", bytes, longMode, maximum, shared,
      entries:[0], hints:Uint32Array.of(0, 7, 12, 13)})));
    return {publish(){}, close(){}};
  }};
  const settings = {longMode:true, versionedLocks:true, lock:1024n};
  const {cpu} = paged(mod, input, {...settings, tier:1, warmup:2, follow:"observed",
    trace:true, deopt:true, pages, baseline, resumeTier1});
  const f = cpu.frame;
  f[0] = 42n;
  f[3] = a + 7n;
  f[2] = b + 7n;
  for (const pc of [a, b]) {
    f[PC] = pc + 7n;
    for (let i=0; i<3; ++i) assert.equal(cpu.run(80n), 80n);
  }
  f[3] = b + 7n;
  f[2] = a + 7n;
  f[PC] = a + 7n;
  assert.equal(cpu.run(1000000n), 1000000n);
  assert.equal(cpu.run(10n), 10n);
  cpu.park();
  assert.equal(cpu.transfers().joinsInstalled, 1);
  assert(anchor === a || anchor === b);
  const target = anchor === a ? b : a;
  offers.get(target)();
  const ref = paged(mod, input, {...settings, tier:0, reference:true});
  for (const [n, value] of [[4n, 1n], [4n, 1n], [5n, 42n], [23n, 42n], [42n, 1n]]) {
    f[PC] = target + 7n;
    f[0] = value;
    ref.cpu.frame.set(f);
    const reg = target === a ? 1 : 7, before = f[reg];
    assert.equal(cpu.run(n), ref.run(n));
    assert.deepEqual(f, ref.cpu.frame);
    if (n === 5n) {
      assert.equal(f[reg], before + 1n);
      assert.equal(f[PC], anchor + 7n);
    }
  }
  assert.equal(cpu.transfers().guardRestored, 1);
  assert.equal(cpu.transfers().factAttempts,resumeTier1?2:0);
  assert(cpu.profile().some(r => r.cache === "fallback" && r.pc === target + 7n));
});

// Install a real value-specialized graph over its own baseline. The
// guarded CMP at +7 can be entered independently of the dominating MOV.
// The other page changes guest memory and calls that exact PC.
function factRetry(wide, resumeTier1, {
  original=true,operand="",trace=true,warmup=1000,tail="c3",fromRet=false,
}={}) {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  const input=pathInput(wide,[[0,"b82a000000 eb00 "+operand+" 83f82a 7501 90 "+tail],
    [4096,fromRet?"f0ff03 c3":"f0ff03 e8ffefffff cc"]]);
  const args={entries:[0],maximum:2n,shared:2,longMode:wide};
  const job={...args,bytes:input.bytes.subarray(0,4096),hints:Uint32Array.of(0,7)};
  const first=optimize({...job,tier:"tier1"});
  const second=optimize({...job,tier:"tier2"});
  const caller=optimize({...args,bytes:input.bytes.subarray(4096),tier:"tier1"});
  const installs=[];
  let offer,seen=false;
  const pages={promotions:false,observe(_code,_mode,_limit,receive,_shared,base){
    if(base===input.start && !seen) {
      seen=true;
      offer=receive;
      // Fault injection also covers a bad old binding that refuses
      // the identical assumption. It cannot trigger another lookup.
      receive(original==="refuse"?{...second,tier:1}:original?first:second);
    } else if(base===input.start+4096n) receive(caller);
    return {close(){},publish(){}};
  }};
  const config={longMode:wide,lock:1024n,versionedLocks:true};
  const ref=paged(mod,input,{...config,reference:true});
  const plain=paged(mod,input,{...config,tier:0});
  const jit=paged(mod,input,{...config,tier:1,warmup,pages,trace,resumeTier1,
    onInstall:item=>installs.push(item.tier)});
  const {cpu,space}=jit;
  const initial=cpu.frame.slice();
  assert.equal(jit.run(2n),2n);
  if (original) offer(second);
  jit.run(0n);
  function reset({pc=7,value=1n,fault=false,numeric=false,segmented=false}={}) {
    for(const vm of [plain,ref,jit]) {
      const f=vm.cpu.frame;
      f.set(initial);
      f[PC]=input.start+BigInt(pc);
      f[0]=value;
      f[3]=input.dataBase;
      f[7]=input.dataBase+(fault?4095n:0n);
      vm.data.fill(0,98304,102400);
      const data=new DataView(vm.data.buffer),sp=Number(98304n+input.sp-input.dataBase);
      data.setBigUint64(sp,input.start+4104n,true);
      if(segmented) f[DATA_BASES+3]=16n;
      if(numeric) {
        f[FCW]=0x7fn;
        f[FSW]=0x20n;
        f[FTW]=0xffffn;
        data.setUint32(98304,0x7fc00001,true);
      }
      if(fromRet && pc===4096) {
        f[4]-=wide?8n:4n;
        if(wide) data.setBigUint64(sp-8,input.start+7n,true);
        else data.setUint32(sp-4,Number(input.start+7n),true);
      }
    }
  }
  function check(n,options={}) {
    reset(options);
    const count=ref.run(n);
    assert.equal(plain.run(n),count);
    let prefix;
    if (options.chain) {
      const epoch=space.epoch();
      prefix=cpu.warmChain(0n,n,epoch,cpu.frame[PC]);
      assert.equal(cpu.frame[STOP],25n);
      assert.equal(cpu.frame[PC],input.start+7n);
      if(options.replace) offer({...first,rank:3});
      assert.equal(cpu.run(n,prefix,epoch),count);
    } else assert.equal(jit.run(n),count);
    for(const vm of [jit,plain]) {
      assert.deepEqual(vm.cpu.frame,ref.cpu.frame);
      assert.deepEqual(vm.data.subarray(98304,102400),ref.data.subarray(98304,102400));
      assert.equal(new BigUint64Array(vm.data.buffer,1024,1)[0]&1n,0n);
    }
    return prefix;
  }
  return {cpu,space,jit,reset,check,installs,input,ref,plain};
}

test("a one-shot Tier 1 exit keeps the default entry and accounts each retired instruction once",()=>{
  for(const wide of [false,true]) for(const resume of [false,true]) {
    const {cpu,check,installs}=factRetry(wide,resume);
    const before=cpu.counters();
    for(const n of [0n,1n,2n]) check(n);
    const short=cpu.transfers();
    assert.equal(short.factExits,2);
    assert.equal(short.factShort,Number(resume));
    assert.equal(short.factAttempts,Number(resume));
    assert.equal(short.factRetired,Number(resume)*2);
    assert.equal(cpu.counters().tier2Retired,before.tier2Retired);
    check(2n,{value:42n});
    assert.equal(cpu.counters().tier2Retired-before.tier2Retired,2n);
    for(let i=3n;i<9n;++i) check(i);
    const stats=cpu.transfers();
    assert.equal(stats.factExits,8);
    assert.equal(stats.factAttempts,resume?7:0);
    assert.equal(stats.guardRestored,0);
    assert.equal(stats.guardRecompiled,0);
    assert.deepEqual(installs.slice(0,2),[1,2]);
    const rows=cpu.profile();
    assert.equal(rows.reduce((sum,r)=>sum+r.retired,0n),cpu.counters().retired);
    assert.equal(rows.reduce((sum,r)=>sum+r.calls,0n),cpu.counters().calls);
    assert.equal(rows.filter(r=>r.tier===2).reduce((sum,r)=>sum+r.misses,0n),8n);
  }
});

test("a one-shot Tier 1 exit after a locked update and CALL resumes the callee only once",()=>{
  for(const wide of [false,true]) for(const trace of [false,true]) {
    const {cpu,jit,check}=factRetry(wide,true,{trace});
    check(2n,{pc:4096});
    // Warm native handback is deliberately disabled under tracing.
    const n=check(12n,{pc:4096,chain:!trace});
    if (!trace) assert.equal(n,2n);
    assert.equal(jit.getData(0),1);
    assert.equal(cpu.frame[STOP],11n);
    if(trace) {
      assert.equal(cpu.transfers().factAttempts,1);
      // Only CMP/JNE belong to the retained entry. RET and the
      // caller's INT3 are reached by ordinary dispatch afterwards.
      assert.equal(cpu.transfers().factRetired,2);
    }
  }
});

test("a refused one-shot Tier 1 exit replays only the uncommitted memory access",()=>{
  for(const wide of [false,true]) for(const committed of [false,true]) {
    const {cpu,jit,check}=factRetry(wide,true,{operand:(committed?"ff03 ":"")+"8b17"});
    check(12n,{fault:true});
    assert.equal(cpu.frame[STOP],7n);
    assert.equal(jit.getData(0),Number(committed));
    const stats=cpu.transfers();
    assert.equal(stats.factAttempts,1);
    assert.equal(stats.factStalled,Number(!committed));
    assert.equal(stats.factAgain,1);
    assert.equal(stats.factRetired,Number(committed));
    assert.equal(stats.splitExits,1);
    assert.equal(stats.splitRecompiled,0);
  }
});

test("a one-shot Tier 1 exit never retries a shared segment, page or x87 condition",()=>{
  const segments=factRetry(false,true);
  segments.check(2n,{segmented:true});
  assert.equal(segments.cpu.transfers().factAvailable,1);
  assert.equal(segments.cpu.transfers().factAttempts,0);
  for(const wide of [false,true]) {
    const split=factRetry(wide,true,{operand:"8b17"});
    split.check(8n,{value:42n,fault:true});
    assert.equal(split.cpu.transfers().splitExits,1);
    assert.equal(split.cpu.transfers().factAttempts,0);
    const x87=factRetry(wide,true,{operand:"d903 d95b10"});
    x87.check(4n,{value:42n,numeric:true});
    assert.equal(x87.cpu.transfers().x87Exits,1);
    assert.equal(x87.cpu.transfers().factAttempts,0);
  }
});

test("a one-shot Tier 1 exit after RET respects both return slots and a pending replacement",()=>{
  for(const wide of [false,true]) for(const replace of [false,true]) {
    const {cpu,jit,check,installs}=factRetry(wide,true,{fromRet:true,trace:false});
    check(2n,{pc:4096});
    assert.equal(check(12n,{pc:4096,chain:true,replace}),2n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal(jit.getData(0),1);
    assert.equal(cpu.counters().repairs,0n);
    assert.deepEqual(installs,replace?[1,2,1,1]:[1,2,1]);
  }
});

test("a one-shot Tier 1 exit never cycles through a refused binding",()=>{
  for(const wide of [false,true]) {
    const {cpu,check}=factRetry(wide,true,{original:"refuse"});
    check(3n);
    const stats=cpu.transfers();
    assert.equal(stats.factAttempts,1);
    assert.equal(stats.factStalled,1);
    assert.equal(stats.factAgain,1);
    assert.equal(stats.factRetired,0);
    assert.equal(stats.guardRetired,2);
    assert.equal(stats.guardRestored,0);
    const loop=factRetry(wide,true,{tail:"ebf8"});
    loop.check(24n);
    const visits=loop.cpu.transfers();
    assert.equal(visits.factAttempts,8);
    assert.equal(visits.factRetired,16);
    assert.equal(visits.factStalled,0);
  }
});

test("a one-shot Tier 1 exit delivers SYSCALL or CPUID and the following trap exactly once",()=>{
  for(const wide of [false,true]) for(const resume of [false,true]) {
    const {cpu,ref,plain,jit,check}=factRetry(wide,resume,{operand:"ff03",tail:wide?"0f05 cc":"0fa2 cc"});
    check(12n);
    assert.equal(cpu.frame[STOP],wide?12n:16n);
    assert.equal(cpu.transfers().factAttempts,Number(resume));
    for(const vm of [ref,plain,jit]) {
      assert.equal(vm.run(1n),1n);
      assert.equal(vm.cpu.frame[STOP],11n);
      assert.equal(vm.getData(0),1);
      assert.deepEqual(vm.cpu.frame,ref.cpu.frame);
    }
  }
});

test("a pending zero-progress guard returns a spent quantum without consulting an entry",()=>{
  for(const wide of [false,true]) {
    const {cpu,space,reset,input}=factRetry(wide,true,{trace:false});
    reset();
    const epoch=space.epoch(),before=cpu.frame.slice();
    assert.equal(cpu.warmChain(0n,8n,epoch,input.start+7n),0n);
    assert.equal(cpu.frame[STOP],25n);
    assert.equal(cpu.run(0n,0n,epoch),0n);
    assert.deepEqual(cpu.frame,before);
    assert.equal(cpu.counters().misses,0n);
  }
});

test("a one-shot Tier 1 exit requires a current public binding and preserves the separate repair threshold",()=>{
  for(const wide of [false,true]) {
    const missing=factRetry(wide,true,{original:false});
    missing.check(8n);
    assert.equal(missing.cpu.transfers().factAttempts,0);
    const repeated=factRetry(wide,true,{warmup:2});
    repeated.check(2n);
    assert.equal(repeated.cpu.counters().repairs,0n);
    repeated.check(2n);
    repeated.check(2n);
    const stats=repeated.cpu.transfers();
    assert.equal(stats.factAttempts,2);
    assert.equal(stats.guardRestored,1);
    const {cpu,jit,space,input,reset}=factRetry(wide,true,{trace:false});
    reset();
    const epoch=space.epoch();
    assert.equal(cpu.warmChain(0n,8n,epoch,cpu.frame[PC]),0n);
    assert.equal(cpu.frame[STOP],25n);
    jit.data[32768+7]=0xcc;
    space.map(input.start,32768n,5);
    assert.equal(cpu.run(8n,0n,epoch),1n);
    assert.equal(cpu.frame[PC],input.start+8n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal(cpu.counters().misses,0n);
  }
});

test("a failed Tier 2 guard reuses its old baseline and leaves the specialized caller intact", () => {
  const input=snippet("b82a000000 eb00 83f82a 7501 90 ffc9 75fc cc");
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  const request={bytes:input.bytes,entries:[0],hints:Uint32Array.of(0,7,12,13,17),
    maximum:2n,shared:true,longMode:true};
  const original=optimize({...request,tier:"tier1"});
  const promoted=optimize({...request,tier:"tier2"});
  const installs=[];
  let offer;
  const pages={observe(_code,_mode,_maximum,receive){
    offer=receive;
    receive(original);
    return {close(){},publish(){assert.fail("published a fallback");}};
  }};
  const ref=paged(mod,input,{tier:0,lock:1024n});
  const jit=paged(mod,input,{tier:1,warmup:2,trace:true,pages,lock:1024n,onInstall:e=>installs.push(e.tier)});
  const initial=jit.cpu.frame.slice();
  function trial(entry,value) {
    for (const {cpu} of [ref,jit]) {
      cpu.frame.set(initial);
      cpu.frame[PC]+=BigInt(entry);
      cpu.frame[0]=BigInt(value);
      cpu.frame[1]=20n;
    }
    assert.equal(jit.run(100n),ref.run(100n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  trial(0,1);
  offer(promoted);
  trial(7,1);
  trial(7,2);
  assert.equal(jit.cpu.counters().repairs,1n);
  assert.equal(jit.cpu.transfers().guardRestored,1);
  assert.equal(jit.cpu.transfers().guardRecompiled,0);
  assert.equal(jit.cpu.transfers().guardCompileMs,0);
  offer(promoted);
  jit.cpu.park();
  trial(7,3);
  assert.deepEqual(installs,[1,2]);
  assert(jit.cpu.profile().some(e=>e.cache==="fallback" && e.pc===input.start+7n));
  assert.equal(jit.cpu.counters().misses,2n);
  const before=jit.cpu.counters().tier2Retired;
  trial(0,0);
  assert(jit.cpu.counters().tier2Retired>before);
});

test("loop preheaders recompute on reentry and never move loads, stores or faults", () => {
  const mod=modules[1][1];
  for (const hex of [
    // LEA is invariant. Both references to [rbx+4] must observe each iteration.
    "488d74bf07 8b4304 01f0 894304 ffc9 75ef cc",
    // The second access faults after a variable number of completed iterations.
    "8b4304 8b5308 4883c304 ffc9 75f2 cc",
    // A rotate and a flag-producing subtraction, with a loop-carried count.
    "4889f8 48c1c00d 4801c2 ffc9 75f2 cc",
  ]) {
    const input=snippet(hex);
    const ref=paged(mod,input,{tier:0,lock:1024n});
    const jit=paged(mod,input,{tier:3,deopt:true,warmup:1,lock:1024n,trace:true});
    const initial=ref.cpu.frame.slice();
    for (const offset of [0,4076,4088,4090]) for (let n=44n;n>0n;--n) {
      for (const vm of [ref,jit]) {
        vm.cpu.frame.set(initial);
        vm.cpu.frame[1]=6n;
        vm.cpu.frame[3]=input.dataBase+BigInt(offset);
        vm.cpu.frame[7]=n*0x102030405060708n;
        vm.data.fill(0x73,98304,102400);
      }
      const tag=[hex,offset,n].join(" ");
      assert.equal(jit.run(n),ref.run(n),tag);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,tag);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),tag);
    }
    assert(jit.cpu.profile().some(e=>e.tier===3),hex);
  }
});

test("guard misses leave the next hot loop compiled and repair only the mismatched entry", () => {
  // mov eax,42 / jmp test / cmp eax,42 / jne loop / nop / dec ecx / jne loop / int3
  const input=snippet("b82a000000 eb00 83f82a 7501 90 ffc9 75fc cc");
  const mod=modules[1][1], compiler=new Compiler(mod);
  compiler.load(input.bytes,input.start);
  const wasm=compiler.compile([input.start],2n,{tier:3,paged:true,shared:true,relocate:true,deopt:true});
  const artifact={module:new WebAssembly.Module(wasm),tier:3,deopt:true,
    starts:compiler.blocks().map(k=>Number(k-input.start))};
  let offer;
  const pages={observe(_code,_mode,_maximum,receive) {
    offer=receive;
    receive(artifact);
    return {close(){},publish(){assert.fail("local guard repair was published");}};
  }};
  const ref=paged(mod,input,{tier:0,lock:1024n});
  const jit=paged(mod,input,{tier:1,warmup:2,trace:true,pages,lock:1024n});
  const initial=jit.cpu.frame.slice();
  function trial(offset,value,budget) {
    for (const vm of [ref,jit]) {
      vm.cpu.frame.set(initial);
      vm.cpu.frame[0]=value;
      vm.cpu.frame[1]=200n;
      vm.cpu.frame[PC]+=BigInt(offset);
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  trial(7,1n,500n);
  assert(jit.cpu.counters().precompiledRetired>=400n);
  assert.equal(jit.cpu.counters().repairs,0n);
  trial(7,2n,500n);
  assert.equal(jit.cpu.counters().repairs,1n);
  offer(artifact);
  trial(7,3n,500n);
  trial(7,42n,500n);
  assert.equal(jit.cpu.counters().misses,2n);
  assert.equal(jit.cpu.profile().reduce((n,e)=>n+e.misses,0n),2n);
  const before=jit.cpu.counters().precompiledRetired;
  trial(0,0n,500n);
  assert.equal(jit.cpu.counters().precompiledRetired-before,406n);
  for (let i=0;i<8;++i) trial(0,0n,1n);
  assert(jit.cpu.counters().shortBudget>0n);
  assert.equal(jit.cpu.counters().repairs,1n);
  const stats=jit.cpu.transfers();
  assert.equal(stats.budgetExits,Number(jit.cpu.counters().shortBudget));
  assert(stats.budgetRetired>=8);
  assert.equal(stats.guardExits,2);
  assert.equal(stats.guardEligible,2);
  assert.equal(stats.guardRecompiled,1);
  assert.equal(stats.guardRestored,0);
  assert.equal(stats.splitExits,0);
  assert(stats.guardRetryMs>=0 && stats.guardCompileMs>=0);
});

test("profile instances stay stable when unused earlier DLL entries start running", () => {
  const input=snippet("cc cc cc"), mod=modules[1][1], compiler=new Compiler(mod);
  compiler.load(input.bytes,input.start);
  const bytes=compiler.compile([input.start,input.start+1n,input.start+2n],2n,
    {tier:3,paged:true,shared:true,relocate:true,deopt:true});
  const pages={observe(code,mode,max,offer) {
    offer({tier:3,module:new WebAssembly.Module(bytes),starts:[0,1,2],deopt:true,wasmBytes:bytes.length});
    return {close(){}};
  }};
  const {cpu}=paged(mod,input,{tier:1,lock:1024n,warmup:1,trace:true,pages});
  cpu.frame[PC]+=2n;
  assert.equal(cpu.run(1n),1n);
  const usage={};
  assert.deepEqual(cpu.profile(usage).map(e=>e.instance),[2]);
  const body=e=>[e.bodyId,e.links,e.linkIndex,e.bodyBytes];
  assert.deepEqual(cpu.profile().map(body),[[0,3,2,bytes.length]]);
  assert.equal(usage.entries,3);
  assert.equal(usage.entered,1);
  assert.equal(usage.functions,1);
  assert.equal(usage.called,1);
  assert.equal(usage.wasmBytes,bytes.length);
  assert.equal(usage.liveBytes,bytes.length);
  assert.equal(usage.calledBytes,bytes.length);
  assert.equal(usage.unknownSizes,0);
  assert.equal(usage.snapshotBytes,4096);
  assert(usage.engineBytes>0 && usage.engineBytes%65536===0);
  assert(!("body" in cpu.profile()[0]));
  cpu.frame[PC]=input.start;
  assert.equal(cpu.run(1n),1n);
  assert.deepEqual(cpu.profile().map(e=>e.instance),[0,2]);
  assert.deepEqual(cpu.profile().map(body),[[0,3,0,bytes.length],[0,3,2,bytes.length]]);
  cpu.invalidate();
  const stale={};
  cpu.profile(stale);
  assert.equal(stale.entered,2);
  assert.equal(stale.liveBytes,0);
  assert.equal(stale.snapshotBytes,0);
  assert(stale.engineBytes>=usage.engineBytes);
  assert.equal(stale.wasmBytes,bytes.length);
});

test("dense AOT links handle bit boundaries, overlapping modules, cold jumps and local repairs", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const input=snippet("b82a000000 eb00 83f82a 7501 cc cc");
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-input.bytes.length,0xcc)]);
  input.bytes[512]=0xe9;
  input.bytes.writeInt32LE(4095-517,513);
  function artifact(offsets) {
    compiler.load(input.bytes,input.start);
    const wasm=compiler.compile(offsets.map(i=>input.start+BigInt(i)),2n,
      {tier:3,shared:true,paged:true,deopt:true,relocate:true});
    return {tier:3,module:new WebAssembly.Module(wasm),deopt:true,
      starts:compiler.blocks().map(pc=>Number(pc-input.start))};
  }
  const first=artifact([0,31,32,63,64,127,128,191,192,255,256,1023,1024,2047,2048,4095]);
  const second=artifact([64,...Array.from({length:16},(_,i)=>3000+i)]);
  const publications=[];
  const pages={observe(code,_mode,_max,offer) {
    if (code[31]===0xcc) { offer(first); offer(second); }
    return {close(){},publish(m){publications.push(m.starts);}};
  }};
  const {cpu,space}=paged(mod,input,{tier:1,warmup:2,lock:1024n,pages});
  function enter(offset,n,exit) {
    cpu.frame[PC]=input.start+BigInt(offset);
    assert.equal(cpu.run(16n),BigInt(n));
    assert.equal(cpu.frame[PC],input.start+BigInt(exit));
    assert.equal(cpu.frame[STOP],11n);
  }
  // Do not invoke a large module for a one-shot call. The first hot
  // entry links the whole page, including the colder starting offsets.
  for (const offset of [31,3000,31,3000]) enter(offset,1,offset+1);
  assert.equal(cpu.residency().entries,0);
  enter(31,1,32);
  assert.equal(cpu.residency().entries,first.starts.length);
  enter(3000,1,3001);
  assert.deepEqual(publications,[]);
  cpu.park();
  for (const offset of [...first.starts,...second.starts]) {
    if (offset>10) enter(offset,1,offset+1);
  }
  const total=new Set([...first.starts,...second.starts]).size;
  assert.deepEqual(cpu.residency(),{snapshots:1,images:0,steps:0,visits:total,entries:total});
  for(let i=0;i<3;++i) enter(512,2,4096);
  assert.deepEqual(publications,[[512]]);
  for(let i=0;i<3;++i) { cpu.frame[0]=1n; enter(7,3,14); }
  assert.equal(cpu.counters().repairs,1n);
  assert.equal(cpu.counters().misses,2n);
  assert.equal(cpu.residency().entries,total+1);
  enter(0,5,13);
  cpu.trimCold();
  cpu.park();
  assert.equal(cpu.residency().images,0);
  enter(4095,1,4096);
  space.map(0x5000n,4096n,3);
  space.write(0x501fn,Uint8Array.of(0x90));
  enter(31,2,33);
  assert.equal(cpu.residency().entries,0);
});

test("only direct predecessors bypass entry predicates on a compiled page", () => {
  const input=snippet("b82a000000 eb00 83f82a 7501 cc cc");
  const mod=modules[1][1], compiler=new Compiler(mod);
  compiler.load(input.bytes,input.start);
  const bytes=compiler.compile([input.start],2n,{tier:3,paged:true,shared:true,deopt:true});
  const {cpu,space}=paged(mod,input,{tier:0,lock:1024n});
  const run=new WebAssembly.Instance(new WebAssembly.Module(bytes),
    {env:{memory:space.memory,page:space.page}}).exports.f;
  cpu.frame[PC]+=7n;
  cpu.frame[0]=5n;
  assert.equal(run(0n,input.start,0n,0n,6n),0n);
  assert.equal(cpu.frame[STOP],25n);
  assert.equal(cpu.frame[PC],input.start+7n);
  assert.equal(cpu.frame[0],5n);
  cpu.frame[0]=42n;
  assert.equal(run(0n,input.start,0n,0n,6n),3n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.frame[PC],input.start+13n);
});

test("private memory versions preserve aliasing, stack slots, guards and every intermediate budget", () => {
  const cases = [
    "50 51 5a 5e",                         // two stack values
    "488903 895308 0fb74b05",             // disjoint overwrite
    "488903 895307 488b0b",               // overlaps one byte
    "488903 8912 488b0b",                 // may alias through RDX
    "488903 4889d3 488b0b",               // address redefinition
    "488903 4831c0 488b0b",               // source redefinition
    "488903 4889c7 4831c0 488b0b",        // source still live via RDI
    "c7032a000000 31c0 8b0b",
    "8903 4889d9 0fb65102",
    "488b03 488b0b",
    "488903 488b4b01",
    "488903 0faef0 488b0b",
    "488903 488703 488b0b",
    "488903 eb00 488b0b",
  ];
  for(const [,mod] of modules) for(const op of cases) {
    const input=snippet(op+" cc");
    const primary=translated(mod,input,{tier:2});
    const baseline=translated(mod,input,{tier:1,shared:true});
    const frame=primary.frame.slice();
    for(const offset of [0n,4092n,4088n]) for(let limit=1n;limit<=6n;++limit) {
      for(const vm of [primary,baseline]) {
        vm.frame.set(frame);
        vm.data.fill(0x77);
        vm.put(0,0x8102030405060780n);
        vm.put(1,0xabcdefed12345678n);
        vm.put(2,input.dataBase+3n);
        vm.put(3,input.dataBase+offset);
      }
      const tag=[op,offset,limit].join(" ");
      assert.equal(primary.run(limit),baseline.run(limit),tag);
      assert.deepEqual(primary.frame,baseline.frame,tag);
      assert.deepEqual(primary.data,baseline.data,tag);
    }
  }
});

test("the Wasm import enforces private memory for forwarded loads even without a lock", () => {
  const input=snippet("488903 488b0b cc");
  const compiler=new Compiler(modules[1][1]);
  function module(privateMemory) {
    compiler.load(input.bytes,input.entry);
    return new WebAssembly.Module(compiler.compile([input.entry],1n,{tier:2,privateMemory}));
  }
  const shared=new WebAssembly.Memory({address:"i64",initial:1n,maximum:1n,shared:true});
  const env={memory:shared};
  assert.doesNotThrow(()=>new WebAssembly.Instance(module(false),{env}));
  assert.throws(()=>new WebAssembly.Instance(module(true),{env}),WebAssembly.LinkError);
});

test("single-page proofs never mask permissions, unknown offsets or entry into a suffix", () => {
  const input=snippet("4883e3f0 8b03 f30f6f03 8b530d cc");
  const ref=paged(modules[1][1],input,{tier:0,lock:1024n});
  const jit=paged(modules[1][1],input,{tier:3,lock:1024n});
  const before=ref.cpu.frame.slice();
  const next=input.dataBase+4096n;
  function trial(offset,address,limit) {
    for(const vm of [ref,jit]) {
      const frame=vm.cpu.frame;
      frame.set(before);
      frame[PC]+=offset;
      frame[3]=address;
      vm.data.fill(0xa5,98304,98304+4096);
    }
    assert.equal(jit.run(limit),ref.run(limit));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  for(let n=1n;n<6n;++n) trial(0n,next-1n,n);
  assert.equal(jit.cpu.frame[PC],input.entry+10n);
  assert.equal(jit.cpu.frame[FAULT],next);
  trial(4n,next-1n,2n);
  assert.equal(jit.cpu.frame[PC],input.entry+4n);
  assert.equal(jit.cpu.frame[FAULT],next);
  for(const vm of [ref,jit]) vm.space.map(next,32768n,3);
  trial(4n,next-1n,4n);
  assert.equal(jit.cpu.frame[0],0xa5n);
  for(const vm of [ref,jit]) vm.space.unmap(input.dataBase);
  trial(0n,next-1n,4n);
  assert.equal(jit.cpu.frame[FAULT],next-16n);
  assert.equal(jit.cpu.frame[STOP],7n);
});

test("packaging releases only unused compiler memory and preserves used memories", () => {
  const empty = Buffer.from("0061736d01000000", "hex");
  const memory = Buffer.concat([empty, Buffer.from("0503010001", "hex")]);
  const exported = Buffer.concat([memory, Buffer.from("070501016d0200", "hex")]);
  const initialized = Buffer.concat([memory, Buffer.from("0b07010041000b012a", "hex")]);
  assert.deepEqual(omitUnusedMemory(memory), empty);
  for (const image of [empty, exported, initialized]) {
    assert(WebAssembly.validate(image));
    assert.deepEqual(omitUnusedMemory(image), image);
  }
});

function snippet(hex) {
  const start = 0x140001000n, dataBase = 0x400000000n;
  return { start, entry: start, bytes: Buffer.from(hex.replaceAll(" ", ""), "hex"),
    sp: dataBase + 0xff8n, dataBase, data: Buffer.alloc(4096) };
}

// Compare individual instructions with the test-only interpreter. Fixed
// checkpoints also catch errors shared by the lifter and all four tiers.
function reference(input) {
  const {cpu,space}=paged(modules[1][1],input,{reference:true,lock:1024n});
  const frame=cpu.frame,regs=new BigUint64Array(21),xmm=new BigUint64Array(64);
  // Match the reset state used by the flat CPUs and the PE oracle.
  frame[MXCSR] = 0x1f80n;
  frame[FCW] = 0x37fn;
  frame[FTW] = 0xffffn;
  const pages=[];
  for (let i = 0; i < input.data.length; i += 4096) {
    const offset = space.page(input.dataBase + BigInt(i), 1);
    assert.notEqual(offset, -1n);
    pages.push(new Uint8Array(space.memory.buffer, Number(offset & ~4095n), 4096));
  }
  function save() {
    regs.set(frame.subarray(0,17));
    regs[17]=readFlags(frame);
    regs[19]=frame[24];
    regs[20]=frame[25];
    for (let i=0;i<32;i++) xmm[(i>>1)*4+(i&1)]=frame[26+i];
  }
  save();
  function interpret(n) {
    frame.set(regs.subarray(0,17));
    writeFlags(frame,regs[17]);
    frame[24]=regs[19];
    frame[25]=regs[20];
    for (let i=0;i<32;i++) frame[26+i]=xmm[(i>>1)*4+(i&1)];
    const retired=cpu.run(BigInt(n));
    save();
    return Number(retired);
  }
  return {interpret,regs,xmm,pages};
}

test("mixed-mode LOCK XADD returns each prior value exactly once across Tier 0 through 3", {timeout:30000}, async t => {
  // The guest stores every value in a thread-private page. Duplicates
  // and omissions can cancel in the aggregate sum checked below.
  const code=Buffer.from("ba01000000f00fc113891783c704ffc975ee","hex");
  for (const [variable,first] of [[0n,0x7ffff800],[4094n,0xfffff900]]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const iterations=1024n,ready=4608;
    const gate=new Int32Array(memory.buffer,ready,1);
    const bytes=new Uint8Array(memory.buffer),data=new DataView(memory.buffer);
    bytes.set(code,16384);
    const counter=8192+Number(variable);
    data.setUint32(counter,first,true);
    bytes.fill(0x55,20480,36864);
    const workers=[0,1,2,3].map(tier=>{
      const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
        workerData:{compiler:modules[1][1],memory,ready,iterations,tier,variable,
          frame:BigInt(tier*1024),base:0x500000n,offset:8192n,lock:4096n,lockMask:192n,
          longMode:(tier%2===0)===(variable===0n),versionedLocks:true,
          tickets:BigInt(20480+tier*4096),perIteration:6n},
      });
      t.after(()=>worker.terminate());
      return worker;
    });
    const started=await Promise.all(workers.map(worker=>once(worker,"message")));
    assert(started.every(([message])=>message==="ready"));
    const done=Promise.all(workers.map(worker=>once(worker,"message")));
    Atomics.store(gate,0,1);
    Atomics.notify(gate,0);
    for (const [[retired,,reason]] of await done) {
      assert.equal(retired,6n*iterations);
      assert.equal(reason,0n);
    }
    const total=workers.length*Number(iterations);
    assert.equal(data.getUint32(counter,true),(first+total)>>>0);
    const seen=new Uint8Array(total);
    for (const value of new Uint32Array(memory.buffer,20480,total)) {
      const ticket=(value-first)>>>0;
      assert(ticket<total);
      assert.equal(seen[ticket],0);
      seen[ticket]=1;
    }
    assert(seen.every(Boolean));
    for (let p=4096;p<4352;p+=64) assert.equal(data.getBigUint64(p,true)&1n,0n);
  }
});

test("four threads exchange and add on aligned and split addresses across CPU tiers", { timeout: 30000 }, async t => {
  const loop = snippet("b801000000 f0480fc103 4801c2 ffc9 75ef");
  const compiler = new Compiler(modules[0][1]);
  compiler.load(loop.bytes, loop.start);
  for (const variable of [0n, 4093n]) {
    const tier = variable ? 2 : 1;
    const module = new WebAssembly.Module(compiler.compile([loop.start], 1n, { shared: true, tier }));
    const memory = new WebAssembly.Memory({ initial: 1n, maximum: 1n, address: "i64", shared: true });
    const iterations = 30000n, lock = 4096n, ready = 4100, offset = 8192n;
    const gate = new Int32Array(memory.buffer, ready, 1);
    new Uint8Array(memory.buffer, 16384).set(loop.bytes);
    const workers = Array.from({ length: 4 }, (_, i) => {
      const worker = new Worker(new URL("./pulmu-moonbit-worker.mjs", import.meta.url), {
        workerData: { module, memory, frame: BigInt(i * 1024), iterations, variable, base: loop.dataBase, offset, lock, ready,
          compiler: i < 2 ? modules[1][1] : undefined, tier: i === 0 ? 0 : tier },
      });
      t.after(() => worker.terminate());
      return worker;
    });
    const started = await Promise.all(workers.map(worker => once(worker, "message")));
    assert.ok(started.every(([message]) => message === "ready"));
    const done = Promise.all(workers.map(worker => once(worker, "message")));
    Atomics.store(gate, 0, 1);
    Atomics.notify(gate, 0);
    let sum = 0n;
    for (const [[retired, partial, reason]] of await done) {
      assert.equal(retired, 5n * iterations);
      assert.equal(reason, 0n);
      sum += partial;
    }
    const total = 4n * iterations;
    assert.equal(new DataView(memory.buffer).getBigUint64(Number(offset + variable), true), total);
    assert.equal(sum, total * (total - 1n) / 2n);
    assert.equal(Atomics.load(new Int32Array(memory.buffer, Number(lock), 1), 0), 0);
  }
});

for (const versionedLocks of [false,true]) test("page stripes order reversed mappings, share alias locks and coalesce collisions, versioned="+versionedLocks, {timeout:30000}, async t => {
  const loop=snippet("b801000000 f0480fc103 4801c2 ffc9 75ef");
  const iterations=15000n,lock=4096n,ready=4100;
  for (const variant of ["alias","reverse","collision"]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const bytes=new Uint8Array(memory.buffer);
    bytes.set(loop.bytes,16384);
    const gate=new Int32Array(memory.buffer,ready,1);
    const words=new Int32Array(memory.buffer,Number(lock),64);
    const pages=variant==="collision" ? [8192n,24576n] : [8192n,12288n];
    // The first stripe is unrelated. No CPU may wait for or clear it.
    words[0]=1;
    const workers=[0,1,2,2].map((tier,i)=>{
      const [offset,second]=variant==="reverse" && i%2 ? pages.toReversed() : pages;
      const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
        workerData:{memory,compiler:modules[1][1],frame:BigInt(i*1024),iterations,variable:4093n,
          base:loop.dataBase+BigInt(i)*65536n,offset,second,lock,lockMask:192n,ready,tier,versionedLocks},
      });
      t.after(()=>worker.terminate());
      return worker;
    });
    await Promise.all(workers.map(worker=>once(worker,"message")));
    const done=Promise.all(workers.map(worker=>once(worker,"message")));
    Atomics.store(gate,0,1);
    Atomics.notify(gate,0);
    const sums=[0n,0n];
    for (const [i,[[n,sum,stop]]] of (await done).entries()) {
      assert.equal(n,5n*iterations);
      assert.equal(stop,0n);
      sums[variant==="reverse" ? i%2 : 0]+=sum;
    }
    assert.equal(words[0],1);
    assert.equal((words[16]|words[32]|words[48]) & (versionedLocks ? 1 : -1),0);
    if (versionedLocks) assert(words[32]>0);
    for (const which of [0,1]) {
      const count=(variant==="reverse" ? 2n : which ? 0n : 4n)*iterations;
      const [a,b]=which ? pages.toReversed() : pages;
      const result=Buffer.concat([bytes.slice(Number(a)+4093,Number(a)+4096),bytes.slice(Number(b),Number(b)+5)]);
      assert.equal(result.readBigUInt64LE(),count,variant);
      assert.equal(sums[which],count*(count-1n)/2n);
    }
  }
});

function cacheTranslation(words,start,va,host,access,lock,mask) {
  const slot=Number(((va>>12n)^(va>>18n))&63n);
  words[start+slot]=va|BigInt(access);
  words[start+64+slot]=host;
  words[start+128+slot]=lock+(((host>>6n)^(host>>14n))&mask);
}

test("both compiler targets package a single independent execution module",()=>{
  for (const [target, compiler] of modules) {
    const execution=Compiler.execution(compiler);
    assert.equal(Compiler.execution(compiler),execution);
    assert.deepEqual(WebAssembly.Module.imports(compiler),[]);
    const imports=WebAssembly.Module.imports(execution);
    assert(imports.every(i=>i.module==="env"));
    assert.deepEqual(imports.filter(i=>i.kind==="memory").map(i=>i.name),["memory"]);
    const names=mod=>WebAssembly.Module.exports(mod).map(e=>e.name);
    const symbols=names(execution);
    for (const key of ["compile","connectProfile","sealWorker","templateBinding"]) {
      assert(names(compiler).includes(key),key);
      assert(!symbols.includes(key),key);
    }
    for (const key of ["runWarm","runChain","runPage","probeCode","cpuProbe","m3","m7","f","state","readProfile"]) {
      assert(symbols.includes(key),key);
      assert(!names(compiler).includes(key),key);
    }
    for (const key of ["buildTier0","buildAdapter","connectTier0","adapter","restore","save","run","begin"]) {
      assert(!symbols.includes(key),key);
      assert(!names(compiler).includes(key),key);
    }
    const ref=referenceModule(target);
    assert(names(ref).includes("run") && !names(ref).includes("compile"));
    assert.equal(WebAssembly.Module.customSections(ref,"pulmu.execution").length,0);
    assert.throws(()=>Compiler.execution(ref),/one Pulmu execution module/);
  }
});

test("a live lease covers whole push and pop groups only until a service call", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,16,32,48], code=Buffer.alloc(64,0xcc);
  // Keep the four roots independent. A connected Tier 2 path can
  // fuse several blocks under its own stripe before grouping.
  for (const at of starts) code.write("5051525b5e5feb"+(56-at).toString(16).padStart(2,"0"),at,"hex");
  for (const tier of [1,2]) {
    compiler.load(code,pc,false);
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),1n,{
      tier,paged:true,relocate:true,deopt:true,shared:2,hints:Uint32Array.from(starts),
    }));
    preparePulmuEntry(module);
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const words=new BigUint64Array(memory.buffer), f=words.subarray(0,128);
    const va=0x34000n, host=8192n, lock=1024n;
    const index=new Uint32Array(memory.buffer,16384,1024);
    const calls=[];
    let missing;
    const env={memory,tagOffset:2048,lowPages:16384n,page(address,access){
      assert.equal(words[128]&1n,0n);
      calls.push([address,access]);
      env.leaseTags.value=0;
      return missing;
    }};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const run=new WebAssembly.Instance(module,{env}).exports.f;
    function enter(rights,lease=true,off=128n,service=host) {
      f.fill(0n);
      f.set([11n,22n,33n,0n,va+off]);
      f[PC]=pc;
      f[LOCK]=lock;
      words.fill(0n,1024,1536);
      words[128]=0n;
      cacheTranslation(words,256,va,host,rights,lock,0n);
      index[Number(va>>12n)]=rights===3?Number(host>>12n):0;
      calls.length=0;
      missing=service;
      env.leaseTags.value=lease?2048:0;
      const n=run(0n,pc,0n,0n,8n);
      assert.equal(words[128]&1n,0n);
      return [n,f[STOP],words[128]];
    }
    assert.deepEqual(enter(3),[7n,1n,0n]);
    assert.deepEqual([...f.slice(3,8)],[33n,va+128n,0n,22n,11n]);
    assert.deepEqual(calls,[]);
    assert.deepEqual(enter(3,false),[7n,1n,6n]);
    assert.deepEqual(enter(0),[7n,1n,6n]);
    assert.deepEqual(calls[0],[va+124n,2]);
    // A code alias publishes exactly the first push.
    assert.deepEqual(enter(0,true,128n,host+1n),[1n,9n,2n]);
    assert.equal(f[4],va+124n);
    assert.equal(f[PC],pc+1n);
    // The two private pages are in reverse physical order. The group
    // crosses the boundary, but each individual operand is in one page.
    index[Number((va>>12n)-1n)]=3;
    assert.deepEqual(enter(3,true,8n),[7n,1n,0n]);
    assert.deepEqual([...f.slice(3,8)],[33n,va+8n,0n,22n,11n]);
    assert.equal(new DataView(memory.buffer).getUint32(16380,true),33);
    assert.deepEqual(calls,[]);
    // The second unaligned push itself splits. Only its predecessor ran.
    assert.deepEqual(enter(3,true,6n),[1n,26n,0n]);
    assert.equal(f[4],va+2n);
    assert.equal(f[PC],pc+1n);
    assert.deepEqual(calls,[]);
  }
});

test("compiled moves reread the live mapping lease after a page callback", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const operations=[[1,"0fb603","8807"],
    [2,"0fb703","668907"],
    [4,"8b03","8907"],
    [8,"488b03","488907"]];
  for (const [width,read,write] of operations) {
    const starts=[0,16,32,48], code=Buffer.alloc(64,0xcc);
    const length=(read.length+write.length)/2;
    for (const at of starts) code.write(read+write+"eb"+(14-length).toString(16).padStart(2,"0"),at,"hex");
    const get="m"+Math.log2(width), put="m"+(4+Math.log2(width));
    const value=BigInt.asUintN(8*width,0x91ef512381ab12f4n);
    const initial=0xccccccccccccccccn;
    const written=(initial^BigInt.asUintN(8*width,initial))|value;
    const limit=4096n-BigInt(width);
    compiler.load(code,pc);
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),1n,{
      tier:1,paged:true,relocate:true,deopt:true,shared:2,advice:true,hints:Uint32Array.of(0),
    }));
    preparePulmuEntry(module);
    for (const trace of [false,true]) {
      const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
      const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
      const words=new BigUint64Array(memory.buffer), data=new DataView(memory.buffer);
      const src=0x100034000n, dest=0x35000n, lock=12288n, control=16384n;
      const calls=[];
      let drop=false, allow=true;
      const env={memory,version:()=>1n,tagOffset:2048,page(address, access) {
        calls.push("page");
        if (drop) engine.releaseMappingLease();
        return allow ? (access===1 ? 8192n : 20480n) : -1n;
      }};
      const engine=bindEngine(Compiler.execution(mod),env,{shared:2,trace,frame});
      engine.useMappingLease(control,1);
      for (const name of [get,put]) env[name]=(...args)=>{
        calls.push(name);
        return engine[name](...args);
      };
      const {f}=new WebAssembly.Instance(module,{env}).exports;
      engine.linkPage(pc,1n,f,false,false);
      engine.markJit(pc,pc,f,0n,1,false,false,0);
      const table=Number(frame+2048n)/8;
      const load=(va=src, rights=3)=>cacheTranslation(words,table,va,8192n,rights,lock,0n);
      const store=(rights=3,alias=0n)=>cacheTranslation(words,table,dest,20480n|alias,rights,lock,0n);
      function run(readers=1,budget=12n,offset=3n,target=5n) {
        words[Number(control/8n)]=BigInt(readers);
        regs[PC]=pc;
        regs[STOP]=0n;
        regs[LOCK]=lock;
        regs[3]=src+offset;
        regs[7]=dest+target;
        data.setBigUint64(8195,0x91ef512381ab12f4n,true);
        data.setBigUint64(20485,initial,true);
        calls.length=0;
        const n=engine.runChain(frame,budget,1n,pc);
        assert.equal(env.leaseTags.value,0);
        assert.equal(words[Number(control/8n)],BigInt(readers));
        return n;
      }
      load();
      store();
      for (const readers of [1,2]) {
        assert.equal(run(readers),12n);
        assert.equal(regs[0],value);
        assert.equal(data.getBigUint64(20485,true),written);
        assert.deepEqual(calls,trace||readers===2?Array(4).fill([get,put]).flat():[]);
      }
      // Each scalar helper now consumes a translation for exactly one
      // access. A read-only source and write-only destination suffice.
      load(src,1);
      store(2);
      const initialStamp=words[Number(lock/8n)];
      assert.equal(run(1,3n),3n);
      assert.deepEqual(calls,trace?[get,put]:[]);
      assert.equal(data.getBigUint64(20485,true),written);
      assert.equal(words[Number(lock/8n)],initialStamp);
      store();
      // A tag collision in the upper 32 bits must take the page service.
      load(src-0x100000000n);
      drop=true;
      const stamp=words[Number(lock/8n)];
      assert.equal(run(1,3n),3n);
      assert.deepEqual(calls,[get,"page",put]);
      assert.equal(words[Number(lock/8n)],stamp+2n);
      assert.equal(data.getBigUint64(20485,true),written);
      drop=false;
      allow=false;
      load(src,2);
      assert.equal(run(1,3n),0n);
      assert.equal(regs[STOP],7n);
      assert.equal(regs[FAULT],src+3n);
      load();
      store(1);
      assert.equal(run(1,3n),1n);
      assert.equal(regs[STOP],8n);
      assert.equal(regs[FAULT],dest+5n);
      assert.equal(regs[PC],pc+BigInt(read.length/2));
      assert.equal(data.getBigUint64(20485,true),initial);
      store(3,1n);
      assert.equal(run(1,3n),2n);
      assert.equal(regs[PC],pc+BigInt(length));
      assert.equal(regs[STOP],9n);
      assert.equal(data.getBigUint64(20485,true),written);
      assert(calls.includes(put));
      store();
      assert.equal(run(1,3n,limit,limit),3n);
      for (let offset=limit+1n;offset<4096n;++offset) {
        assert.equal(run(1,3n,offset),0n);
        assert.equal(regs[STOP],26n);
        assert.equal(regs[PC],pc);
        assert.equal(run(1,3n,3n,offset),1n);
        assert.equal(regs[STOP],26n);
        assert.equal(regs[PC],pc+BigInt(read.length/2));
      }
    }
  }
});

test("x87 read spans reuse the private mapping only for a fully covered page", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,16,32,48], code=Buffer.alloc(64,0xcc);
  // FLD [rbx], FADD [rbx+4], FSTP [rdi], jump to the next root.
  for (const at of starts) code.write("d903d84304d91feb07",at,"hex");
  compiler.load(code,pc);
  const report=compiler.measureNext();
  const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),1n,{
    tier:1,paged:true,relocate:true,deopt:true,shared:2,advice:true,hints:Uint32Array.of(0),
  }));
  assert.equal(report(performance.now()).singleReadsSaved,4);
  preparePulmuEntry(module);
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const words=new BigUint64Array(memory.buffer), data=new DataView(memory.buffer);
  const src=0x100014000n, lock=28672n, control=16384n, host=8192;
  const calls=[];
  let readable;
  const env={memory,version:()=>1n,tagOffset:2048,page(address,access) {
    calls.push([address,access]);
    // The page service is intentionally read-only. The final store
    // goes through the memory adapter, which handles code aliases.
    return readable && access===1 && address>=src && address<src+4096n ? 8192n : -1n;
  }};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  engine.useMappingLease(control,1);
  const {f}=new WebAssembly.Instance(module,{env}).exports;
  engine.linkPage(pc,1n,f,false,false);
  engine.markJit(pc,pc,f,0n,1,false,false,0);
  const table=Number(frame+2048n)/8;
  function run(readers,offset,rights=3,alias=0n,va=src) {
    calls.length=0;
    readable=va===src && (rights&1)!==0;
    cacheTranslation(words,table,va,BigInt(host)|alias,rights,lock,0n);
    words[Number(control>>3n)]=BigInt(readers);
    regs.fill(0n);
    regs[PC]=pc;
    regs[LOCK]=lock;
    regs[3]=src+BigInt(offset);
    regs[7]=src+32n;
    regs[59]=0x7fn;
    regs[60]=32n;
    regs[61]=0xffffn;
    data.setFloat32(host+32,-4,true);
    if (offset<=4092) data.setFloat32(host+offset,1.25,true);
    if (offset<=4088) data.setFloat32(host+offset+4,2.25,true);
    const count=engine.runChain(frame,4n,1n,pc);
    assert.equal(env.leaseTags.value,0);
    assert.equal(words[Number(control>>3n)],BigInt(readers));
    return count;
  }
  for (const readers of [1,2]) {
    for (const offset of [0,3,4088]) {
      assert.equal(run(readers,offset),4n);
      assert.deepEqual(calls,readers===1?[]:[[src+BigInt(offset),1]]);
      assert.equal(data.getFloat32(host+32,true),3.5);
      assert.equal(regs[PC],pc+16n);
      assert.equal(regs[69],src+32n);
      assert.equal(regs[60],32n);
      assert.equal(regs[61],0xffffn);
    }
    for (const offset of [4089,4092,4093]) {
      assert.equal(run(readers,offset),0n);
      assert.equal(regs[PC],pc);
      assert.equal(regs[STOP],26n);
      assert.equal(data.getFloat32(host+32,true),-4);
    }
    for (const [rights,va] of [[2,src],[3,src-0x100000000n]]) {
      assert.equal(run(readers,3,rights,0n,va),0n);
      assert.deepEqual(calls,[[src+3n,1]]);
      assert.equal(regs[STOP],26n);
      assert.equal(regs[PC],pc);
      assert.equal(data.getFloat32(host+32,true),-4);
    }
    // A readable span cannot authorize the later write. No speculative
    // TOP, tag or pointer update may leak into the replay.
    assert.equal(run(readers,3,1),0n);
    assert.deepEqual(calls,[[src+3n,1],[src+32n,2]]);
    assert.equal(regs[PC],pc);
    assert.equal(regs[STOP],26n);
    assert.equal(regs[60],32n);
    assert.equal(regs[61],0xffffn);
    assert.deepEqual([regs[68],regs[69],regs[70]],[0n,0n,0n]);
    assert.equal(data.getFloat32(host+32,true),-4);
    assert.equal(run(readers,3,3,1n),3n);
    assert.deepEqual(calls,[[src+3n,1]]);
    assert.equal(regs[PC],pc+7n);
    assert.equal(regs[STOP],9n);
    assert.equal(data.getFloat32(host+32,true),3.5);
  }
});

test("a section service revokes a repeated private-page translation before the next store", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,16,32,48], code=Buffer.alloc(64,0xcc);
  // Read and write page zero with an intervening MOVUPS that must visit
  // the page service. Reusing the old host would corrupt another mapping.
  for (const at of starts) code.write("8b030f1002894308eb06",at,"hex");
  compiler.load(code,pc);
  const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),1n,{
    tier:1,paged:true,relocate:true,deopt:true,shared:2,advice:true,hints:Uint32Array.of(0),
  }));
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const words=new BigUint64Array(memory.buffer), view=new DataView(memory.buffer);
  const lock=12288n, control=16384n, src=0n, span=0x100001000n;
  const table=Number(frame+2048n)/8;
  const calls=[];
  let rights;
  const env={memory,version:()=>1n,tagOffset:2048,page(address,access) {
    calls.push([address,access]);
    if (address!==span || access!==1) return -1n;
    assert.equal(view.getInt32(Number(control),true),-2);
    engine.releaseMappingLease();
    cacheTranslation(words,table,src,20480n,rights,lock,0n);
    return 24576n;
  }};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  engine.useMappingLease(control,1);
  const {f}=new WebAssembly.Instance(module,{env}).exports;
  engine.linkPage(pc,1n,f,false,false);
  engine.markJit(pc,pc,f,0n,1,false,false,0);
  for (rights of [3,1]) {
    calls.length=0;
    cacheTranslation(words,table,src,8192n,3,lock,0n);
    words[Number(control>>3n)]=1n;
    regs[PC]=pc;
    regs[STOP]=0n;
    regs[LOCK]=lock;
    regs[3]=src+3n;
    regs[2]=span;
    view.setUint32(8195,0xfabcb123,true);
    view.setUint32(8203,0xaabbccdd,true);
    view.setUint32(20491,0,true);
    const stamp=words[Number(lock>>3n)];
    const ok=rights===3;
    assert.equal(engine.runChain(frame,4n,1n,pc),ok?4n:2n);
    assert.equal(regs[0],0xfabcb123n);
    assert.equal(regs[STOP],ok?0n:8n);
    assert.equal(regs[PC],pc+(ok?16n:5n));
    assert.equal(view.getUint32(8203,true),0xaabbccdd);
    assert.equal(view.getUint32(20491,true),ok?0xfabcb123:0);
    assert.equal(words[Number(lock>>3n)],stamp+(ok?2n:0n));
    assert.deepEqual(calls,ok?[[span,1]]:[[span,1],[src+11n,2]]);
    assert.equal(words[Number(control>>3n)],1n);
  }
});

test("the built CPU shares one linked module across distinct frames, clocks and cache layouts",()=>{
  const execution=Compiler.execution(modules[1][1]);
  const va=0x26024000n,host=16384n,frame=4096n,lock=12288n;
  for(const [tagOffset,epochAddress,trace] of [[0,0n,0],[1032,2048n,1],[1536,2048n,0]]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const words=new BigUint64Array(memory.buffer),at=Number(frame/8n);
    const env={memory,tagOffset,epochAddress,page:()=>-1n,version:()=>99n};
    const vm=bindEngine(execution,env,{frame,trace,shared:2});
    assert.equal(vm.f.length,5);
    assert.equal(vm.memory,memory);
    assert.notEqual(vm.state,memory);
    words[Number(epochAddress>>3n)]=7n;
    words[at+STOP]=1n;
    words[at+PC]=va;
    words[at+LOCK]=lock;
    const epoch=epochAddress?7n:99n;
    assert.equal(vm.next(frame,epoch),va);
    assert.equal(vm.next(frame,epoch+1n),-1n);
    words[at+STOP]=7n;
    assert.equal(vm.next(frame,epoch),-1n);
    cacheTranslation(words,at+(tagOffset||1032)/8,va,host,3,lock,0n);
    words[Number(host/8n)]=123456n;
    assert.deepEqual(vm.m3(frame,va,0n),tagOffset?[123456n,0n]:[va,7n]);
    assert.equal(vm.aD.value,BigInt(trace));
    assert.deepEqual(vm.m7(frame,va,84n),tagOffset?[0n,0n]:[va,8n]);
    assert.equal(words[Number(host/8n)],tagOffset?84n:123456n);
    assert.equal(words[Number(lock/8n)],tagOffset?2n:0n);
    assert.equal(vm.cpuProbe(frame,va|1n),tagOffset?host:-1n);
  }
});

function checkFrameStream(hex, budgets, setup = () => {}, options = {}) {
  const input=snippet(hex);
  input.data=Buffer.alloc(8192);
  const mod=modules[1][1];
  const locks={lock:1024n,versionedLocks:true,lockMask:192n,tier:0};
  const a=paged(mod,input,{...locks,...options,trace:true});
  const b=paged(mod,input,{...locks,reference:true});
  const start=a.cpu.frame.slice();
  for (const n of budgets) {
    for (const vm of [a,b]) {
      vm.cpu.frame.set(start);
      vm.cpu.frame[0]=0x8877665544332211n;
      vm.cpu.frame[1]=3n;
      vm.cpu.frame[3]=input.dataBase;
      vm.data.fill(0x2a,90112);
      setup(vm,input,n);
    }
    const message=hex+" at "+n;
    assert.equal(a.run(BigInt(n)),b.run(BigInt(n)),message);
    assert.deepEqual(a.cpu.frame,b.cpu.frame,message);
    assert.deepEqual(a.data.slice(90112),b.data.slice(90112),message);
  }
  const counters=a.cpu.transfers();
  assert.ok(counters.directCalls>0,hex);
  return counters;
}

test("generated Tier 0 runs on the shared frame through branches, calls and sub-block budgets",()=>{
  for (const hex of [
    "b902000000 4889c2 488d544bf8 488902 8b12 52 5e 90 ebfe",
    "4883c001 488903 488b0b 4885c9 7501 90 ebfe",
    "e802000000 ebfe 4889c7 c21000",
    "488d0504000000 ffd0 ebfe 5a ffe2",
    "488d0507000000 488903 ff13 ebfe c3",
    "488903 40886308 c64309ff 0fb67309 488974cb10 ebfe",
    "90 0f0b"
  ]) checkFrameStream(hex,[1,2,3,4,5,7,9,13,64]);
  const {directSteps,directRetired}=checkFrameStream("488903 488b0b ebf8",[120]);
  assert.equal(directRetired,120);
  assert.equal(directSteps,0);
});

test("generated Tier 0 resumes split operands and leaves the faulting PC uncommitted",()=>{
  for (const offset of [4088,4091,8188,8192]) {
    checkFrameStream("488903 488b0b 4889ca ebfe",[1,2,3,6],
      ({cpu},input)=>{cpu.frame[3]=input.dataBase+BigInt(offset)});
    checkFrameStream("50 5b c3",[1,2,3],
      ({cpu},input)=>{cpu.frame[4]=input.dataBase+BigInt(offset+8)});
  }
});

test("generated Tier 0 integer flags, partial registers and shift counts match the IR interpreter",()=>{
  const cases=[];
  for (const [prefix,word] of [["",0],["66",1],["",1],["48",1]]) {
    for (const op of [0,8,16,24,32,40,48,56,132]) {
      cases.push(prefix+(op+word).toString(16).padStart(2,"0")+"c8");
      if (op!==132) cases.push(prefix+(op+2+word).toString(16).padStart(2,"0")+"03");
    }
    for (const reg of ["c0","c8"]) cases.push(prefix+(word?"ff":"fe")+reg);
    for (const reg of ["d0","d8"]) cases.push(prefix+(word?"f7":"f6")+reg);
    for (const reg of ["e0","e8","f8"]) cases.push(prefix+(word?"d3":"d2")+reg);
    cases.push(prefix+(word?"83":"80")+"3bff",prefix+(word?"85":"84")+"03");
  }
  cases.push("38c4","02e1","14ff","18e0","f6dc","d2ec","b4ff","8a23","668b03",
    "0fbec4","0fb6c4","660fbe03","480fbe03","480fbf03","486303","480fbfc1","660fbee0");
  for (const prefix of ["66","","48"]) cases.push(prefix+"0fafc1",prefix+"0faf03",prefix+"6bc1ff",prefix+"6b0380");

  const input=snippet(cases.join("ebfe")+"ebfe"),mod=modules[1][1];
  const locks={lock:1024n,versionedLocks:true,lockMask:192n,tier:0};
  const a=paged(mod,input,{...locks,trace:true});
  const b=paged(mod,input,{...locks,reference:true});
  const initial=a.cpu.frame.slice();
  let pc=input.start;
  for (const hex of cases) {
    for (const x of [0n,0x80n,0x7fn,0xffn,0x8000n,0xffffn,0x7fffffffn,0xffffffffn,
        0x7fffffffffffffffn,0x8000000000000000n,0xffffffffffffffffn]) {
      for (const y of [0n,1n,8n,9n,16n,31n,32n,63n,64n,0xffffffffffffffffn]) {
        for (const vm of [a,b]) {
          vm.cpu.frame.set(initial);
          vm.cpu.frame[PC]=pc;
          vm.cpu.frame[0]=x;
          vm.cpu.frame[1]=y;
          vm.cpu.frame[3]=input.dataBase;
          new BigUint64Array(vm.data.buffer,98304,1)[0]=y;
          writeFlags(vm.cpu.frame,0xad6n|((x^y)&1n));
          assert.equal(vm.run(1n),1n,hex);
        }
        assert.deepEqual(a.cpu.frame,b.cpu.frame,hex+" "+x+" "+y);
      }
    }
    pc+=BigInt(hex.length/2+2);
  }
  assert.equal(a.cpu.transfers().directSteps,0);
});

test("generated Tier 0 retains full vector inputs through memory, shuffles, rounding and traps",()=>{
  const ops=[
    "0f28c1 0f57c8 0f10d0 0f54c2 0f55d0 0f5613",
    "660f70c1e4 0fc6c14e 660fefc0 0f1103 f30f6f13",
    "f30f1003 f30f10d0 f20f10c1 66480f6ec0 660f7ec1 0f134310",
    "0f58c1 0f59d0 0f5cd1 0f5e13 0f51c2 0f51d1",
    "f30f58c1 f30f5913 f30f5cd1 f30f5ed0 f30f51c2",
    "f20f58c1 f20f5913 f20f5cd1 f20f5ed0 f20f51c2",
  ];
  for (const op of ops) {
    for (const ctrl of [0x1f80n,0x1fa0n,0x7fa0n,0n]) {
      checkFrameStream(op+" ebfe",[1,2,3,4,5,6,8,11],
        ({cpu,data},input,n)=>{
          cpu.frame[58]=ctrl;
          cpu.frame.set([0x3f80000042400000n,0x4050000040b00000n,0x400000003f800000n,
            n===5?0x7f80000380000000n:0x3f4000003f000000n,0x12345678n,0xabcdef00n],26);
          cpu.frame[3]=input.dataBase+BigInt(n===8?4091:n===11?8187:0);
          new BigUint64Array(data.buffer,98304,2).set([0x3f4000003f200000n,0n]);
        });
    }
  }
  for (const hex of ["0f2803","0f2903","0f1003","0f1103","0f4503","0f43c1 0f94c4 0f95c0"]) {
    checkFrameStream(hex+" ebfe",[1,2,3,5,8],({cpu},input,n)=>{
      cpu.frame[3]=input.dataBase+BigInt(n===1?0:n===2?4091:n===3?1:n===5?8188:8192);
    });
  }
});

test("generated Tier 0 leaves a zero-length native promotion for the page dispatcher",()=>{
  const input=snippet("ebfe");
  let charged=0;
  const pages={sharedHeat:true,observe(){return {
    charge(){++charged;return 8192;},publish(){},close(){},
  };}};
  const {cpu,space}=paged(modules[1][1],input,{lock:1024n,versionedLocks:true,
    warmup:()=>4096,follow:"observed",pages,deopt:true,tier:1});
  assert.equal(cpu.run(64n),64n);
  const frame=cpu.frame.slice(),epoch=space.epoch();
  const advanced=cpu.warmChain(0n,64n,epoch,input.start);
  assert.equal(charged,1);
  assert.equal(advanced,0n);
  assert.deepEqual(cpu.frame,frame);
  assert.equal(cpu.run(64n,advanced,epoch),64n);
  assert.equal(cpu.frame[PC],input.start);
});

test("generated Tier 0 retains a terminal event along with its straight-line prefix",()=>{
  for (const hex of ["cc","48ffc0 488903 488b0b cc","90 0f0b","4839c1 0f05","0f31","0fa2","cd03","0f01f9"]) {
    const c=checkFrameStream(hex,Array(32).fill(8));
    assert.equal(c.decodeCold,1);
    assert.equal(c.decodeRetained,1);
    assert.equal(c.decodeBlocks,1,hex);
    assert.equal(c.decodeSteps,hex.split(" ").length,hex);
    assert.equal(c.decodeUncached,0);
    assert.equal(c.directSteps,0);
  }
});

test("generated Tier 0 uses the same frame for compatibility branches, stacks and EIP wrap",()=>{
  const mod=modules[1][1];
  for (const [hex,start,offset=0] of [
    ["b908000000 40 49 75fc 50 5a 8913 8b33 cc",0x4000n],
    ["50 59 e801000000 cc 41 c3",0x2000n],
    ["8b03 83c001 8903 0f28c1 0f57c0 0f29c1 cc",0x8000n],
    ["e907e0ffff",0x1000n],
    ["90",0xfffff000n,4095],
    ["40 74fa",0xfffff000n,4093],
  ]) {
    const input=snippet(hex);
    input.bytes=Buffer.concat([Buffer.alloc(offset),input.bytes]);
    Object.assign(input,{start,entry:start+BigInt(offset),dataBase:0x80000n,sp:0x80ff8n});
    const options={versionedLocks:true,lock:1024n,tier:0,longMode:false};
    const a=paged(mod,input,{...options,trace:true}),b=paged(mod,input,{...options,reference:true});
    const initial=a.cpu.frame.slice();
    for(let budget=1n;budget<=36n;budget++) {
      for(const vm of [a,b]) {
        vm.cpu.frame.set(initial);
        vm.cpu.frame[0]=0xffffffffn;
        vm.cpu.frame[3]=input.dataBase;
        vm.cpu.frame[28]=0x1000100010001000n;
      }
      assert.equal(a.run(budget),b.run(budget),hex);
      assert.deepEqual(a.cpu.frame,b.cpu.frame,hex);
      assert.deepEqual(a.data.slice(98304),b.data.slice(98304),hex);
    }
    const tr=a.cpu.transfers();
    assert(tr.directCalls>0);
    assert.equal(tr.saves+tr.restores,0);
  }
});

test("generated Tier 0 compares unordered inputs and converts lanes before committing MXCSR",()=>{
  const lanes=[0n,0x7f800001n,0x7fc00001n,0x3f800000n,0x80000000n,0xff800000n,
    0x7ff0000000000001n,0x7ff8000000000001n,0x3ff0000000000000n,0xbfd5555555555555n,
    0x7fffffffffffffffn,0x8000000000000000n,0xffffffffffffffffn];
  for (const code of ["0f2fc1","0f2ec1","660f2fc1","660f2ec1","0f2f03","660f2e03",
    "f30f5ac1","f20f5ac1","f20f5a03","f30f5a03","f20f2ac0","f3480f2ac0",
    "f30f2cc0","f2480f2cc0","f2480f2d03","f30f2d03"]) {
    const c=checkFrameStream(code+" cc",Array.from({length:lanes.length*8},(_,i)=>i+2),
      ({cpu,data},input,n)=>{
        cpu.frame[58]=[0n,0x1f80n,0x1fa0n,0x3f80n,0x5f80n,0x7f80n,0x9fc0n,0x1020n][n%8];
        cpu.frame[0]=lanes[n%lanes.length];
        cpu.frame[26]=lanes[(n*3+2)%lanes.length];
        cpu.frame[27]=0xfeedbeef01234567n;
        cpu.frame[28]=cpu.frame[0];
        new BigUint64Array(data.buffer,98304,1)[0]=cpu.frame[28];
        cpu.frame[3]=input.dataBase;
      });
    assert.equal(c.directSteps,0,code);
  }
});

test("Tier 0 publishes arithmetic flags on every prefix before a later overwrite", () => {
  const bodies = [
    "4801d0 4829c1", "4883e801 4889c1 488d5107 90 85c9", "30e0 6621d0 4809c1",
    "ffc0 90 4889c1 4829d0 48f7d0 4839c8", "4883c001 4883d100 31c0",
    "4883e801 48ffc1 4819d0 4801c2", "4883c001 480f42ca 4839c8", "4801d0 0f9203 31c9",
    "4883e801 9f 4883c001", "4801d0 488b0b 85c9", "488b03 4883c001 483903 31c9",
    "4883e801 48ffc1 48ffca 48f7d1 4801d0", "4883e801 48ffc1 48ffca 4811d0", "4883e801 48ffc1",
    "48ffcf 48ffce 4883d001 4839c1", "4883c001 480fafca 48ffce 0f92c1", "4883c001 48ffc1 480fafca",
    "4883c001 48d3e1 0f94c7 31d2", "4883c001 48c1e120 7501 90", "4883c001 48c1e140",
    "4883e801 48ffca 0f92c1 4885c0", "4883e801 4889c1 4839c8 7501 90", "4801d0 0f0b",
    ...Array.from({length:16},(_,cc)=>"4883e801 0f9"+cc.toString(16)+"c1 31d2"),
    ...Array.from({length:16},(_,cc)=>"4883e801 480f4"+cc.toString(16)+"ca 31d2"),
    "4801d0 483b03 90 4885c0 7501 90", "4883e801 eb00 90 85c0", "4883c001 48f7d0",
  ];
  for (const body of bodies) for (const carry of [0n, 1n]) {
    const count = body.split(" ").length;
    const budgets = [...Array.from({length:count + 1}, (_, i) => i + 1), 17, 128];
    checkFrameStream(body + " cc", budgets, ({cpu}, input, n) => {
      cpu.frame[0] = [0n, 0x80n, 0x7fffffffffffffffn, 0xffffffffffffffffn][n & 3];
      cpu.frame[2] = 0xffffffffffffffffn;
      cpu.frame[3] = input.dataBase + BigInt([0, 4094, 8191, 8192][n & 3]);
      writeFlags(cpu.frame, 0x2d6n | carry);
    });
  }
});

test("generated Tier 0 keeps precise flags, branch budgets and checked loads on a fused zero test",()=>{
  for(const op of ["84c0","6685c0","85c0","4885c0","4883f800","ff c8","31c0","4883c001",
      "48f7d0","84c4","483903","4883e800"]) {
    for (const branch of ["7401","7501","0f8401000000","0f8501000000"]) {
      const counts=checkFrameStream(op+" "+branch+" 90 cc",[1,2,3,4,1,2,3,4],
        ({cpu},_input,n)=>{cpu.frame[0]=[0n,0x100n,0xffffffffffffffffn,1n][n-1]});
      assert.equal(counts.directSteps,0,op);
    }
  }
  for(const offset of [4090,8188,8192]) {
    checkFrameStream("48833b00 7501 90 cc",[1,2,3,4,1,2,3,4],
      ({cpu},input)=>{cpu.frame[3]=input.dataBase+BigInt(offset)});
  }
  checkFrameStream("ffc9 75fc cc",[1,2,3,4,5,6,7,8,20]);
});

test("generated Tier 0 folds proven register trips into the frame with an exact last iteration",()=>{
  for (const body of ["01c8 ffc9","4801c8 48ffc9","ffc0 48ffca ffc9",
      "4883e801 4801d0 48ffc9","83c005 83e901"]) {
    const bytes=body.replaceAll(" ","").length/2;
    const loop=body+" 75"+(254-bytes).toString(16)+" cc";
    const step=body.split(" ").length+1;
    for (const initial of [0n,67n,0xffffffff00000043n]) {
      const result=checkFrameStream(loop,[1,2,step*4,step*67-1,step*67,step*67+1],
        ({cpu})=>{
          cpu.frame[1]=initial;
          cpu.frame[2]=0xffffffff80000007n;
          writeFlags(cpu.frame,0x2d7n);
        });
      assert(result.batched>0,loop);
    }
  }
});

test("outlined moves check frame, lease, permissions and cached stripe independently", () => {
  const mod=modules[1][1];
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const offset=1032, frame=4096n, host=16384n, lock=12288n;
  const env={memory,page:space.page,tagOffset:offset};
  const live=bindEngine(Compiler.execution(mod),env,{frame,shared:2});
  const words=new BigUint64Array(memory.buffer);
  const start=(Number(frame)+offset)/8;
  words[Number(frame/8n)+LOCK]=lock;
  const va=0x314159262000n;
  // The page service has no mapping. Only a valid cached translation
  // can succeed. A 16 MiB stride collides even after the xor fold.
  function cache(access) {
    cacheTranslation(words,start,va,host,access,lock,0n);
  }
  words[Number(host/8n)+1]=123n;
  const addr=va+8n;
  cache(1);
  assert.equal(env.probe(frame,va|1n),host);
  assert.equal(env.probe(frame,va|3n),-1n);
  assert.equal(env.probe(frame,va|2n),-1n);
  assert.equal(env.probe(0n,va|1n),-1n);
  assert.deepEqual(env.m3(frame,addr,0n),[123n,0n]);
  assert.deepEqual(env.m7(frame,addr,11n),[addr,8n]);
  assert.deepEqual(env.m3(0n,addr,0n),[addr,7n]);
  const other=addr+(1n<<24n);
  assert.equal(env.probe(frame,(va+(1n<<24n))|1n),-1n);
  assert.deepEqual(env.m3(frame,other,0n),[other,7n]);
  cache(2);
  assert.equal(env.probe(frame,va|3n),-1n);
  assert.equal(env.probe(frame,va|2n),host);
  assert.equal(env.probe(frame,va|1n),-1n);
  assert.deepEqual(env.m3(frame,addr,0n),[addr,7n]);
  assert.deepEqual(env.m7(frame,addr,11n),[0n,0n]);
  assert.equal(words[Number(lock/8n)],2n);
  cache(3);
  assert.equal(env.probe(frame,va|3n),host);
  assert.equal(env.probe(frame,va|1n),host);
  assert.equal(env.probe(frame,va|2n),host);
  assert.equal(env.probe(frame,(va+(1n<<24n))|2n),-1n);
  assert.deepEqual(env.m3(frame,addr,0n),[11n,0n]);
  words.fill(0n,start,start+64);
  assert.equal(env.probe(frame,1n),-1n);
  assert.equal(env.probe(frame,2n),-1n);
  assert.equal(env.probe(frame,va|3n),-1n);
  assert.equal(env.probe(frame,va|1n),-1n);
  assert.equal(env.probe(frame,va|2n),-1n);
  assert.deepEqual(env.m3(frame,addr,0n),[addr,7n]);
  assert.deepEqual(env.m7(frame,addr,22n),[addr,8n]);
  assert.equal(words[Number(host/8n)+1],11n);
  // Warmup must use the same lease for both a successful read and
  // the following store. The page service still has no mapping.
  const code=snippet("488b03 488903");
  keepPage(live,code.bytes,code.start,space.epoch(),true);
  const f=new BigUint64Array(memory.buffer,Number(frame),128);
  f[PC]=code.start;
  f[3]=addr;
  cache(1);
  assert.equal(live.runPage(2n,24,false),1n);
  assert.equal(f[0],11n);
  assert.equal(f[PC],code.start+3n);
  assert.equal(f[STOP],8n);
  assert.equal(f[FAULT],addr);
  cache(2);
  f[0]=0x80000000000000ffn;
  assert.equal(live.runPage(1n,24,false),1n);
  assert.equal(words[Number(host/8n)+1],f[0]);
  assert.equal(words[Number(lock/8n)],4n);
  f[PC]=code.start;
  assert.equal(live.runPage(1n,24,false),0n);
  assert.equal(f[STOP],7n);
  assert.equal(f[FAULT],addr);
  words.fill(0n,start,start+64);
  space.map(va,32768n,1);
  assert.deepEqual(env.m3(frame,addr,0n),[0n,0n]);
});

function moveCounters(env) {
  // The lease offset is part of the execution ABI, even with tracing off.
  // Read the 26 trace exports by name, just as PagedCpu.transfers does.
  return Array.from({length:26},(_,i)=>Number(env["a"+String.fromCharCode(65+i)].value));
}

test("a sole interpreter elides locks only on certified private moves and keeps JIT imports synchronized", () => {
  const mod=modules[1][1],host=16384n,lock=12288n;
  for(const trace of [false,true]) for(const sole of [true,false]) {
    for(const [width,load,store] of [[1,"0fb603","8802"],[2,"0fb703","668902"],[4,"8b03","8902"],
      [8,"488b03","488902"],[16,"0f1003","0f1102"]]) {
      const input=snippet(load+" "+store+" cc");
      const va=input.dataBase, memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
      const words=new BigUint64Array(memory.buffer),data=new Uint8Array(memory.buffer);
      const space=new PageSpace(mod,memory);
      const env={memory,page:space.page,tagOffset:1536};
      const live=bindEngine(Compiler.execution(mod),env,{shared:2,trace,soleThread:sole});
      const stamp=Number(lock/8n);
      words[LOCK]=lock;
      keepPage(live,input.bytes,input.start,space.epoch(),true);
      for(let i=0;i<16;i++) data[16385+i]=0x70+i;
      const value=data.slice(16385,16385+width);
      const run=()=>{
        words[PC]=input.start;
        words[3]=va+1n;
        words[2]=va+33n;
        return live.runPage(2n,24,false);
      };
      cacheTranslation(words,192,va,host,3,lock,0n);
      assert.equal(run(),2n);
      assert.deepEqual(data.slice(16417,16417+width),value);
      assert.equal(words[stamp],sole?0n:2n);
      const before=words[stamp];
      assert.deepEqual(env.m7(0n,va+56n,1n),[0n,0n]);
      assert.equal(words[stamp],before+2n);
      cacheTranslation(words,192,va,host,1,lock,0n);
      assert.equal(run(),1n);
      assert.equal(words[STOP],8n);
      assert.equal(words[FAULT],va+33n);
      assert.equal(words[PC],input.start+BigInt(load.length/2));
      cacheTranslation(words,192,va,host,2,lock,0n);
      assert.equal(run(),0n);
      assert.equal(words[STOP],7n);
      assert.equal(words[FAULT],va+1n);
      words.fill(0n,192,192+64);
      space.map(va,host,3);
      assert.equal(run(),2n);
      assert.equal(words[stamp],before+4n);
      if(trace) {
        const counters=moveCounters(env);
        assert.equal(counters[12],4);
        assert.equal(counters[14],2);
        assert.equal(counters.slice(0,10).reduce((a,b)=>a+b),8);
      }
    }
  }
});

test("outlined memory profiles count only actual moves and expose no guest addresses", () => {
  const mod=modules[1][1];
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const words=new BigUint64Array(memory.buffer), va=0x314159262000n, host=16384n, lock=12288n;
  const env={memory,page:(_,access)=>access===2?host|1n:-1n,tagOffset:1536};
  words[LOCK]=lock;
  bindEngine(Compiler.execution(mod),env,{shared:2});
  assert.deepEqual(Object.keys(env).filter(key=>env[key] instanceof WebAssembly.Global),["leaseTags"]);
  assert.equal(env.leaseTags.value,0);
  bindEngine(Compiler.execution(mod),env,{shared:2,trace:true});
  cacheTranslation(words,192,va,host,3,lock,0n);
  assert.deepEqual(env.m7(0n,va,123n),[0n,0n]);
  assert.deepEqual(env.m3(0n,va,0n),[123n,0n]);
  cacheTranslation(words,192,va,host,1,lock,0n);
  assert.deepEqual(env.m2(0n,va+1n,0n),[0n,0n]);
  assert.deepEqual(env.m3(0n,va+4095n,0n),[0n,26n]);
  assert.deepEqual(env.m7(0n,va+4096n,22n),[1n,0n]);
  assert.deepEqual(env.m3(0n,va+4096n,0n),[va+4096n,7n]);
  // Nonblocking probes never call the page service or count as moves.
  assert.equal(env.probe(0n,va|1n),host);
  assert.equal(env.probe(0n,va|2n),-1n);
  assert.equal(env.probe(0n,va|3n),-1n);
  // Widths, unaligned, split, hits, both rights, fault, executable,
  // same guest page, same stripe, pessimistic read, read-only hit,
  // then nonblocking hits and misses for read, write and both.
  assert.deepEqual(moveCounters(env),
    [0,0,1,3,0,0,0,2,0,0,2,1,3,2,1,1,2,3,0,1, 1,0,0,0,1,1]);
});

test("outlined baseline moves keep widths, split retries, permissions and saturated words", () => {
  const mod=modules[1][1];
  for (const [bytes,load,store] of [
    [1,"8a03","8802"],[2,"668b03","668902"],[4,"8b03","8902"],[8,"488b03","488902"],
    [16,"0f1003","0f1102"],
  ]) {
    const input=snippet(load+" "+store+" cc");
    const a=input.dataBase, b=a+4096n;
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory), view=new DataView(memory.buffer);
    new Uint8Array(memory.buffer).set(input.bytes,4096);
    space.map(input.start,4096n,5);
    space.map(a,8192n,3);
    space.map(b,12288n,3);
    const moves=new Set();
    const pages={observe:()=>({publish({module}) {
      for(const {name} of WebAssembly.Module.imports(module)) moves.add(name);
    }})};
    const cpu=new PagedCpu(mod,{space,maximum:1n,tier:1,warmup:2,trace:true,
      lock:1024n,versionedLocks:true,follow:"observed",deopt:true,pages});
    const value=0xfedcba9876543210n;
    const enter=()=>{
      cpu.frame[PC]=input.start;
      cpu.frame[0]=0n;
      return cpu.run(10n);
    };
    view.setBigUint64(8195,value,true);
    const high=0x7ff0abcd5678ffffn;
    if(bytes===16) view.setBigUint64(8203,high,true);
    cpu.frame[3]=a+3n;cpu.frame[2]=b+5n;
    for(let i=0;i<6;i++) assert.equal(enter(),3n);
    const ids=bytes===16 ? [8,9] : [Math.log2(bytes),4+Math.log2(bytes)];
    assert(ids.every(i=>moves.has("m"+i)),bytes+" bytes with "+[...moves]);
    const word=new BigUint64Array(memory.buffer,1024,1);
    const last=0xfffffffffffffffen;
    Atomics.store(word,0,last);
    view.setBigUint64(12293,0n,true);
    if(bytes===16) view.setBigUint64(12301,0n,true);
    assert.equal(enter(),3n);
    assert.equal(Atomics.load(word,0),last);
    const traffic=cpu.transfers();
    assert(traffic["load"+bytes]>0 && traffic["store"+bytes]>0);
    assert(traffic.readLocks>=1 && traffic.sameStripe>=1);
    assert.equal(traffic.unaligned>0,bytes>1);
    assert.equal(view.getBigUint64(12293,true),BigInt.asUintN(bytes*8,value));
    if(bytes===16) assert.equal(view.getBigUint64(12301,true),high);
    cpu.frame[3]=a+8192n;
    assert.equal(enter(),0n);
    assert.equal(cpu.frame[STOP],7n);
    assert.equal(cpu.frame[FAULT],a+8192n);
    assert.equal(cpu.frame[PC],input.start);
    cpu.frame[3]=a+3n;
    cpu.frame[2]=input.start;
    assert.equal(enter(),1n);
    assert.equal(cpu.frame[STOP],8n);
    assert.equal(cpu.frame[FAULT],input.start);
    assert.equal(cpu.frame[PC],input.start+BigInt(load.length/2));
    if(bytes>1) {
      cpu.frame[2]=b+4095n;
      view.setUint8(16383,0xaa);
      assert.equal(enter(),1n);
      assert.equal(cpu.frame[STOP],8n);
      assert.equal(cpu.frame[FAULT],b+4096n);
      assert.equal(view.getUint8(16383),0xaa);
      view.setBigUint64(12287,value,true);
      if(bytes===16) view.setBigUint64(12295,high,true);
      cpu.frame[3]=b-1n;
      cpu.frame[2]=b+20n;
      assert.equal(enter(),3n);
      assert.equal(view.getBigUint64(12308,true),BigInt.asUintN(bytes*8,value));
      if(bytes===16) assert.equal(view.getBigUint64(12316,true),high);
    }
  }
});

test("a worker baseline confines a store loop's stripe to its self edge", () => {
  const mod=modules[1][1];
  // MOV [rdx],rax; DEC ecx; JNZ loop. The fallthrough reads the same
  // stripe through the outlined helper, then writes the next word.
  // The other entry has its own loop over an invariant load.
  const input=snippet("488902 ffc9 75f9 488b03 48894208 cc 90 488b03 ffc9 75f9 cc");
  input.data.writeBigUInt64LE(42n);
  const entries=[0,7,16,23];
  const artifact=createPulmuOptimizer(mod)({
    bytes:input.bytes, entries, hints:Uint32Array.from(entries),
    maximum:2n, longMode:true, shared:2,
  });
  const imports=WebAssembly.Module.imports(artifact.module).map(i=>i.name);
  assert(imports.includes("m3") && imports.includes("m7"));
  const pages={observe(code,longMode,maximum,offer) {
    offer(artifact);
    return {close(){},publish(){}};
  }};
  const options={lock:1024n,versionedLocks:true};
  const ref=paged(mod,input,{...options,tier:0});
  const jit=paged(mod,input,{...options,tier:1,warmup:4,follow:"observed",deopt:true,pages,trace:true});
  const word=new BigUint64Array(jit.data.buffer,1024,1);
  const view=new DataView(jit.data.buffer);
  function match(offset,count,budget,source=0n) {
    for(const {cpu} of [ref,jit]) {
      cpu.frame[PC]=input.start+BigInt(offset);
      cpu.frame[0]=37n;
      cpu.frame[1]=BigInt(count);
      cpu.frame[2]=input.dataBase+8n;
      cpu.frame[3]=input.dataBase+source;
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.equal(word[0]&1n,0n);
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.slice(98304,98328),ref.data.slice(98304,98328));
  }
  match(0,256,1024n);
  assert(jit.cpu.counters().retired>=768n);
  assert(word[0]>0n && word[0]<512n,"keep ownership across loop iterations");
  assert.equal(view.getBigUint64(98312,true),37n);
  assert.equal(view.getBigUint64(98320,true),42n);
  match(0,4,32n,4096n);
  assert.equal(jit.get(PC),input.start+7n);
  assert.equal(jit.get(STOP),7n);
  for(const offset of [0,7,16]) for(let n=1n;n<=16n;n++) match(offset,4,n);
});

test("a two-block loop retains ownership even with a scaled index", () => {
  // The store and load address [rbx+rax*2] through the general bank.
  // Jumping to the load makes the loop cross a block boundary.
  const input=snippet("48891443 eb00 488b1443 ffc9 75f2 cc");
  const {cpu,data}=paged(modules[1][1],input,{tier:1,warmup:4,trace:true,
    lock:1024n,versionedLocks:true,follow:"observed",deopt:true});
  const word=new BigUint64Array(data.buffer,1024,1);
  cpu.frame[0]=4n;
  cpu.frame[1]=256n;
  cpu.frame[2]=42n;
  cpu.frame[3]=input.dataBase;
  assert.equal(cpu.run(2048n),1281n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(new DataView(data.buffer).getBigUint64(98312,true),42n);
  assert(cpu.counters().retired>1024n);
  assert.equal(word[0]&1n,0n);
  assert(word[0]>0n && word[0]<512n,"avoid a lock per store");
});

test("a three-block indexed array reuses a stripe and checks the next page", () => {
  // Store and load [rbx+rax*2] in separate blocks, then advance by 8 bytes.
  const input=snippet("48891443 eb00 488b1443 eb00 83c004 ffc9 75ed cc");
  const mod=modules[1][1];
  const {cpu,data}=paged(mod,input,{tier:1,warmup:4,trace:true,
    lock:1024n,versionedLocks:true,follow:"observed",deopt:true});
  const word=new BigUint64Array(data.buffer,1024,1);
  const view=new DataView(data.buffer);
  cpu.frame[0]=4n;
  cpu.frame[1]=256n;
  cpu.frame[2]=42n;
  cpu.frame[3]=input.dataBase;
  assert.equal(cpu.run(2048n),1793n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.frame[0],1028n);
  assert(cpu.counters().retired>1700n);
  assert.equal(word[0]&1n,0n);
  assert(word[0]>0n && word[0]<512n,"avoid a lock per element");
  for(let i=1;i<=256;++i) assert.equal(view.getBigUint64(98304+i*8,true),42n);
  // The first word fits, but the following store must fault before the load.
  cpu.frame[PC]=input.start;
  cpu.frame[0]=2044n;
  cpu.frame[1]=2n;
  assert.equal(cpu.run(64n),7n);
  assert.equal(view.getBigUint64(98304+4088,true),42n);
  assert.equal(cpu.frame[PC],input.start);
  assert.equal(cpu.frame[STOP],8n);
  assert.equal(cpu.frame[FAULT],input.dataBase+4096n);
  assert.equal(word[0]&1n,0n);
  // Different scales on the same registers still use compact helpers.
  const other=snippet("48891443 eb00 488b1483 eb00 83c004 ffc9 75ed cc");
  const entries=[0,6,12,19];
  const {module}=createPulmuOptimizer(mod)({
    bytes:other.bytes, entries, hints:Uint32Array.from(entries),
    maximum:2n, longMode:true, shared:2,
  });
  const imports=WebAssembly.Module.imports(module).map(i=>i.name);
  assert(imports.includes("m3") && imports.includes("m7"));
});

test("a multi-block record loop reuses a full lease and checks every uncached operand", () => {
  const mod=modules[1][1];
  // First block writes [rbx+36] = [rbx+32]+1. The second sums two
  // fields and branches back. All three fields must fit the same page.
  const input=snippet("8b4320 83c001 894324 eb05 cccccccccc 8b5324 035330 ebe8");
  const entries=[0,16];
  const {module}=createPulmuOptimizer(mod)({
    bytes:input.bytes, entries, hints:Uint32Array.from(entries),
    maximum:2n, longMode:true, shared:2,
  });
  assert(WebAssembly.Module.imports(module).some(i=>i.name==="probe"));
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const words=new BigUint64Array(memory.buffer), f=words.subarray(0,128);
  const va=input.dataBase, host=8192n, lock=1024n;
  const calls=[];
  const env={memory,tagOffset:2048,page(addr,access) {
    assert.equal(words[128]&1n,0n,"publish before the page callback");
    calls.push([addr,access]);
    return space.page(addr,access);
  }};
  bindEngine(Compiler.execution(mod),env,{shared:2});
  const run=new WebAssembly.Instance(module,{env}).exports.f;
  const data=new Uint32Array(memory.buffer,Number(host),1024);
  space.map(va,host,3);
  function enter(rights,off,budget,pc=0) {
    calls.length=0;
    cacheTranslation(words,256,va,host,rights,lock,0n);
    f[PC]=input.start+BigInt(pc);
    f[3]=va+BigInt(off);
    f[LOCK]=lock;
    const retired=run(0n,input.start,0n,0n,budget);
    assert.equal(words[128]&1n,0n);
    return retired;
  }
  data[8]=7;
  data[12]=11;
  assert.equal(enter(3,0,7168n),7168n);
  assert.equal(f[2],19n);
  assert.equal(data[9],8);
  assert.deepEqual(calls,[]);
  assert(words[128]>2n && words[128]<32n,"publish periodically on back edges");
  assert.equal(enter(3,0,3n,16),3n);
  assert.deepEqual(calls,[]);
  assert.equal(enter(1,0,7168n),7168n);
  assert.deepEqual(calls,[[va+32n,1],[va+36n,2]]);
  // Read and write translations of the first page both succeed.
  // They cannot cover the third field on an unmapped second page.
  data[1022]=13;
  assert.equal(enter(0,4056,7n),5n);
  assert.equal(data[1023],14);
  assert.equal(f[PC],input.start+19n);
  assert.equal(f[STOP],7n);
  assert.equal(f[FAULT],va+4104n);
  data[1023]=37;
  assert.equal(enter(3,4060,7n),2n);
  assert.equal(f[PC],input.start+6n);
  assert.equal(f[0],38n);
  assert.equal(f[STOP],8n);
  assert.equal(f[FAULT],va+4096n);
  assert.equal(enter(3,4061,7n),0n);
  assert.equal(f[STOP],26n);
  assert.deepEqual(calls,[]);
  space.map(va,host,1);
  assert.equal(enter(1,0,7n),2n);
  assert.equal(f[STOP],8n);
  assert.equal(f[FAULT],va+36n);
  // A write through an executable alias must return before the jump.
  space.map(va,host,3);
  space.map(input.start,host,5);
  assert.equal(enter(0,0,7n),3n);
  assert.equal(f[STOP],9n);
  assert.equal(f[PC],input.start+9n);
});

test("a two-block record loop keeps both entries and the conditional exit at every budget", () => {
  const mod=modules[1][1];
  // Accumulate the first field, store it, jump, then reload it and add
  // the third field. The conditional edge can precede either label.
  const input=snippet("0303 894304 eb00 8b4304 034308 ffc9 75ef cc");
  for(const entries of [[0,7],[7,0]]) {
    const artifact=createPulmuOptimizer(mod)({
      bytes:input.bytes,entries,hints:Uint32Array.from(entries),
      maximum:2n,longMode:true,shared:2,
    });
    assert(WebAssembly.Module.imports(artifact.module).some(i=>i.name==="probe"));
    const pages={observe(code,longMode,maximum,offer) {
      offer(artifact);
      return {close(){},publish(){}};
    }};
    const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,
      lock:1024n,versionedLocks:true,deopt:true,warmup:4,follow:"observed",trace:true,
      pages:tier?pages:undefined}));
    const start=ref.cpu.frame.slice();
    const word=new BigUint64Array(jit.data.buffer,1024,1);
    function match(offset,trips,budget) {
      for(const {cpu,data} of [ref,jit]) {
        cpu.frame.set(start);
        cpu.frame[PC]=input.start+BigInt(offset);
        cpu.frame[0]=0xfffffffen;
        cpu.frame[1]=trips;
        cpu.frame[3]=input.dataBase;
        new Uint32Array(data.buffer,98304,3).set([1,37,2]);
      }
      assert.equal(jit.run(budget),ref.run(budget));
      assert.equal(word[0]&1n,0n);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.slice(98304,98316),ref.data.slice(98304,98316));
    }
    match(0,1024n,7169n);
    assert.equal(jit.cpu.frame[STOP],11n);
    assert.equal(jit.cpu.frame[0],3070n);
    assert(jit.cpu.counters().retired>7000n);
    assert(word[0]>2n && word[0]<64n);
    for(const offset of entries) {
      for(let n=1n;n<=23n;++n) match(offset,3n,n);
      for(let n=1021n;n<=1032n;++n) match(offset,200n,n);
    }
  }
});

test("a changed indirect target publishes before entering an independent baseline block", () => {
  const mod=modules[1][1];
  // JMP r8 at +3 normally goes to the DEC/JNZ latch at +6. An unrelated
  // entry at +11 can read the same stripe through an outlined move.
  // Put a separate self-loop first so the two-block cycle must be
  // recognized even when it is not the worker's first root.
  const input=snippet("488902 41ffe0 ffc9 75f6 cc 488b03 48894208 cc 488b03 ffc9 75f9 cc");
  const entries=[19,0,6,10,11,26], indirect=(1<<24)|(3<<12)|6;
  const {module}=createPulmuOptimizer(mod)({
    bytes:input.bytes, entries, hints:Uint32Array.from([...entries,indirect]),
    maximum:2n, longMode:true, shared:2,
  });
  assert(WebAssembly.Module.imports(module).some(i=>i.name==="m3"));
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const word=new BigUint64Array(memory.buffer,1024,1);
  const env={memory,page(va,access) {
    assert.equal(word[0]&1n,0n,"publish before the page callback");
    return space.page(va,access);
  }};
  bindEngine(Compiler.execution(mod),env,{shared:2});
  const run=new WebAssembly.Instance(module,{env}).exports.f;
  space.map(input.dataBase,8192n,3);
  const f=new BigUint64Array(memory.buffer,0,128), data=new BigUint64Array(memory.buffer,8192,3);
  data[0]=42n;
  f[LOCK]=1024n;
  for(const [target,retired,stop,pc] of [[6n,1025n,11n,11n],[11n,5n,11n,19n],[12n,2n,1n,12n]]) {
    f[PC]=input.start;
    f[0]=37n;
    f[1]=256n;
    f[2]=input.dataBase+8n;
    f[3]=input.dataBase;
    f[8]=input.start+target;
    assert.equal(run(0n,input.start,0n,0n,2048n),retired);
    assert.equal(f[STOP],stop);
    assert.equal(f[PC],input.start+pc);
    assert.equal(word[0]&1n,0n);
    if(target===6n) assert(word[0]>0n && word[0]<512n);
  }
  assert.deepEqual([...data],[42n,37n,42n]);
});

function ymmSlots(index) {
  return [26,27,88,89].map(i=>i+index*2);
}

test("VEX packed operations use all three registers, zero upper halves and preserve legacy tails", () => {
  // VPXOR ymm1,ymm2,ymm3; VPADDD xmm9,xmm13,xmm12; PXOR xmm2,xmm2;
  // VPSHUFB ymm3,ymm1,ymm3; VZEROUPPER; VZEROALL.
  const input=snippet("c5edefcb c44111fecc 660fefd2 c4e27500db c5f877 c5fc77 cc");
  for(const tier of [0,1,2]) {
    const {cpu}=paged(modules[1][1],input,{tier});
    const f=cpu.frame, read=i=>ymmSlots(i).map(j=>f[j]);
    const put=(i,words)=>ymmSlots(i).forEach((j,k)=>f[j]=words[k]);
    const left=[1n,2n,3n,4n], mask=[0n,0x8080808080808080n,0n,0x8080808080808080n];
    for(const budget of [6n,1n,2n,3n,4n,5n,6n]) {
      f[PC]=input.entry;
      for(let i=0;i<16;i++) put(i,Array(4).fill(55n));
      put(2,left);put(3,mask);
      put(13,[0xffffffffn,0xffffffff00000000n,1n,2n]);
      put(12,[2n,0x100000001n,3n,4n]);
      const initial=Array.from({length:16},(_,i)=>read(i));
      assert.equal(cpu.run(budget),budget);
      const result=initial.map(words=>[...words]);
      result[1]=left.map((x,i)=>x^mask[i]);
      if(budget>=2n) result[9]=[1n,1n,0n,0n];
      if(budget>=3n) result[2]=[0n,0n,3n,4n];
      if(budget>=4n) result[3]=[0x0101010101010101n,0n,0x0303030303030303n,0n];
      if(budget>=5n) for(const words of result) words.fill(0n,budget===5n?2:0);
      for(let i=0;i<16;i++) assert.deepEqual(read(i),result[i],tier+"/"+budget+"/"+i);
    }
  }
});

test("VEX shuffles select independent 128-bit lanes and share the original aliased operands", () => {
  // VSHUFPD ymm1,ymm1,ymm2,9; VPSHUFD ymm3,ymm1,4e; VPUNPCKHQDQ xmm2,xmm3,xmm2.
  const input=snippet("c5f5c6ca09 c5fd70d94e c5e16dd2 cc");
  for(const tier of [0,1,2]) {
    const {cpu}=paged(modules[1][1],input,{tier});
    const f=cpu.frame, read=i=>ymmSlots(i).map(j=>f[j]);
    for(const i of [1,2,3]) ymmSlots(i).forEach((j,k)=>f[j]=BigInt(10*i+k));
    assert.equal(cpu.run(4n),4n);
    assert.deepEqual(read(1),[11n,20n,12n,23n]);
    assert.deepEqual(read(3),[20n,11n,23n,12n]);
    assert.deepEqual(read(2),[11n,21n,0n,0n]);
  }
});

test("a floating VEX exception in the high half leaves the entire destination unchanged", () => {
  for(const single of [false,true]) for(const tier of [0,1,2]) {
    const input=snippet(single?"c5f45ec2 cc":"c5f55ec2 cc");
    const {cpu}=paged(modules[1][1],input,{tier});
    const f=cpu.frame;
    const one=single?0x3f8000003f800000n:0x3ff0000000000000n;
    const three=single?0x3f80000040400000n:0x4008000000000000n;
    const third=single?0x3f8000003eaaaaabn:0x3fd5555555555555n;
    const inf=single?0x7f8000007f800000n:0x7ff0000000000000n;
    for(const ctrl of [0x1f01n,0x1d80n,0x1da4n,0x0f80n,0x1f80n]) {
      f[PC]=input.entry;
      f[58]=ctrl;
      const old=[42n,99n,60n,77n];
      for(let i=0;i<4;i++) {
        f[ymmSlots(0)[i]]=old[i];
        f[ymmSlots(1)[i]]=one;
        f[ymmSlots(2)[i]]=[three,one,one,0n][i];
      }
      const trap=(ctrl&0x1200n)!==0x1200n;
      assert.equal(cpu.run(2n),trap?0n:2n);
      assert.equal(f[58],trap?ctrl:ctrl|0x24n);
      assert.deepEqual(ymmSlots(0).map(j=>f[j]),trap?old:[third,one,one,inf]);
      if(trap) {
        assert.equal(f[PC],input.entry);
        assert.equal(f[STOP],19n);
      }
    }
  }
});

test("VEX zeroing in compatibility mode is limited to the eight visible registers", () => {
  const input=snippet("c5f877 c5fc77 cc");
  Object.assign(input,{longMode:false,start:0x1000n,entry:0x1000n,dataBase:0x4000n});
  for(const tier of [0,1,2]) {
    const {cpu}=paged(modules[1][1],input,{tier,longMode:false});
    for(let i=0;i<16;i++) for(const j of ymmSlots(i)) cpu.frame[j]=55n;
    for(let part=0;part<2;part++) {
      assert.equal(cpu.run(1n),1n);
      for(let i=0;i<16;i++) for(const j of ymmSlots(i))
        assert.equal(cpu.frame[j],i>=8||(!part&&j<88)?55n:0n);
    }
  }
});

test("VEX moves check the full YMM range and alignment before modifying either page or register", () => {
  for(const aligned of [false,true]) for(const tier of [0,1,2,"warm"]) for(const shared of [0,1,2]) {
    const input=snippet(aligned?"c5fd6f03 c5fd7f02 cc":"c5fe6f03 c5fe7f02 cc");
    input.data=Buffer.alloc(8192);
    const {cpu,data,getData}=paged(modules[1][1],input,{
      tier:tier==="warm"?1:tier,warmup:tier==="warm"?1:0,trace:true,
      lock:shared?1024n:null,versionedLocks:shared===2,
    });
    const lock=new BigUint64Array(data.buffer,1024,1);
    const f=cpu.frame, slots=ymmSlots(0);
    const read=()=>slots.map(j=>f[j]);
    const values=Uint8Array.from({length:32},(_,i)=>i*7+1);
    const words=[...new BigUint64Array(values.buffer)];
    function run(src,dst) {
      f[PC]=input.entry;
      f[3]=input.dataBase+BigInt(src);
      f[2]=input.dataBase+BigInt(dst);
      const n=cpu.run(3n);
      assert.equal(lock[0]&1n,0n);
      return n;
    }
    for(let tail=0;tail<=32;tail++) {
      const p=4096-tail;
      data.set(values,98304);
      data.fill(0xaa,98304+4064,98304+4096);
      data.fill(0xaa,90112,90112+32);
      const ok=!aligned||p%32===0;
      assert.equal(run(0,p),ok?3n:1n);
      if(!ok) {
        assert.equal(f[STOP],6n);
        assert.equal(f[FAULT],input.dataBase+BigInt(p));
      }
      for(let i=0;i<32;++i) assert.equal(getData(p+i),ok?values[i]:0xaa);
      for(const j of slots) f[j]=77n;
      assert.equal(run(p,64),ok?3n:0n);
      assert.deepEqual(read(),ok?words:Array(4).fill(77n));
      if(ok) assert.deepEqual(data.slice(98368,98400),values);
    }
    for(const n of [1,7,8,15,16,17,24,31]) {
      const p=8192-n;
      const fault=input.dataBase+BigInt(aligned?p:8192);
      data.fill(0xab,90112+4064,90112+4096);
      assert.equal(run(0,p),1n);
      assert.equal(f[STOP],aligned?6n:8n);
      assert.equal(f[PC],input.entry+4n);
      assert.equal(f[FAULT],fault);
      assert(data.slice(90112+4064,90112+4096).every(x=>x===0xab));
      for(const j of slots) f[j]=99n;
      assert.equal(run(p,0),0n);
      assert.equal(f[STOP],aligned?6n:7n);
      assert.equal(f[FAULT],fault);
      assert.deepEqual(read(),Array(4).fill(99n));
    }
    if(tier==="warm") assert(cpu.counters().retired>0n);
  }
});

test("outlined XMM moves check alignment before translation and preserve both halves on a fault", () => {
  const input=snippet("0f2803 0f2902 cc");
  const imports=new Set();
  const pages={observe:()=>({publish({module}) {
    for(const {name} of WebAssembly.Module.imports(module)) imports.add(name);
  }})};
  const {cpu,data}=paged(modules[1][1],input,{tier:1,warmup:2,trace:true,
    lock:1024n,versionedLocks:true,follow:"observed",deopt:true,pages});
  const bytes=Uint8Array.from({length:16},(_,i)=>17*i);
  data.set(bytes,98304);
  const run=(from,to)=>{
    cpu.frame[PC]=input.start;
    cpu.frame[3]=input.dataBase+from;
    cpu.frame[2]=input.dataBase+to;
    return cpu.run(10n);
  };
  for(let i=0;i<6;i++) assert.equal(run(0n,16n),3n);
  assert(imports.has("m8") && imports.has("m9"));
  assert.deepEqual(data.slice(98320,98336),bytes);
  data.fill(0x7a,98320,98336);
  cpu.frame[26]=1n;
  cpu.frame[27]=2n;
  assert.equal(run(4095n,16n),0n);
  assert.equal(cpu.frame[STOP],6n);
  assert.equal(cpu.frame[FAULT],input.dataBase+4095n);
  assert.deepEqual([...cpu.frame.slice(26,28)],[1n,2n]);
  assert.equal(run(0n,17n),1n);
  assert.equal(cpu.frame[STOP],6n);
  assert.equal(cpu.frame[FAULT],input.dataBase+17n);
  assert.equal(cpu.frame[PC],input.start+3n);
  assert(data.slice(98320,98336).every(x=>x===0x7a));
});

test("baseline stores release even a zero-address stripe before callbacks, faults and short exits", () => {
  const mod=modules[1][1], input=snippet("488903 488b0b 488902 ebf5");
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const words=new BigUint64Array(memory.buffer,0,32);
  const unlocked=()=>{
    for(const i of [0,8,16,24]) assert.equal(Atomics.load(words,i)&1n,0n);
  };
  const page=space.page;
  space.page=(va,access)=>{unlocked();return page(va,access);};
  const cpu=new PagedCpu(mod,{space,frame:1024n,maximum:1n,tier:1,warmup:4,trace:true,
    lock:0n,lockMask:192n,versionedLocks:true,follow:"observed",deopt:true});
  new Uint8Array(memory.buffer).set(input.bytes,4096);
  const a=input.dataBase,b=a+4096n;
  space.map(input.start,4096n,5);
  space.map(a,16384n,3);
  space.map(b,20480n,3);
  cpu.frame[PC]=input.start;
  cpu.frame[0]=42n;
  cpu.frame[3]=a;
  cpu.frame[2]=a+8n;
  assert.equal(cpu.run(400n),400n);
  assert.equal(cpu.frame[1],42n);
  assert(cpu.counters().retired>0n);
  unlocked();
  const before=words[0];
  assert.equal(cpu.run(400n),400n);
  unlocked();
  assert(words[0]>before && words[0]-before<400n);
  cpu.frame[2]=b;
  assert.equal(cpu.run(404n),404n);
  unlocked();
  assert.equal(new DataView(memory.buffer).getBigUint64(20480,true),42n);
  assert.equal(cpu.run(5n),5n);
  unlocked();
  assert.equal(cpu.frame[PC],input.start+3n);
  assert.equal(cpu.run(3n),3n);
  space.unmap(b);
  cpu.frame[0]=93n;
  assert.equal(cpu.run(40n),2n);
  assert.equal(cpu.frame[STOP],8n);
  assert.equal(cpu.frame[PC],input.start+6n);
  assert.equal(cpu.frame[FAULT],b);
  unlocked();
  assert.equal(new DataView(memory.buffer).getBigUint64(16384,true),93n);
});

test("the Windows worker isolates sole-thread code across peer registration and retirement", () => {
  const mod=modules[1][1],input=snippet("488903 48ffc0 ebf8");
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  new Uint8Array(memory.buffer).set(input.bytes,4096);
  space.map(input.start,4096n,5);
  space.map(input.dataBase,16384n,3);
  const f=new BigUint64Array(memory.buffer,0,128),lock=new BigUint64Array(memory.buffer,1024,1);
  f[PC]=input.start;
  f[3]=input.dataBase;
  f[LOCK]=1024n;
  const shared=[];
  const pages={observe:()=>({publish:a=>shared.push(a)})};
  const core={pulmuPage:space.page,pulmuEpoch:()=>space.epoch()};
  const source=pulmuRunnerSources(new Uint8Array())["run.js"];
  const create=new Function(source+"\nreturn createPulmuProcessor")();
  const run=create(null,core,memory,1n,String,{cpuCompiler:mod,jit:{pages}});
  function cycle(sole) {
    const value=f[0];
    assert.equal(run(0n,6000n,0,sole),6000n);
    assert.equal(f[PC],input.start);
    assert.equal(f[0],value+2000n);
    assert.equal(new BigUint64Array(memory.buffer,16384,1)[0],value+1999n);
    assert.equal(f[LOCK],1024n);
    assert.equal(lock[0]&1n,0n);
  }
  cycle(1);
  const warm=lock[0];
  cycle(1);
  assert.equal(lock[0],warm);
  assert.equal(shared.length,0);
  cycle(0);
  assert(shared.length>0);
  const contended=lock[0];
  cycle(undefined); // Previous process images supply no exclusivity proof.
  assert(lock[0]>contended);
  const before=lock[0];
  cycle(1);
  assert.equal(lock[0],before);
  cycle(0);
  assert(lock[0]>before);
});

test("baseline loops keep independent stack, segment and data translations across reads", () => {
  // mov [rsp],rax / mov rcx,gs:[30h] / mov rdx,[rbx] / jmp start
  const input=snippet("48890424 65488b0c2530000000 488b13 ebee");
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const mod=modules[1][1],space=new PageSpace(mod,memory);
  const words=new BigUint64Array(memory.buffer);
  const [stack,teb,data]=[0n,4096n,8192n].map(n=>input.dataBase+n);
  const page=space.page;
  let calls=0;
  function unlocked() {
    for(const i of [0,8,16,24]) assert.equal(Atomics.load(words,i)&1n,0n);
  }
  space.page=(va,access)=>{
    unlocked();
    if(access!==4) ++calls;
    return page(va,access);
  };
  const cpu=new PagedCpu(mod,{space,frame:1024n,maximum:1n,tier:1,warmup:4,trace:true,
    lock:0n,lockMask:192n,versionedLocks:true,follow:"observed",deopt:true});
  new Uint8Array(memory.buffer).set(input.bytes,4096);
  space.map(input.start,4096n,5);
  space.map(stack,16384n,3);
  space.map(teb,20480n,1);
  space.map(data,24576n,1);
  words[20480/8+6]=23n;
  words[24576/8]=37n;
  cpu.frame[PC]=input.start;
  cpu.frame[0]=51n;
  cpu.frame[3]=data;
  cpu.frame[4]=stack;
  cpu.frame[25]=teb;
  assert.equal(cpu.run(400n),400n);
  calls=0;
  const before=words[0];
  assert.equal(cpu.run(400n),400n);
  unlocked();
  assert.equal(calls,3);
  assert(words[0]>before && words[0]-before<200n);
  assert.equal(cpu.frame[1],23n);
  assert.equal(cpu.frame[2],37n);
  // A saturated generation must fall back to exclusive ownership
  // without waiting on a second stripe under the stack write lock.
  words[8]=0xfffffffffffffffen;
  cpu.frame[0]=67n;
  assert.equal(cpu.run(400n),400n);
  unlocked();
  assert.equal(words[8],0xfffffffffffffffen);
  assert.equal(words[16384/8],67n);
  assert.equal(cpu.frame[1],23n);
  // The same physical stripe may be read through an independent alias.
  space.unmap(teb);
  space.map(teb,16384n,1);
  cpu.frame[25]=teb-48n;
  assert.equal(cpu.run(400n),400n);
  assert.equal(cpu.frame[1],67n);
  unlocked();
});

test("prepared additive loops respect every instruction boundary and the exact promotion visit", () => {
  const bodies=[
    "4801d8 4801d8 4829d0 ffc9", "01c8 01c8 29ca ffc9",
    "48ffc0 48ffce 48ffc9", "4801c8 4883e803 4883c1ff",
    "48ffc0 4829c8 4883e901", "4883c001 90 4883c002 ffc9",
    // An evolving source, mixed widths and flag reads are not independent.
    "4801c8 ffc9", "4801d8 4801c3 ffc9", "4801c0 ffc9",
    "4883c0ff 83c001 ffc9", "4883c003 4883d300 ffc9",
    "48ffc9 48ffc0 48ffc9",
  ];
  for(const body of bodies) {
    const width=body.replaceAll(" ","").length/2;
    const input=snippet(body+"75"+(254-width).toString(16)+"cc");
    const per=BigInt(body.split(" ").length+1);
    const ref=paged(modules[1][1],input,{tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for(const tier of [0,1]) {
      let compilations=0;
      const fast=paged(modules[1][1],input,{
        tier,trace:true,warmup:13,follow:"observed",deopt:true,
        onCompile(){++compilations;},
      });
      function check(budget,count,reset=true) {
        if(reset) for(const {cpu} of [ref,fast]) {
          cpu.frame.set(initial);
          cpu.frame[0]=0xfffffffffffffffen;
          cpu.frame[1]=count;
          cpu.frame[2]=0x8000000000000001n;
          cpu.frame[3]=0xfedcba9876543210n;
          cpu.frame[6]=0xaaaaaaaa55555555n;
          writeFlags(cpu.frame,budget%2n?0xad7n:0x202n);
        }
        const label=[body,tier,budget,count].join("/");
        assert.equal(fast.run(budget),ref.run(budget),label);
        assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
      }
      // Enter at an exact loop head. A partial quantum cannot finish
      // the cold countdown, so it exercises preparation on visit six.
      for(let i=0;i<6;++i) check(per,41n);
      if(tier===1) {
        check(per*7n,41n);
        assert.equal(compilations,0,body);
        check(per,41n,false);
        assert.equal(compilations,1,body);
      } else {
        for(const start of [0n,1n,11n,0x12340000000bn,0xffffffffffffffffn])
          for(let budget=per*5n-1n;budget<=per*11n+1n;++budget)
            check(budget,start);
        assert.equal(compilations,0);
      }
    }
  }
});

test("affine prefixes reuse the header translation and preserve split faults at the loop PC", () => {
  const mod=modules[1][1],compiler=new Compiler(mod);
  for (const tier of [2,3]) for (const compact of [false,true]) for (const width of [1,2,4,8]) {
    const op=({1:"0203",2:"660303",4:"0303",8:"480303"})[width];
    const input=snippet(op+" ffc1 39d1 7200 cc");
    input.bytes[input.bytes.length-2]=1-input.bytes.length;
    input.data=Buffer.alloc(8192,0x5a);
    const report=compiler.measureNext();
    compiler.load(input.bytes,input.start,true);
    const module=new WebAssembly.Module(compiler.compile([input.start],2n,{
      tier,paged:true,shared:2,relocate:true,deopt:compact,
      hints:tier===3?undefined:Uint32Array.of(0),
    }));
    const label=[tier,compact,width].join("/");
    assert.equal(report(performance.now()).affineUnrolled,1,label);
    const pages={observe(_code,_mode,_max,offer) {
      offer({module,starts:[0],deopt:compact,tier});
      return {close(){},publish(){}};
    }};
    const config={lock:1024n,lockMask:448n,versionedLocks:true};
    const jit=paged(mod,input,{...config,tier:1,warmup:1,trace:true,deopt:compact,pages});
    const ref=paged(mod,input,{...config,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    function check(at,budget,limit=91n) {
      for (const {cpu} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[0]=0xfedcba98fffefdfcn;
        cpu.frame[2]=limit;
        cpu.frame[3]=input.dataBase+BigInt(at);
        writeFlags(cpu.frame,0xad7n);
      }
      const why=[label,at,budget,limit].join("/");
      assert.equal(jit.run(budget),ref.run(budget),why);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,why);
    }
    for (let budget=0n;budget<=82n;budget++) check(7,budget);
    for (const limit of [1n,2n,3n,4n,5n,9n,39n]) check(8,173n,limit);
    assert(jit.cpu.counters().retired>0n,label);
    check(4095,163n);
    for (const {space} of [ref,jit]) space.unmap(input.dataBase+4096n);
    check(4096,171n);
    assert.equal(jit.cpu.frame[PC],input.start);
    assert.equal(jit.cpu.frame[STOP],7n);
    check(4095,153n);
    for (const {space} of [ref,jit]) {
      space.map(input.dataBase+4096n,90112n,1);
      space.map(input.dataBase,81920n,1);
    }
    check(4095,241n);
    check(12,117n);
  }
});

test("affine prefixes with moving bounds keep ordered exits, mixed widths and scalar flags", () => {
  const mod=modules[1][1],compiler=new Compiler(mod);
  const flags=[0x72,0x73,0x76,0x77,0x7c,0x7d,0x7e,0x7f];
  const starts=[0n,1n,4n,17n,64n,0x7ffffff0n,0x80000000n,0xfffffff0n,0x100000007n,
    0x7ffffffffffffff0n,0x8000000000000000n,0xfffffffffffffff0n,0xffffffffffffffffn];
  function build(body,cc,tier) {
    const input=snippet(body+"0000 cc");
    input.bytes.set([cc,1-input.bytes.length],input.bytes.length-3);
    const start=0x10000000n;
    const report=compiler.measureNext();
    compiler.load(input.bytes,start,true);
    const raw=compiler.compile([start],2n,{tier,paged:true,shared:2,relocate:true,
      deopt:true,hints:tier===3?undefined:Uint32Array.of(0)});
    return {input,module:new WebAssembly.Module(raw),cost:report(performance.now())};
  }
  for (const [body,branches,folded] of [
    ["4801c8 4883c104 4839d1",flags,true],
    ["4801c8 4883e908 4883c203 4839d1",flags,true],
    ["01c8 83c104 83ea02 39d1",flags,true],
    ["01c8 83c104 81f900010000",flags,true],
    ["4831c8 4883e903 4839d1",flags,false],
    ["0fafc0 83c103 83c202 39d1",flags,false],
    ["4801c8 4883e902",[0x75],true],
    ["4801c8 4883c104",[0x75],true],
    ["488d0440 48ffc9",[0x75],true],
    ["8d4440fe 83e901",[0x75],true],
    ["4801c8 ffc9",[0x75],true],
    ["4801c8 48ffc1 4883c203 4839d1",[0x75],true],
    ["4801c8 4889d0 4801da 4883e901 4885c9",[0x75],true],
    ["0fafc0 39d8 0f4cd8 83c101 81f980000000",[0x75],false],
  ]) for (const cc of branches) for (const tier of [2,3]) {
    const {input,module,cost}=build(body,cc,tier);
    const label=[body,cc,tier].join("/");
    assert.equal(cost.affineLoops,Number(folded),label);
    assert.equal(cost.affineUnrolled,Number(!folded),label);
    const pages={observe(_code,_mode,_max,offer) {
      offer({module,starts:[0],deopt:true,tier});
      return {close(){},publish(){}};
    }};
    const config={lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...config,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...config,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    function check(n,d,budget) {
      for (const {cpu} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[0]=0xfffffffffffffffen;
        cpu.frame[1]=n;
        cpu.frame[2]=BigInt.asUintN(64,n+d);
        cpu.frame[3]=0xfedcba9876543210n;
        writeFlags(cpu.frame,budget%2n?0xad7n:0x202n);
      }
      const why=[label,n,d,budget].join("/");
      assert.equal(jit.run(budget),ref.run(budget),why);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,why);
    }
    for (const n of starts) for (const d of [-251n,-51n,-1n,0n,1n,4n,25n,252n]) {
      check(n,d,172n+(BigInt.asUintN(8,n+d)));
    }
    for (let budget=0n;budget<=130n;budget++) check(71n,162n,budget);
    assert(jit.cpu.counters().retired>0n);
  }
  for (const [body,cc] of [
    ["4801d9 4839d1",0x7c], ["4831da 48ffc1 4839d1",0x7c],
    ["48ffc1 4839d1 4831db",0x7c], ["48ffc1 488b02 4839d1",0x7c],
    ["4883c104 4839d1 4883c302",0x7c], ["4811d0 48ffc1",0x75],
    ["4889d8 01d3 ffc9",0x75], ["488902 48ffc1",0x75],
  ]) {
    const {cost}=build(body,cc,2);
    assert.equal(cost.affineLoops+cost.affineUnrolled,0,body);
  }
  // Couple dissimilar register recurrences and exercise parallel
  // assignment. The counter width varies independently of the matrix.
  const linear=["01d0","29d8","01c3","29da","8d0440","8d544302","8d5c50fe",
    "83c07f","83ea80","87d8","89d3","01c8","29ca","ffcb","ffc0"];
  const mixed=["0fafc2","4831d8","c1e803","4889d3","0fb6d4","4839c3 480f4cda",
    "21c2","48c1c30b","0fafd8","486bd3fb","4892","8d1442"];
  let seed=0x325fb625, folded=0, unrolled=0;
  function next() {
    seed=(Math.imul(seed,1664525)+1013904223)>>>0;
    return seed;
  }
  for (let trial=0;trial<192;trial++) {
    const nonlinear=trial>=128,pool=nonlinear?mixed:linear;
    const n=1+next()%(nonlinear?6:14),prefix=!nonlinear && (trial&1)?"48":"";
    let body="";
    for (let i=0;i<n;i++) body+=prefix+pool[next()%pool.length]+" ";
    body+=(nonlinear?"4831c2 ":"")+(trial&2?"48":"")+"ffc9";
    const tier=trial%3 ? 2:3;
    const {input,module,cost}=build(body,0x75,tier);
    if (!nonlinear) assert.equal(cost.affineLoops+cost.inductions,1,body);
    folded+=cost.affineLoops;
    unrolled+=cost.affineUnrolled;
    const pages={observe(_code,_mode,_max,offer) {
      offer({module,starts:[0],deopt:true,tier});
      return {close(){},publish(){}};
    }};
    const cfg={lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...cfg,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...cfg,tier:0,reference:true});
    const state=ref.cpu.frame.slice();
    for (let i=0;i<18;i++) {
      for (let r=0;r<4;r++) state[r]=(BigInt(next())<<32n)|BigInt(next());
      state[1]=BigInt(1+next()%150)+(i===0 ? 0x100000000n:0n);
      const budget=BigInt(1+next()%1024);
      writeFlags(state,budget%2n?0xad7n:0x202n);
      ref.cpu.frame.set(state);
      jit.cpu.frame.set(state);
      const label=[trial,body,i,budget].join("/");
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
    }
  }
  assert(folded>=100);
  assert(unrolled>=48);
});

test("compiled countdown prefixes preserve wrap, carry and every exit budget across tiers", () => {
  const mod=modules[1][1],compiler=new Compiler(mod);
  const options={lock:1024n,versionedLocks:true};
  for(const [body,accepted] of [
    ["4801d8 4801d8 4829d0 ffc9",true], ["01c8 01c8 29ca ffc9",true],
    ["48ffc0 48ffce 48ffc9",true], ["4801c8 4883e803 4883c1ff",true],
    ["48ffc0 4829c8 4883e901",true], ["4883c001 90 4883c002 ffc9",true],
    ["4801c8 48ffc9",true], ["ffc9",true],
    ["4801c8 ffc9",false], ["4801d8 4801c3 ffc9",false],
    ["4801c0 ffc9",false], ["4883c0ff 83c001 ffc9",false],
    ["4883c003 4883d300 ffc9",false], ["48ffc9 48ffc0 48ffc9",false],
    ["66ffc0 ffc9",false], ["ffc9 90",false],
  ]) {
    const input=snippet(body+"75"+(254-body.replaceAll(" ","").length/2).toString(16)+"cc");
    const per=BigInt(body.split(" ").length+1);
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for(const tier of [1,2,3]) {
      const metrics=compiler.measureNext();
      compiler.load(input.bytes,0x10000000n);
      const raw=compiler.compile([0x10000000n],2n,{tier,paged:true,shared:2,relocate:true,
        deopt:true,hints:tier===3?undefined:Uint32Array.of(0)});
      assert.equal(metrics(performance.now()).inductions,Number(accepted),body+" "+tier);
      const module=new WebAssembly.Module(raw);
      const pages={observe(_code,_mode,_maximum,receive) {
        receive({module,starts:[0],deopt:true,tier});
        return {close(){},publish(){}};
      }};
      const fast=paged(mod,input,{...options,tier:1,warmup:4,trace:true,deopt:true,pages});
      for(const n of [0n,1n,2n,9n,0x12340000000bn,0xffffffffffffffffn]) {
        for(const budget of [1n,per,2n*per-1n,2n*per,6n*per+1n,9n*per-1n,9n*per,11n*per]) {
          for(const {cpu} of [ref,fast]) {
            cpu.frame.set(initial);
            cpu.frame[0]=0xfffffffffffffffen;
            cpu.frame[1]=n;
            cpu.frame[2]=0x8000000000000001n;
            cpu.frame[3]=0xfedcba9876543210n;
            cpu.frame[6]=0xaaaaaaaa55555555n;
            writeFlags(cpu.frame,budget%2n?0xad7n:0x202n);
          }
          const label=[body,tier,n,budget].join("/");
          assert.equal(fast.run(budget),ref.run(budget),label);
          assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
        }
      }
      assert(fast.cpu.counters().retired>0n);
      if(body==="4801c8 48ffc9") {
        // A product may wrap before division. Use an exact integer
        // oracle for a prefix too large for instruction-by-instruction replay.
        const env={memory:fast.space.memory,page:fast.space.page};
        const f=new WebAssembly.Instance(module,{env}).exports.f;
        for(const trips of [0x4000000000000000n,0x4000000000000001n]) {
          const frame=fast.cpu.frame;
          frame.set(initial);
          frame[1]=0xffffffffffffffffn;
          const budget=trips*per;
          assert.equal(BigInt.asUintN(64,f(0n,input.start,0n,0n,budget)),budget);
          assert.equal(frame[0],BigInt.asUintN(64,-trips*(trips+1n)/2n));
          assert.equal(frame[1],0xffffffffffffffffn-trips);
          assert.equal(frame[PC],input.start);
        }
      }
    }
  }
});

test("cold countdowns preserve carry, widths and instruction charges without crossing the budget", () => {
  const bodies=[
    ["0500000080 ffc9",true],["4883e801 48ffc9",true],
    ["4801d8 48ffc9",true],["ffc0 48ffcb ffc9",true],
    ["4831d8 83ce09 4983e0fe 4883e901",true],["4801d8 83c1ff",true],
    ["48ffc8 4883c1ff",true],["4883e807 83e901",true],
    ["4801c8 ffc9",false], // changing addend
    ["4883c004 4831c3 ffc9",false], // dependent outputs
    ["4883c001 4883c002 ffc9",false],["4883d000 ffc9",false],
    ["488b02 ffc9",false],["66050100 ffc9",false],
  ];
  for(const [body,eligible] of bodies) for(const times of [7n,8n]) {
    const width=body.replaceAll(" ","").length/2;
    const code=body+"75"+(254-width).toString(16)+"cc";
    const per=BigInt(body.split(" ").length+1);
    for(const extra of [-1n,0n,1n]) {
      const prefix=times===7n?"90":"";
      const input=snippet(prefix+code);
      const budget=per*times+extra+BigInt(prefix.length/2);
      const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
        tier,reference:tier===0,follow:"observed",warmup:2,trace:true,deopt:true,
      }));
      for(const {cpu} of [ref,jit]) {
        cpu.frame[0]=0xfffffffffffffffen;
        cpu.frame[1]=times;
        cpu.frame[2]=input.dataBase;
        cpu.frame[3]=0x8000000080000001n;
        cpu.frame[6]=0xcafe000000000000n;
        cpu.frame[8]=0xeeeefff0ffffffffn;
        writeFlags(cpu.frame,times===7n?0x2d7n:0x202n);
      }
      assert.equal(jit.run(budget),ref.run(budget),code);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,code);
      assert.equal(jit.cpu.counters().retired===0n,eligible && extra>=0n,code);
    }
  }
});

test("direct branches expose complete flags at slice ends, cold exits and faults", () => {
  // CMP EAX,3. The fallthrough INC keeps CF and the following ADC uses
  // it. The taken arm may overwrite every flag or fault before the write.
  for(const code of [
    "83f803 7405 ffc2 11d6 cc 01f2 cc",
    "83f803 7405 ffc2 11d6 cc 130b cc",
    "83f803 7405 11d6 ffc2 cc 9f cc",
    "83f803 7405 89d0 8b03 cc 01f2 cc", // only the taken arm overwrites the flags
    "83f803 eb00 ffc2 11d6 cc",
    "ffca eb00 11f2 cc",
    "83c003 eb00 89d0 01f2 cc", // overwrite EAX before updating flags
    "83c003 eb00 89c2 89d0 01f2 cc", // original EAX is copied first
    "83c003 eb00 0f92c1 01f2 cc", // SETB reads CF before the update
    "83c003 eb00 89d0 8b03 01f2 cc", // fault before the update
    "830303 eb00 89d0 01f2 cc", // fault on a read-modify-write
    "833b03 7405 89d0 01f2 cc 11d6 cc", // memory CMP, both outcomes and fault
  ]) {
    const input=snippet(code);
    for(const soleThread of [true,false]) {
      const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,soleThread,
        lock:1024n,versionedLocks:true,trace:true,warmup:1,follow:true,deopt:true}));
      const initial=ref.cpu.frame.slice();
      function check(a,budget) {
        for(const {cpu} of [ref,jit]) {
          const f=cpu.frame;
          f.set(initial);
          writeFlags(f,0xad7n);
          f[0]=a;
          f[2]=0x7fffffffn;
          f[3]=(code.startsWith("833b") || code.startsWith("8303")) && a<4n ? input.dataBase : 0x12345n;
          if(f[3]===input.dataBase) new DataView(f.buffer).setUint32(98304,Number(a),true);
          f[6]=0x80000001n;
        }
        assert.equal(jit.run(budget),ref.run(budget));
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      }
      for(const a of [1n,3n,0x80000000n,4n,3n,0n]) {
        for(let n=0n;n<=7n;++n) check(a,n);
      }
      assert(jit.cpu.counters().retired>0n,code);
    }
  }
});

test("partial flag overwrites preserve all inputs on short slices and precise faults", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const longMode of [true,false]) for (const prefix of [
    "f8", // CLC
    "f5", // CMC reads the incoming carry.
    "f90f94c1", // STC / SETZ CL
    "fec1", // INC CL leaves carry intact.
    "f88b07", // Fault before the overwrite.
    "f97402", // JE can leave before the overwrite.
  ]) {
    const input=snippet("83f803 eb00 "+prefix+" 01f2 8b1f cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x300000n;
      input.sp=input.dataBase+4088n;
    }
    const entries=[0,5];
    const result=optimize({tier:"tier1",bytes:input.bytes,entries,hints:Uint32Array.from(entries),
      longMode,maximum:2n,shared:2});
    assert(result.module);
    const pages={observe(_code,_mode,_max,offer) {offer(result);return {close(){},publish(){}};}};
    const setup={longMode,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...setup,tier:0,reference:true});
    const jit=paged(mod,input,{...setup,tier:1,warmup:3,trace:true,deopt:true,pages});
    const initial=ref.cpu.frame.slice();
    for (const at of entries) for (const value of [0n,3n,0x80000000n]) {
      for (const addr of [0n,input.dataBase]) for(let n=0n;n<=9n;++n) {
        const f=jit.cpu.frame;
        f.set(initial);
        f[0]=value;
        f[2]=0x7fffffffn;
        f[6]=0xffffffffn;
        f[7]=addr;
        f[PC]=input.start+BigInt(at);
        writeFlags(f,0x2d7n);
        ref.cpu.frame.set(f);
        const label=[longMode,prefix,at,value,addr,n].join("/");
        assert.equal(jit.run(n),ref.run(n),label);
        assert.deepEqual(f,ref.cpu.frame,label);
      }
    }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("a reduced back edge preserves all registers and flags at every budget and on the next fault", () => {
  // ADC carries CF across DEC. A stable load must be repeated, while
  // incrementing the address can fault on a later iteration.
  for (const [body,offset] of [
    ["4811d8 ffc9",0],["480302 480302 ffc9",24],["488b02 024207 0fb6c0 ffc9",24],
    ["4889d8 4889d3 ffc9",0], // RBX carries to a direct MOV without an arithmetic node.
    ["4801d8 488902 ffc9",24],["488902 4889d8 ffc9",56],
    ["4801d8 488902 4883c208 ffc9",4088], // Second store crosses into an unmapped page.
    ["480302 4883c208 ffc9",4088],["488702 ffc9",32],
  ]) {
    const length=body.replaceAll(" ","").length/2;
    const input=snippet(body+"75"+(254-length).toString(16)+"cc");
    for(const shared of [false,true]) {
      const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
        tier,...(shared?{lock:1024n,versionedLocks:true}:{}),
        deopt:true,warmup:3,follow:"observed",trace:true,
      }));
      const start=ref.cpu.frame.slice();
      function check(n,at) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          cpu.frame[0]=0xfffffffffffffff9n;
          cpu.frame[1]=13n;
          cpu.frame[2]=input.dataBase+BigInt(at);
          cpu.frame[3]=0x8000000000000003n;
          writeFlags(cpu.frame,0x2d7n);
          new DataView(data.buffer).setBigUint64(98304+at,0x8877665544332211n,true);
        }
        assert.equal(jit.run(n),ref.run(n));
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
        assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
      }
      check(200n,0);
      assert(jit.cpu.counters().retired>0n);
      for(let n=0n;n<=69n;n++) check(n,offset);
    }
  }
});

test("stable loop translations keep every memory effect and exit on private and shared CPUs", () => {
  const mod=modules[1][1];
  const snippets=[
    // PUSH includes the pre-decrement value of RSP, then three POPs.
    "50 52 54 4158 5a 58 4801d0 ffc9 75f2 cc",
    // Store, store, load from the newly written word, add.
    "488903 48894b08 488b13 4801d0 ffc9 75ef cc",
    // Same sequence with a moving base. Caching the old address
    // would also hide the first access to the unmapped page.
    "488903 48894b08 488b13 4883c308 ffc9 75ee cc",
    // An unbalanced PUSH pair changes the address of both stores.
    "50 51 59 ffc9 75f9 cc",
    // Read the last complete write, even with duplicate destinations.
    "488903 48890b 488b13 4801d0 ffc9 75f0 cc",
    // An overlapping dword changes the high half of the qword.
    "488903 894b04 488b13 4801d0 ffc9 75f0 cc",
    // Both reloads come from the group. DEC preserves the carry of ADD.
    "488903 48895308 488b03 48034308 ffc9 75ee cc",
    // A store that changes its source on the next trip.
    "488903 488b13 4801d0 ffc9 75f3 cc",
  ];
  for(const soleThread of [true,false]) for(const [i,code] of snippets.entries()) {
    const input=snippet(code);
    const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,trace:true,soleThread,
      warmup:2,follow:"observed",deopt:true,lock:1024n,versionedLocks:true}));
    const initial=ref.cpu.frame.slice();
    function check(n,offset=1024n) {
      const ret=[];
      for(const vm of [ref,jit]) {
        const f=vm.cpu.frame;
        f.set(initial);
        f[0]=7n;
        f[1]=41n;
        f[2]=13n;
        f[3]=input.dataBase+offset;
        f[4]=input.dataBase+512n;
        ret.push(vm.run(BigInt(n)));
      }
      assert.equal(ret[0],ret[1],code);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,code+" budget "+n);
      assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
      assert.equal(jit.data[1024]&1,0);
    }
    check(512);
    check(512);
    assert(jit.cpu.counters().retired>0n);
    for(let n=0;n<55;n++) check(n);
    for(const n of [89,128,245,246,247,255,256,257,328,329,1024]) check(n);
    if(i===2) {
      check(512,4072n);
      assert.equal(jit.cpu.frame[STOP],8n);
      assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n);
    }
    for(const vm of [ref,jit]) vm.space.map(input.dataBase,98304n,1);
    check(512);
    assert.equal(jit.cpu.frame[STOP],8n);
  }
});

test("loop forwarding rechecks read access and its physical page even on a stripe collision", () => {
  const input=snippet("488903 488b13 4801d0 ffc9 75f3 cc");
  for(const shared of [false,2]) {
    const compiler=new Compiler(modules[1][1]);
    compiler.load(input.bytes,input.start);
    const bytes=compiler.compile([input.start],2n,{paged:true,tier:1,deopt:true,shared});
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const f=new BigUint64Array(memory.buffer);
    const write=8192n, read=16384n;
    f[Number(read)/8]=7n;
    let readable=true;
    const env={memory,page:(_va,kind)=>kind===2?write:readable?read:-1n};
    const run=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
    function reset() {
      f[0]=11n;
      f[1]=1024n;
      f[3]=input.dataBase;
      f[PC]=input.start;
      f[STOP+2]=1024n;
      f[STOP+3]=0n;
    }
    reset();
    assert.equal(run(0n,input.start,0n,0n,5120n),5120n);
    assert.equal(f[0],11n+1024n*7n);
    assert.equal(f[Number(write)/8],11n+1023n*7n);
    assert.equal(f[128]&1n,0n);
    reset();
    readable=false;
    assert.equal(run(0n,input.start,0n,0n,5120n),1n);
    assert.equal(f[STOP],7n);
    assert.equal(f[FAULT],input.dataBase);
    assert.equal(f[PC],input.start+3n);
    assert.equal(f[Number(write)/8],11n);
    assert.equal(f[128]&1n,0n);
  }
});

test("a shared loop releases both pages at short budgets and on a failed second store", () => {
  const input=snippet("48890b 48890c24 ffc9 75f5 cc");
  input.data=Buffer.alloc(8192);
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,warmup:4,
    lock:1024n,lockMask:192n,versionedLocks:true,trace:true,follow:"observed",deopt:true}));
  const initial=ref.cpu.frame.slice(), words=new BigUint64Array(jit.data.buffer,1024,32);
  function run(n) {
    for(const vm of [ref,jit]) {
      vm.cpu.frame.set(initial);
      vm.cpu.frame[1]=2048n;
      vm.cpu.frame[3]=input.dataBase;
      vm.cpu.frame[4]=input.dataBase+4096n;
    }
    assert.equal(ref.run(n),jit.run(n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    for(const offset of [98304,90112]) {
      assert.deepEqual(jit.data.slice(offset,offset+8),ref.data.slice(offset,offset+8));
    }
    assert.equal((words[0]|words[16])&1n,0n);
  }
  run(8193n);
  assert(jit.cpu.counters().retired>0n);
  for(const i of [0,16]) assert(words[i]>0n && words[i]<4096n);
  for(const b of [1n,2n,3n,4n,5n,1023n,1024n,1025n,2049n]) run(b);
  words[16]=0xfffffffffffffffen;
  run(8193n);
  assert.equal(words[16],0xfffffffffffffffen);
  for(const vm of [ref,jit]) vm.space.map(input.dataBase+4096n,90112n,1);
  run(8193n);
  assert.equal(jit.get(PC),input.entry+3n);
  assert.equal(jit.get(STOP),8n);
  assert.equal(jit.get(FAULT),input.dataBase+4096n);
});

test("a batched writer keeps its stack across cached page changes and publishes it before faults", () => {
  // Three stores on different stripes followed by two independent reads on a fourth.
  const input=snippet("48890c24 48890b 48890a 488b06 48034608 ffc9 75eb cc");
  const mod=modules[1][1], memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  space.tagOffset=2048;
  const cpu=new PagedCpu(mod,{space,maximum:2n,lock:1024n,lockMask:448n,
    versionedLocks:true,tier:1,warmup:4,trace:true,follow:"observed",deopt:true});
  const words=new BigUint64Array(memory.buffer);
  const data=new Uint8Array(memory.buffer), start=space.tagOffset/8;
  data.set(input.bytes,4096);
  space.map(input.start,4096n,5);
  const host=[8192n,12288n,16384n,20480n];
  const va=host.map((_,i)=>input.dataBase+BigInt(i*4096));
  for(const [i,address] of va.entries()) {
    const access=i===3?1n:2n;
    space.map(address,host[i],3);
    cacheTranslation(words,start,address,host[i],access,1024n,448n);
  }
  words[20480/8]=5n;
  words[20480/8+1]=7n;
  const stamp=i=>words[128+8*(Number(host[i])>>12)];
  const f=cpu.frame;
  function run(n) {
    f[PC]=input.entry;
    f[1]=2048n;
    [f[4],f[3],f[2],f[6]]=va;
    const retired=cpu.run(n);
    for(let i=0;i<4;i++) assert.equal(stamp(i)&1n,0n);
    return retired;
  }
  run(512n);
  assert(cpu.counters().retired>0n);
  const before=stamp(0);
  assert.equal(run(7n*2048n),7n*2048n);
  assert.equal(f[0],12n);
  for(const page of host.slice(0,3)) assert.equal(words[Number(page)/8],1n);
  assert(stamp(0)>before && stamp(0)-before<100n);
  assert(stamp(1)>=4096n && stamp(2)>=4096n);
  words.fill(0n,start,start+64);
  space.map(va[2],host[2],1);
  assert.equal(run(500n),2n);
  assert.equal(f[STOP],8n);
  assert.equal(f[FAULT],va[2]);
  assert.equal(f[PC],input.entry+7n);
  assert.equal(words[Number(host[0])/8],2048n);
  assert.equal(words[Number(host[1])/8],2048n);
  assert.equal(words[Number(host[2])/8],1n);
});

test("a shared pointer walk can reuse a dual permission hit but cannot upgrade a read", () => {
  // The first data access is a read. Write the next field, then load
  // the link pointer. The stack has an independent writer stripe.
  const input=snippet("48890c24 488b4310 48894b08 488b1b ffc9 75ed cc");
  const mod=modules[1][1];
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  space.tagOffset=2048;
  const cpu=new PagedCpu(mod,{space,maximum:2n,lock:1024n,lockMask:448n,
    versionedLocks:true,tier:1,warmup:3,trace:true,follow:"observed",deopt:true});
  const words=new BigUint64Array(memory.buffer);
  new Uint8Array(memory.buffer,4096).set(input.bytes);
  space.map(input.start,4096n,5);
  const va=input.dataBase, host=16384n, stack=va+4096n;
  words[2048]=va;
  words[2050]=77n;
  space.map(stack,20480n,3);
  function run(rights) {
    space.map(va,host,rights);
    cacheTranslation(words,space.tagOffset/8,va,host,rights,1024n,448n);
    cpu.frame[PC]=input.start;
    cpu.frame[1]=100n;
    cpu.frame[3]=va;
    cpu.frame[4]=stack;
    const n=cpu.run(600n);
    for(let i=0;i<8;i++) assert.equal(words[128+8*i]&1n,0n);
    return n;
  }
  assert.equal(run(3),600n);
  assert(cpu.counters().retired>0n);
  assert.equal(cpu.frame[0],77n);
  assert.equal(words[2049],1n);
  assert.equal(run(1),2n);
  assert.equal(cpu.frame[STOP],8n);
  assert.equal(cpu.frame[FAULT],va+8n);
  assert.equal(words[2049],1n);
  assert.equal(run(2),1n);
  assert.equal(cpu.frame[STOP],7n);
  assert.equal(cpu.frame[FAULT],va+16n);
  assert.equal(run(3),600n);
});

test("a pointer-chasing writer releases sparse stripes at both ends of its window", () => {
  // Store a counter on the stack and in a linked node, load its next
  // pointer and repeat. The first two nodes occupy bits 0 and 63 after
  // sliding the window. Keep the lock base off a cache-line boundary.
  const input=snippet("48890c24 48894b08 488b1b ffc9 75f1 cc");
  for (const alias of [false,true]) {
    const mod=modules[1][1];
    const memory=new WebAssembly.Memory({initial:8n,maximum:8n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory);
    space.tagOffset=2048;
    const lock=8200n, mask=127n*64n;
    const cpu=new PagedCpu(mod,{space,maximum:8n,lock,lockMask:mask,
      versionedLocks:true,tier:1,warmup:4,trace:true,follow:"observed",deopt:true});
    const words=new BigUint64Array(memory.buffer), table=space.tagOffset/8;
    const pages=alias?[5,120,44,5]:[17,80,47,6];
    const addrs=pages.map((_,i)=>input.dataBase+BigInt(i*4096));
    new Uint8Array(memory.buffer,4096).set(input.bytes);
    space.map(input.start,4096n,5);
    const stamp=i=>Number(lock/8n)+pages[i]*8;
    for (const [i,va] of addrs.entries()) {
      const host=BigInt(pages[i])*4096n;
      space.map(va,host,3);
      cacheTranslation(words,table,va,host,3,lock,mask);
      if (i<3) words[Number(host/8n)]=addrs[(i+1)%3];
    }
    function run(budget) {
      const f=cpu.frame;
      f[PC]=input.start;
      f[1]=1536n;
      f[3]=addrs[0];
      f[4]=addrs[3]+64n;
      const n=cpu.run(budget);
      for (let i=0;i<128;i++) assert.equal(words[Number(lock/8n)+i*8]&1n,0n);
      return n;
    }
    assert.equal(run(120n),120n);
    assert(cpu.counters().retired>0n);
    const before=pages.map((_,i)=>words[stamp(i)]);
    assert.equal(run(7680n),7680n);
    for (let i=0;i<3;++i) {
      assert.equal(words[pages[i]*512+1],BigInt(3-i));
      const change=words[stamp(i)]-before[i];
      assert(change>0n);
      if (!alias) assert(change<64n,"held until a periodic publication");
    }
    assert.equal(words[pages[3]*512+8],1n);
    words[stamp(1)]=0xfffffffffffffffen;
    assert.equal(run(8n),8n);
    assert.equal(cpu.frame[PC],input.start+11n);
    assert.equal(words[stamp(1)],0xfffffffffffffffen);
    words.fill(0n,table,table+64);
    space.map(addrs[1],BigInt(pages[1])*4096n,1);
    assert.equal(run(500n),6n);
    assert.equal(cpu.frame[STOP],8n);
    assert.equal(cpu.frame[PC],input.start+4n);
    assert.equal(cpu.frame[FAULT],addrs[1]+8n);
  }
});

test("a shared store loop must own every translated stripe before reusing addresses", () => {
  const input=snippet("488903 48890a 488b33 4801f0 ffc9 75f0 cc");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,warmup:3,deopt:true,
    follow:"observed",lock:1024n,lockMask:192n,versionedLocks:true,trace:true}));
  const initial=ref.cpu.frame.slice(), second=input.dataBase+4096n;
  const words=new BigUint64Array(jit.data.buffer,1024,32);
  function run(host,n=4096) {
    const ret=[];
    for(const vm of [ref,jit]) {
      vm.space.map(second,host,3);
      const f=vm.cpu.frame;
      f.set(initial);
      f[0]=17n;
      f[1]=257n;
      f[2]=second;
      f[3]=input.dataBase;
      ret.push(vm.run(BigInt(n)));
    }
    assert.equal(ret[0],ret[1]);
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    for(const page of [98304,Number(host)]) {
      assert.deepEqual(jit.data.slice(page,page+8),ref.data.slice(page,page+8));
    }
    for(const i of [0,8,16,24]) assert.equal(words[i]&1n,0n);
  }
  run(98304n);
  const first=words[0];
  run(65536n); // distinct page in the same stripe
  assert(words[0]>first+2n && words[0]<first+514n);
  const secondStamp=words[16];
  run(90112n); // two different stripes, both writes need ownership
  assert.equal(words[16]-secondStamp,514n);
  for(const budget of [254,255,256,257,258,259,260,261,262,511,1024]) run(98304n,budget);
  words[0]=0xfffffffffffffffen;
  run(65536n);
  assert.equal(words[0],0xfffffffffffffffen);
});

test("asynchronous Tier 1 notifies only live callers and transfers ownership of Wasm bytes", async () => {
  const broker = createPulmuBaselineBroker();
  const create = () => {
    const notices = new Int32Array(new SharedArrayBuffer(4));
    const worker = {
      jitNotifications: notices,
      postMessage(message) {
        assert.equal(Atomics.sub(notices, 0, 1), 1);
        client.receive(structuredClone(message));
      },
    };
    const client = createPulmuBaselineClient((message, transfer) => {
      assert.equal(message.kind, "pulmuBaseline");
      broker.handle(worker, structuredClone(message, {transfer}));
    });
    return {client, worker};
  };
  const a = create(), b = create();
  const wasm = () => new Uint8Array([0,97,115,109,1,0,0,0]);
  const bytes = wasm();
  let unexpected = 0;
  const request = a.client({wasm: bytes}, () => ++unexpected);
  assert.equal(bytes.byteLength, 0);
  assert.equal(a.client.pending(), true);
  request.cancel();
  assert.equal(a.client.pending(), false);
  b.client({wasm: wasm()}, () => ++unexpected);
  broker.close(b.worker);
  const [success, failure] = await Promise.all([wasm(), new Uint8Array(0)].map(
    bytes => new Promise(resolve => a.client({wasm: bytes}, resolve))));
  assert.ok(success.module instanceof WebAssembly.Module);
  assert.ok(success.elapsed >= 0);
  assert.equal(failure.module, undefined);
  assert.equal(a.client.pending(), false);
  assert.equal(unexpected, 0);
  broker.close(a.worker);
});

test("asynchronous Tier 1 discovers observed indirect branches in an isolated compiler", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const longMode of [false,true]) {
    const input=snippet("ff d3 eb fc ffc0 c3 ffc8 c3");
    if (!longMode) {
      input.start=input.entry=0x400000n;
      input.dataBase=0x500000n;
      input.sp=input.dataBase+0xff8n;
    }
    const jobs=[];
    const baseline=Object.assign((request,receive)=>{jobs.push({request:structuredClone(request),receive});},
      {offload:true});
    const options={tier:1,longMode,warmup:6,follow:"observed",trace:true,deopt:true,lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...options,baseline});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    function run(n,target) {
      jit.cpu.frame[3]=ref.cpu.frame[3]=input.start+BigInt(target);
      assert.equal(jit.run(n),ref.run(n));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304));
    }
    run(512n,4);
    assert.equal(jobs.length,1);
    const {request,receive}=jobs[0];
    assert.equal(request.wasm,undefined);
    assert.equal(request.longMode,longMode);
    assert.equal(request.shared,2);
    assert.ok(request.hints instanceof Uint32Array);
    assert.equal(request.bytes.length,4096);
    assert.ok(request.entries.every(n=>n>=0 && n<4096));
    const result=optimize(request);
    assert.equal(result.tier,1);
    assert.ok(result.starts.includes(4));
    jit.cpu.park();
    run(16n,7);
    receive(result);
    run(513n,4);
    assert.ok(jit.cpu.counters().retired>0n);
    run(319n,7);
  }
});

test("asynchronous Tier 1 preserves the previous indirect target without forcing it to be a root", () => {
  const mod=modules[1][1], input=snippet("ffe3 cc cc ffc0 ffe2");
  let profile;
  const baseline=Object.assign(request=>{profile=request;},{offload:true});
  const {cpu}=paged(mod,input,{tier:1,warmup:20,follow:"observed",deopt:true,baseline});
  // Three calls to the older destination are enough to include it on
  // discovery, but too few to promote it as an independent entry.
  cpu.frame[2]=input.start;
  cpu.frame[3]=input.start+4n;
  assert.equal(cpu.run(9n),9n);
  assert.equal(cpu.frame[0],3n);
  cpu.frame[3]=input.start;
  assert.equal(cpu.run(64n),64n);
  assert.deepEqual(profile.entries,[0]);
  const optimize=createPulmuOptimizer(mod);
  assert.deepEqual(optimize(profile).starts,[0,4]);
  assert.deepEqual(optimize({...profile,installed:[4]}).starts,[0]);
});

test("asynchronous Tier 1 joins identical jobs and releases cancelled subscriptions", () => {
  const workers=[];
  const compile=createPulmuCompiler(()=>{
    const worker={postMessage(message){worker.message=message;}};
    workers.push(worker);
    return worker;
  },{cores:1});
  const broker=createPulmuBaselineBroker(compile);
  assert.equal(workers.length,1);
  assert.equal(workers[0].message,undefined);
  const notices=[];
  function client() {
    const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage(msg){notices.push(msg);}};
    const request={id:1,bytes:new Uint8Array(4096),entries:[0],installed:[],hints:Uint32Array.of(0),
      longMode:true,maximum:2n,shared:2};
    broker.handle(worker,request);
    return worker;
  }
  const a=client(), b=client(), c=client(), d=client();
  assert.equal(workers.length,1);
  broker.close(c);
  broker.handle(d,{id:1,cancel:true});
  const worker=workers[0], {id}=worker.message;
  assert.equal(worker.message.tier,"tier1");
  assert.equal(worker.message.reason,"hot");
  const module=modules[1][1];
  worker.onmessage({data:{id,module,starts:[0],elapsed:5,compileMs:5}});
  assert.equal(notices.length,2);
  assert.equal(notices[0].module,module);
  assert.equal(notices[1].module,module);
  // Count the physical job once. Both CPUs should estimate the same
  // cost when deciding whether to request a more expensive tier.
  assert.deepEqual(notices.map(notice=>notice.elapsed),[5,0]);
  assert.deepEqual(notices.map(notice=>notice.compileMs),[5,5]);
  assert.deepEqual([a,b,c,d].map(w=>w.jitNotifications[0]),[1,1,0,0]);
});

test("a private Tier 1 discovery confined to one page can use the ordinary worker cache", () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc"), optimize=createPulmuOptimizer(mod);
  const jobs=[], published=[];
  const baseline=Object.assign((request,receive)=>jobs.push({request,receive}),{offload:true});
  const {cpu}=paged(mod,input,{tier:1,warmup:1,follow:"observed",trace:true,lock:1024n,deopt:true,
    pages:{promotions:false,observe:()=>({publish:artifact=>published.push(artifact),close(){}})},baseline});
  assert.equal(cpu.run(64n),64n);
  assert.equal(jobs.length,1);
  const {request,receive}=jobs[0];
  assert.deepEqual(request.entries,[0]);
  assert.equal(request.windows,undefined);
  assert.deepEqual(request.hints,new Uint32Array([0]));
  cpu.park();
  receive(optimize(request));
  assert.equal(cpu.run(64n),64n);
  assert.equal(cpu.frame[0],64n);
  assert.equal(cpu.counters().retired,64n);
  assert.equal(published.length,1);
  assert.deepEqual(published[0].starts,[0]);
});

test("asynchronous Tier 1 falls back to local emission after compiler startup failure", async () => {
  const requests=[];
  const baseline=Object.assign((request,receive)=>{requests.push({request,receive});},{offload:true});
  const {cpu}=paged(modules[1][1],snippet("ffc0 ebfc"),{tier:1,warmup:3,follow:"observed",
    trace:true,lock:1024n,deopt:true,baseline});
  assert.equal(cpu.run(64n),64n);
  assert.ok(requests[0].request.hints);
  requests[0].receive({});
  assert.equal(cpu.run(64n),64n);
  const {request,receive}=requests[1];
  receive({module:await WebAssembly.compile(request.wasm)});
  assert.equal(cpu.run(64n),64n);
  assert.equal(cpu.frame[0],96n);
  assert.equal(cpu.counters().retired,64n);
});

test("prepared loop profiles count retired trips across slices and arithmetic batches", () => {
  const input=snippet("01c8 ffc9 75fa cc");
  const {cpu}=paged(modules[1][1],input,{tier:0,follow:"observed",trace:true,lock:1024n,versionedLocks:true});
  const visit=n=>{
    cpu.frame[1]=BigInt(n);
    cpu.frame[PC]=input.start;
    for(let j=0;j<6;j++) cpu.run(3n);
    cpu.run(BigInt(n-6)*3n);
    assert.equal(cpu.frame[PC],input.start+6n);
    return cpu.transfers();
  };
  const first=visit(23);
  const second=visit(23);
  assert.equal(second.completedLoops-first.completedLoops,1);
  assert.equal(second.loopTrips-first.loopTrips,23);
  assert.equal(second.maxTrips,23);
  assert.equal(second.selfWork-first.selfWork,22*3);
  assert.equal(visit(8).maxTrips,23);
});

test("warmup bins partition retired work by visits before each prepared block", () => {
  const mod=modules[1][1], input=snippet("ebfe");
  const {cpu}=paged(mod,input,{tier:1,warmup:8192,follow:"observed",deopt:true,trace:true});
  assert.equal(cpu.run(2112n),2112n);
  const counts=cpu.transfers();
  assert.deepEqual([counts.warm1,counts.warm4,counts.warm16,counts.warm64,
    counts.warm256,counts.warm512,counts.warm1024,counts.warm2048],
    [3,12,48,192,256,512,1024,64]);
  assert.equal(counts.pendingPrepared,0);
  assert.equal(counts.prepared,2111);
  assert.equal(counts.directRetired,2112);
});

test("asynchronous Tier 1 keeps prepared loops live until the next slice", async () => {
  const mod=modules[1][1], input=snippet("48ffc0 488903 ffc9 75f6 cc");
  const requests=[], installs=[];
  const options={tier:1,warmup:6,follow:"observed",trace:true,deopt:true,lock:1024n,versionedLocks:true};
  const jit=paged(mod,input,{...options,baseline:({wasm},deliver)=>{requests.push({wasm,deliver});},
    onInstall:info=>installs.push(info)});
  const ref=paged(mod,input,{...options,tier:0,reference:true});
  for(const {cpu} of [ref,jit]) {
    cpu.frame[1]=10000n;
    cpu.frame[3]=input.dataBase;
  }
  const step=n=>{
    assert.equal(jit.run(n),ref.run(n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304));
  };
  step(512n);
  assert.equal(requests.length,1);
  const first=jit.cpu.transfers();
  assert.equal(first.sampleRuns,1);
  assert.equal(first.sampleSteps,4);
  assert.equal(first.warm1+first.warm4+first.pendingPrepared,first.prepared);
  assert.equal(first.sampleStores,1);
  assert(first.pendingPrepared>0 && first.pendingPrepared<=first.prepared && first.prepared<=512);
  step(800n);
  const second=jit.cpu.transfers();
  assert.equal(second.prepared-first.prepared,800);
  assert.equal(second.pendingPrepared-first.pendingPrepared,800);
  assert.equal(second.warm1+second.warm4+second.pendingPrepared,second.prepared);
  // This page service has no tagged translation for the loop lease.
  assert.equal(second.replays-first.replays,200);
  assert.equal(second.selfWork-first.selfWork,800);
  assert.equal(second.batched-first.batched,0);
  assert.equal(second.partialReplays,0);
  jit.cpu.park();
  step(257n);
  step(3n);
  step(400n);
  assert.equal(requests.length,1);
  assert.equal(jit.cpu.counters().retired,0n);
  const {wasm,deliver}=requests[0];
  const module=await WebAssembly.compile(wasm);
  deliver({module});
  deliver({module});
  assert.equal(installs.length,0);
  const before=jit.cpu.transfers();
  step(500n);
  assert.equal(installs.length,1);
  assert(jit.cpu.counters().retired>0n);
  assert.equal(jit.cpu.transfers().pendingPrepared,before.pendingPrepared);
});

test("idle workers anticipate only recurring successors in current page snapshots", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const options={lock:1024n,versionedLocks:true};
  for (const mode of ["side","local","direct","indirect","once","busy","split","stale","failure"]) {
    const local=mode==="local" || mode==="side";
    const direct=mode==="direct" || mode==="side";
    const input=snippet(mode==="side"?"ffc9 75fc b905000000 ebf5":direct?"ffc9 0f84f80f0000 ebf6":"ffe3 cc cc ffc0 ebfc");
    const target=local?4:4096;
    if (!local) {
      const code=Buffer.alloc(4112,0xcc);
      input.bytes.copy(code);
      Buffer.from(direct?"b905000000e9f6efffff":"ffc0ebfc","hex").copy(code,target);
      input.bytes=code;
    }
    const jobs=[],stats={worker:0,module:0,received:0,installed:0,failed:0,cancelled:0,superseded:0,
      compileMs:0,deliveryMs:0,linkDelayMs:0};
    const baseline=Object.assign((req,done)=>{
      const job={req,done};
      jobs.push(job);
      return {cancel(){job.cancelled=true;}};
    },{offload:true,depth:()=>mode==="busy"?1:0});
    const pages={sharedHeat:true,observe(){return {
      charge(_offset,n){return n;},publish(){},close(){},
    };}};
    const jit=paged(mod,input,{...options,tier:1,trace:true,deopt:true,follow:"observed",warmup:()=>192,
      adaptiveBaseline:true,pages,baseline,baselineStats:stats});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    function check(n) {
      assert.equal(jit.run(n),ref.run(n),mode);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,mode);
    }
    if (direct) {
      jit.cpu.frame[1]=ref.cpu.frame[1]=5n;
      check(810n);
    } else {
      for(let i=0;i<=192;i++) {
        for (const {cpu} of [jit,ref]) {
          cpu.frame[PC]=input.entry;
          cpu.frame[3]=input.entry+BigInt(mode==="split" && (i&1)?4:target);
        }
        check(1n);
        if (mode==="once"?i===1:i%5===0) check(2n);
      }
    }
    const early=["direct","indirect","stale","failure"].includes(mode);
    assert.equal(jobs.length,1+Number(early),mode);
    assert.equal(stats.earlyPages,Number(early),mode);
    assert.equal(stats.earlyEntries,Number(local),mode);
    if (local) assert(jobs[0].req.entries.includes(4),mode);
    if (early) {
      assert.equal(jobs[1].req.entries[0],0,mode);
      assert.deepEqual([...jobs[1].req.bytes.subarray(0,4)],[...input.bytes.subarray(4096,4100)]);
      if (mode==="stale") {
        for(const vm of [jit,ref]) {
          vm.data[12288+1]=0xc2;
          vm.space.map(input.start+4096n,12288n,5);
        }
      }
      jobs[1].done(mode==="failure"?null:optimize(jobs[1].req));
    }
    jobs[0].done(optimize(jobs[0].req));
    if (!direct) jit.cpu.frame[PC]=ref.cpu.frame[PC]=input.start+BigInt(target);
    check(433n);
    assert.equal(stats.failed,Number(mode==="failure"),mode);
    if (mode==="failure") assert.equal(jobs.length,3,mode);
    if (mode==="stale") assert(jit.cpu.frame[2]>0n);
    if (mode==="indirect" || mode==="direct") assert.equal(stats.installed,2,mode);
  }
});

test("idle Tier 1 prices integer work without changing the shared visit counts", () => {
  const mod = modules[1][1];
  for (const mode of ["idle", "busy", "fixed"]) {
    // Eight integer operations and a direct jump. No earlier translation
    // has supplied a rate yet, so the local cost alone sets the goal.
    const input = snippet("ffc0 ffc1 ffc2 ffc3 ffc0 ffc1 ffc2 ffc3 ebee");
    const jobs = [], visits = [];
    const baseline = Object.assign(request => {
      jobs.push(request);
      return { cancel() {} };
    }, { offload: true, depth: () => mode === "busy" ? 1 : 0 });
    const pages = {
      sharedHeat: true, observe() {
        return {
          charge(_offset, n) { visits.push(n); return n; },
          publish() {}, close() {},
        };
      },
    };
    const jit = paged(mod, input, {
      tier: 1, deopt: true, trace: true, lock: 1024n, versionedLocks: true,
      baseline, pages, adaptiveBaseline: mode !== "fixed", demandClock: () => 2,
      warmup: () => 2048, follow: "observed",
    });
    const ref = paged(mod, input, { tier: 0, lock: 1024n, versionedLocks: true, reference: true });
    function check(n) {
      assert.equal(jit.run(n), ref.run(n), mode);
      assert.deepEqual(jit.cpu.frame, ref.cpu.frame, mode);
    }
    check(9n * 512n);
    assert.equal(jobs.length, 0);
    check(9n * 800n);
    assert.equal(jobs.length, mode === "idle" ? 1 : 0, mode);
    assert.deepEqual(visits.slice(0, 4), [64, 128, 256, 512]);
    check(9n * 1024n);
    assert.equal(jobs.length, 1, mode);
    assert.equal(!!jobs[0].queueTime, mode !== "fixed");
  }
});

test("adaptive worker admission preserves the cold ramp, pending execution and the hard visit ceiling", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const mode of ["idle","linked","queued","busy","fixed"]) {
    const input=snippet("ffc0 ebfc ffc1 ebfc"), jobs=[];
    if (mode==="linked") {
      input.bytes=Buffer.alloc(4100,0xcc);
      input.bytes.set(snippet("ffc0 ebfc e9f70f0000").bytes);
      input.bytes.set(snippet("ffc1 ebfc").bytes,4096);
    }
    const baseline=Object.assign((request,deliver)=>{
      jobs.push({request,deliver});
      return {cancel(){}};
    },{offload:true,depth:()=>mode==="busy"?3:0});
    const stats={worker:0,module:0,received:0,installed:0,failed:0,cancelled:0,superseded:0,
      compileMs:0,deliveryMs:0,linkDelayMs:0};
    const pages={sharedHeat:true,observe(){return {
      charge(_offset,visits){return visits;},publish(){},close(){},
    };}};
    const jit=paged(mod,input,{tier:1,deopt:true,trace:true,lock:1024n,versionedLocks:true,
      baseline,baselineStats:stats,pages,adaptiveBaseline:mode!=="fixed",
      demandClock:()=>1,warmup:n=>n?4096:48,follow:"observed"});
    const ref=paged(mod,input,{tier:0,lock:1024n,versionedLocks:true,reference:true});
    function check(n) {
      assert.equal(jit.run(n),ref.run(n),mode);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,mode);
    }
    check(96n);
    assert.equal(jobs.length,0);
    check(24n);
    assert.equal(jobs.length,1);
    const {request,deliver}=jobs[0];
    assert.equal(!!request.queueTime,mode!=="fixed");
    deliver({...optimize(request),elapsed:0.025,compileMs:0.025,queueMs:mode==="queued"?20:0});
    check(48n);
    assert.equal(stats.installed,1);
    if (mode==="linked") {
      // Warm the target, then reach its heat check in a linked call.
      // The next runPage sees the identical visit count at that PC.
      jit.cpu.frame[PC]=ref.cpu.frame[PC]=input.start+4096n;
      check(2n);
    }
    jit.cpu.frame[PC]=ref.cpu.frame[PC]=input.start+4n;
    check(2050n);
    const early=mode==="idle" || mode==="linked";
    assert.equal(jobs.length,early?2:1,mode);
    if (early) {
      assert.equal(stats.advanced,1);
      assert.equal(stats.priced,1);
      assert(jobs[1].request.forecast.savedMs>jobs[1].request.forecast.costMs);
    }
    check(6144n);
    assert.equal(jobs.length,2,mode);
    check(11n);
    jobs[1].deliver(optimize(jobs[1].request));
    check(91n);
    assert.equal(stats.installed,2,mode);
    assert.equal(jobs.length,2);
  }
});

test("deferred Tier 1 reports unused bodies and only counts the first execution of each result", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const depth of [0,2]) {
    const input=snippet("ffc0 ebfc ffc1 ebfc"), jobs=[];
    let clock=100;
    const baseline=Object.assign((request,deliver)=>{
      jobs.push({request,deliver});
      return {cancel(){}};
    },{offload:true,depth:()=>depth});
    const stats={worker:0,module:0,received:0,installed:0,failed:0,cancelled:0,superseded:0,
      compileMs:0,deliveryMs:0,linkDelayMs:0};
    const {cpu}=paged(mod,input,{tier:1,deopt:true,trace:true,lock:1024n,versionedLocks:true,
      baseline,baselineStats:stats,warmup:3,follow:"observed",sampleClock:()=>clock});
    assert.equal(cpu.run(128n),128n);
    assert.equal(jobs.length,1);
    const code=optimize(jobs[0].request);
    clock=102;
    jobs[0].deliver({...code,compileMs:1,cache:depth?"joined":undefined});
    // Installation while the PC is on a different loop must not count
    // as first use, even if it happens in the same code page.
    cpu.frame[PC]=input.entry+4n;
    clock=105;
    assert.equal(cpu.run(1n),1n);
    function snapshot() {
      const usage={};
      cpu.profile(usage);
      return usage.baselines[depth?"pending":"single"];
    }
    const idle=snapshot();
    assert.equal(idle.functions,1);
    assert.equal(idle.executed,0);
    assert(idle.bytes>0);
    assert.equal(idle.unusedBytes,idle.bytes);
    assert.equal(idle.unusedCompileMs,depth?0:1);
    assert.equal(idle.cached,depth?1:0);
    clock=depth?121:109;
    cpu.frame[PC]=input.entry;
    assert.equal(cpu.run(128n),128n);
    const seen=snapshot();
    assert.equal(seen.functions,1);
    assert.equal(seen.executed,1);
    assert.equal(seen.unusedBytes,0);
    assert.equal(seen.unusedCompileMs,0);
    assert.equal(seen.firstMs,clock-100);
    assert.equal(seen.waitMs,clock-105);
    assert.equal(seen.withinFrame,depth?0:1);
    clock+=300;
    assert.equal(cpu.run(128n),128n);
    cpu.invalidate();
    assert.deepEqual(snapshot(),seen);
    assert.equal(idle.executed,0);
  }
});

test("asynchronous Tier 1 rejects abandoned snapshots and permits retry after failure", async () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc");
  const jobs=[];
  let cancelled=0,installed=0;
  const baselineStats={worker:0,module:0,received:0,installed:0,failed:0,cancelled:0,superseded:0,
    compileMs:0,deliveryMs:0,linkDelayMs:0};
  const {cpu,space}=paged(mod,input,{tier:1,lock:1024n,warmup:3,follow:"observed",deopt:true,baselineStats,
    onInstall:()=>++installed,baseline:({wasm},deliver)=>{
      jobs.push({wasm,deliver});
      return {cancel(){++cancelled;}};
    }});
  const complete=async i=>jobs[i].deliver({module:await WebAssembly.compile(jobs[i].wasm)});
  assert.equal(cpu.run(128n),128n);
  assert.equal(cpu.frame[0],64n);
  jobs[0].deliver({error:"compiler unavailable"});
  assert.equal(cpu.run(128n),128n);
  assert.equal(jobs.length,2);
  assert.equal(cpu.frame[0],128n);
  space.map(input.start,4096n,7);
  space.write(input.start,Uint8Array.of(0xff,0xc8));
  await complete(1);
  assert.equal(cpu.run(128n),128n);
  assert.equal(cpu.frame[0],64n);
  assert.equal(installed,0);
  assert.equal(jobs.length,3);
  cpu.invalidate();
  assert(cancelled>0);
  assert.equal(cpu.run(16n),16n);
  await complete(2);
  assert.equal(cpu.run(16n),16n);
  assert.equal(installed,0);
  await complete(3);
  assert.equal(cpu.run(16n),16n);
  assert.equal(installed,1);
  assert.equal(cpu.frame[0],40n);
  assert.equal(baselineStats.module,4);
  assert.equal(baselineStats.received,3);
  assert.equal(baselineStats.cancelled,2);
  assert.equal(baselineStats.failed,1);
  assert.equal(baselineStats.installed,1);
  assert.ok(baselineStats.deliveryMs>=0 && baselineStats.linkDelayMs>=0);
});

test("queued promotions discard covered starts before linking and ignore closed subscriptions", () => {
  const mod=modules[1][1],input=snippet("ffc0 eb00 ffc1 ebf8");
  const installs=[],published=[],offers=[];
  const pages={observe(_code,_mode,_max,receive) {
    offers.push(receive);
    return {publish:a=>published.push(a),close(){}};
  }};
  const {cpu}=paged(mod,input,{tier:1,deopt:true,warmup:3,follow:"observed",trace:true,
    pages,onInstall:info=>installs.push(info.tier)});
  assert.equal(cpu.run(160n),160n);
  const a=published.find(a=>a.starts.includes(0));
  assert(a);
  const before=installs.length;
  const upgrade={...a,tier:2,starts:[0]};
  offers[0](upgrade);
  // A second delivery describes no unclaimed start. Reading its
  // module would require a second instance and is observable here.
  let reads=0;
  offers[0]({...upgrade,get module(){ ++reads; return a.module; }});
  assert.equal(cpu.run(160n),160n);
  assert.equal(reads,0);
  assert.equal(cpu.transfers().redundant,1);
  assert.deepEqual(installs.slice(before),[2]);
  assert.equal(cpu.frame[0],80n);
  assert.equal(cpu.frame[1],80n);
  cpu.invalidate();
  offers[0]({get starts(){ throw Error("closed channel"); }});
  assert.equal(cpu.run(160n),160n);
  assert.equal(cpu.frame[0],120n);
  assert.equal(cpu.frame[1],120n);
});

test("failed worker and shared links release every PC for a local retry without publishing invalid code", () => {
  const mod=modules[1][1],input=snippet("ffc0 ebfc");
  const compiler=new Compiler(mod);
  compiler.load(input.bytes,input.start);
  const incompatible=new WebAssembly.Module(compiler.compile([input.start],2n,{tier:2,privateMemory:true}));
  const missing=new WebAssembly.Module(Uint8Array.of(0,97,115,109,1,0,0,0));
  for(const module of [incompatible,missing]) for(const offload of [true,false]) {
    const jobs=[],published=[],installs=[];
    let offer;
    const bad={tier:3,starts:[0],module};
    const {cpu}=paged(mod,input,{tier:1,warmup:3,lock:1024n,follow:"observed",trace:true,deopt:true,
      pages:{observe(_bytes,_mode,_maximum,receive){
        offer=receive;
        receive(bad);
        return {publish:a=>published.push(a),close(){}};
      }},baseline:Object.assign((msg,deliver)=>jobs.push({msg,deliver}),{offload}),
      onInstall:a=>installs.push(a.tier)});
    assert.equal(cpu.run(128n),128n);
    assert.equal(cpu.frame[0],64n);
    assert.equal(jobs.length,1);
    assert.equal(cpu.transfers().linkFailures,1);
    assert.equal(installs.length,0);
    jobs[0].deliver({module,starts:[0]});
    assert.equal(cpu.run(128n),128n);
    assert.equal(cpu.frame[0],128n);
    assert.equal(jobs.length,1);
    assert.equal(cpu.transfers().linkFailures,1);
    assert.deepEqual(installs,[1]);
    assert.equal(published.length,1);
    assert.notEqual(published[0].module,module);
    offer(bad);
    offer({...bad,module:module===missing?incompatible:missing});
    assert.equal(cpu.run(128n),128n);
    assert.equal(cpu.frame[0],192n);
    assert.equal(cpu.transfers().linkFailures,2);
    assert.deepEqual(installs,[1]);
    assert(cpu.counters().retired>=128n);
  }
});

test("asynchronous Tier 1 cannot displace a higher tier that wins the race", async () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc");
  let job,offer,cancelled=0;
  const installs=[];
  const {cpu}=paged(mod,input,{tier:1,warmup:2,lock:1024n,trace:true,deopt:true,
    pages:{observe(_bytes,_mode,_max,receive) {
      offer=receive;
      return {close(){},publish(){}};
    }},
    baseline:({wasm},deliver)=>{job={wasm,deliver};return {cancel(){++cancelled;}};},
    onInstall:artifact=>installs.push(artifact.tier)});
  cpu.run(128n);
  const module=await WebAssembly.compile(job.wasm);
  offer({starts:[0],tier:2,module,deopt:true});
  cpu.run(128n);
  assert.deepEqual(installs,[2]);
  assert.equal(cancelled,1);
  const first=cpu.counters().tier2Retired;
  job.deliver({module});
  cpu.run(128n);
  assert.equal(cpu.frame[0],192n);
  assert(cpu.counters().tier2Retired>first);
  assert.equal(cpu.counters().retired,cpu.counters().tier2Retired);
  assert.deepEqual(installs,[2]);
});

test("asynchronous Tier 1 keeps uncovered entries when a shared upgrade arrives in the same slice", () => {
  const mod=modules[1][1], input=snippet("ffc0 eb00 ffc3 ebf8");
  const optimize=createPulmuOptimizer(mod);
  for (const partial of [true,false]) {
    const installs=[];
    let job,offer;
    const baseline=Object.assign((message,deliver)=>{job={message,deliver};},{offload:true});
    const {cpu}=paged(mod,input,{tier:1,lock:1024n,warmup:4,trace:true,follow:"observed",deopt:true,baseline,
      pages:{observe(_bytes,_mode,_max,receive) {
        offer=receive;
        return {close(){},publish(){}};
      }},
      onInstall:artifact=>installs.push(artifact.tier)});
    assert.equal(cpu.run(128n),128n);
    const result=optimize(job.message);
    assert.deepEqual(result.starts,[0,4]);
    job.deliver(result);
    offer({starts:partial?[0]:[0,4],tier:2,module:result.module,deopt:true});
    assert.equal(cpu.run(128n),128n);
    assert.deepEqual(installs,partial?[2,1]:[2]);
    cpu.frame[PC]=input.start+4n;
    // Supply the entire INC/JMP pair. A single instruction would
    // deoptimize both versions to finish a partial block in Tier 0.
    assert.equal(cpu.run(2n),2n);
    assert.equal(cpu.frame[0],64n);
    assert.equal(cpu.frame[3],65n);
    assert.equal(cpu.counters().retired,130n);
    assert.equal(cpu.counters().tier2Retired,partial?128n:130n);
  }
});

test("asynchronous Tier 1 can inline a pending leaf without publishing its private caller", () => {
  // Six independent callers warm the target long before any caller.
  // Keep the first translation in flight until the caller has compiled.
  const mod=modules[1][1], input=snippet("ffd3 ".repeat(6)+"ebf2");
  const target=input.start+4096n+96n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-14),Buffer.from("ffc0c3","hex")]);
  const jobs=[],published=[];
  const baseline=Object.assign((request,receive)=>jobs.push({request,receive}),{offload:true});
  const optimize=createPulmuOptimizer(mod);
  const {cpu,space}=paged(mod,input,{tier:1,follow:"observed",warmup:12,trace:true,
    deopt:true,lock:1024n,versionedLocks:true,baseline,
    pages:{promotions:false,observe:()=>({publish:artifact=>published.push(artifact),close(){}})}});
  const f=cpu.frame;
  f[3]=target;
  assert.equal(cpu.run(19n*64n),19n*64n);
  assert.equal(f[0],384n);
  assert.equal(f[PC],input.start);
  assert.equal(f[4],input.sp);
  assert.equal(jobs.length,2);
  const [leaf,caller]=jobs;
  assert(leaf.request.hints);
  assert.equal(caller.request.tier,"tier1");
  assert.equal(caller.request.windows.length,2);
  assert(caller.request.entries.includes(4192n));
  assert(caller.request.edges.includes(4192n));
  const result=optimize(caller.request);
  assert.equal(result.tier,1);
  caller.receive(result);
  assert.equal(cpu.run(19n*128n),19n*128n);
  assert.equal(f[0],1152n);
  assert.equal(f[4],input.sp);
  assert(cpu.counters().calls<=2n,"active calls stay in the private baseline");
  assert.equal(published.length,0);
  leaf.receive(optimize(leaf.request));
  assert.equal(cpu.run(19n*64n),19n*64n);
  assert.equal(f[0],1536n);
  assert.equal(published.length,1);
  // Revoke the original callee before entering the inlined caller again.
  space.unmap(input.start+4096n);
  assert.equal(cpu.run(20n),1n);
  assert.equal(f[PC],target);
  assert.equal(f[STOP],10n);
  assert.equal(f[4],input.sp-8n);
  assert.equal(f[0],1536n);
});

for (const pageRefs of [false,true]) test("a transferred Tier 1 region validates every entry and snapshot after parking, references="+pageRefs, () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const longMode of [true,false]) for (const outcome of ["ready","partial","unmapped","cancel"]) {
    const input=snippet("ffd3 ".repeat(6)+"ebf2");
    if (!longMode) {
      input.start=input.entry=0x400000n;
      input.dataBase=0x500000n;
      input.sp=input.dataBase+0xff8n;
    }
    input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-14),Buffer.from("ffc0c3","hex")]);
    const jobs=[], installs=[];
    const broker=createPulmuBaselineBroker((request,finish)=>{
      const job={request,finish,cancelled:false};
      jobs.push(job);
      return {cancel(){job.cancelled=true;}};
    });
    const registry=createPulmuPageRegistry();
    const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage:data=>data.kind==="pulmuBaseline" ? baseline.receive(data) : pages.receive(data)};
    const sent=[];
    const baseline=createPulmuBaselineClient((data,transfer)=>{
      const message=structuredClone(data,{transfer});
      sent.push(message);
      broker.handle(worker,message,registry);
    },pageRefs);
    const pages=createPulmuPageClient(registry.index,data=>registry.handle(worker,structuredClone(data)),false);
    const options={longMode,lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...options,tier:1,warmup:12,follow:"observed",trace:true,deopt:true,
      onInstall:info=>installs.push(info),baseline,pages});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    jit.cpu.frame[3]=ref.cpu.frame[3]=input.start+4096n+96n;
    function run(n) {
      assert.equal(jit.run(n),ref.run(n));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304));
    }
    run(19n*32n);
    assert.equal(jobs.length,2);
    const caller=jobs[1], {request}=caller;
    assert.equal(request.tier,"tier1");
    assert.equal(request.reason,"hot");
    assert.deepEqual(request.windows,[{delta:0n,length:4110},{delta:4096n,length:4096}]);
    assert.equal(request.bytes.length,8206);
    if (pageRefs) {
      assert.equal(sent[1].bytes,undefined);
      assert.equal(sent[1].sources[0].source.bytes.length,4110);
      assert.deepEqual(sent[1].sources[1],{id:sent[0].sources[0].id});
    } else assert.equal(sent[1].bytes.length,8206);
    jit.cpu.park();
    const result=optimize(request);
    if (outcome==="cancel") {
      jit.cpu.invalidate();
      assert(caller.cancelled);
      assert(!baseline.pending());
    }
    if (outcome==="partial") result.starts=result.starts.filter(pc=>pc!==4192n);
    caller.finish(result);
    if (outcome==="unmapped") {
      jit.space.unmap(input.start+4096n);
      ref.space.unmap(input.start+4096n);
    }
    run(19n*32n);
    assert.equal(installs.length,outcome==="ready"?1:0);
    if (outcome==="ready") {
      assert.equal(installs[0].tier,1);
      for (let n=1n;n<=20n;n++) run(n);
    }
    if (outcome==="unmapped") assert.equal(jit.stop(),10);
    broker.close(worker);
  }
});

test("asynchronous Tier 1 rechecks private callees before linking a completed module", async () => {
  const input=snippet("ffd3 ebfc"), target=input.start+4096n+96n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-4),Buffer.from("ffc0c3","hex")]);
  const jobs=[];
  const {cpu,space}=paged(modules[1][1],input,{tier:1,warmup:4,follow:"observed",trace:true,
    deopt:true,lock:1024n,versionedLocks:true,baseline:({wasm},deliver)=>{jobs.push({wasm,deliver});}});
  cpu.frame[3]=target;
  assert.equal(cpu.run(2048n),2048n);
  assert.equal(cpu.frame[0],512n);
  assert(jobs.length>0);
  for(const job of jobs) job.deliver({module:await WebAssembly.compile(job.wasm)});
  space.unmap(input.start+4096n);
  assert.equal(cpu.run(8n),1n);
  assert.equal(cpu.frame[0],512n);
  assert.equal(cpu.frame[PC],target);
  assert.equal(cpu.frame[STOP],10n);
  assert.equal(cpu.frame[4],input.sp-8n);
});

test("a warmup function tracks local compilations without delaying existing links", () => {
  const input=snippet("ebfe");
  input.bytes=Buffer.alloc(8192,0xcc);
  for(const i of [0,4096]) input.bytes.set([0xeb,0xfe],i);
  const requests=[];
  const {cpu,run}=paged(modules[1][1],input,{tier:1,follow:"observed",trace:true,
    deopt:true,warmup:compiled=>{requests.push(compiled);return compiled?7:2;}});
  function at(page,n) {
    cpu.frame[PC]=input.start+4096n*BigInt(page);
    assert.equal(run(n),n);
  }
  at(0,3n);
  assert.deepEqual(requests,[0,1]);
  at(1,6n);
  assert.deepEqual(requests,[0,1]);
  const before=cpu.counters().retired;
  at(0,2n);
  assert.equal(cpu.counters().retired,before+2n);
  at(1,2n);
  assert.deepEqual(requests,[0,1,2]);
  assert.equal(cpu.counters().retired,before+3n);
});

test("Win64 warmup agrees with lifted steps across flags, stack, split pages and JIT promotion", () => {
  const mod=modules[1][1];
  // Include a fallback between quick instructions and a branch
  // whose taken and untaken paths eventually rejoin at INT3.
  const cases=[
    "4801d0 29c2 4989c1 4839d0 09d0 21d0 4831c0 4885c0 7501 90 cc",
    "488d44d3f8 488903 488b0b 48030b 4803ca 660fefc0 4809c1 48892b cc",
    "488d0500000000 67488d44d3f8 65488b0a c603fe 668903 890b 8b03 cc",
    "54 58 50 5c e801000000 cc 488b0c24 c20800",
    "50 52 59 58 4801c8 4883e803 4883f807 7402 eb00 cc",
    "84e0 38c4 660fb6cc 480fbf03 4863d0 6698 98 4898 cc",
    "660fbecc 0fbec4 660fb703 0fb64301 480fbf4b02 cc",
    "8ac4 668bc2 04ff 6683c0ff 28d0 6683f8ff 30c0 cc",
    "803b00 f60380 663903 48833bff 488503 483903 cc",
    "0f45c2 480f44c2 660f4503 480f4403 cc",
    "488d0503000000 ffd0 cc ffe1",
    ...Array.from({length:16}, (_,i)=>(0x70+i).toString(16)+"01 90 cc"),
  ];
  for (const code of cases) {
    const input=snippet(code);
    input.data=Buffer.alloc(8192,0xe1);
    const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,reference:tier===0,lock:1024n,lockMask:192n,
      versionedLocks:true,warmup:24,trace:true,follow:"observed",deopt:true}));
    const initial=ref.cpu.frame.slice();
    for(const [i,n] of [0n,1n,0xffffffffn,0x7fffffffn,0x8000000000000000n,-1n].entries()) {
      for(const vm of [ref,jit]) {
        const f=vm.cpu.frame;
        f.set(initial);
        f[0]=n;
        f[2]=1n;
        f[3]=input.dataBase+(i===4?8190n:4093n);
        f[4]=input.dataBase+(i===5?3n:4099n);
        f[25]=input.dataBase;
        writeFlags(f,i%2?0xad7n:0x202n);
      }
      for(let k=0;k<16;k++) {
        const label=code+" input "+n+" step "+k;
        assert.equal(jit.run(1n),ref.run(1n),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        if(ref.stop()!==0) break;
      }
      for(const p of [98304,90112]) {
        assert.deepEqual(jit.data.slice(p,p+4096),ref.data.slice(p,p+4096),code);
      }
    }
    assert.equal(jit.cpu.counters().retired,0n);
    for(let i=0;i<26;i++) {
      for(const vm of [ref,jit]) {
        const f=vm.cpu.frame;
        f.set(initial);
        f[3]=input.dataBase;
        f[25]=input.dataBase;
      }
      assert.equal(jit.run(40n),ref.run(40n),code);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,code);
    }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("cold Win64 steps match the reference without copying register banks", () => {
  const mod=modules[1][1];
  for(const code of [
    "ffc0","3e488b03","65488b03","0f57c0","660f70c11b",
    "f30f58c1","0f58c1","f20f10c1","660f6ec0","660f7ec0",
    "f30f1003","f30f1103","0f28c1","0f1003","d9e8",
    "0fc8","0fa3c0","660fefc1","0fae03",
  ]) {
    const input=snippet(code);
    const opts={tier:0,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...opts,reference:true});
    const frame=paged(mod,input,{...opts,trace:true});
    for (const {cpu,data} of [ref,frame]) {
      for (let i=26;i<124;i++) cpu.frame[i]=BigInt(10000+i);
      cpu.frame[0]=177n;
      cpu.frame[3]=input.dataBase;
      cpu.frame[26]=0x112233443f800000n;
      cpu.frame[28]=0x3fe0000040000000n;
      cpu.frame[58]=0x1f80n;
      cpu.frame[59]=0x37fn;
      cpu.frame[60]=0n;
      cpu.frame[61]=0xffffn;
      data.fill(7,98304,98320);
      assert.equal(cpu.run(1n),1n,code);
    }
    assert.deepEqual(frame.cpu.frame,ref.cpu.frame,code);
    assert.deepEqual(frame.data.subarray(98304),ref.data.subarray(98304),code);
    const counters=frame.cpu.transfers();
    assert.equal(counters.directRetired,1);
    for (const key of ["loaded","stored","restores","saves"]) assert.equal(counters[key],0,code+" "+key);
  }
});

test("warm integer, vector and x87 slices never transfer register banks", () => {
  for (const code of ["ffc0 ebfc","0f57c0 ebfb","dbe3 d9e8 ebfa","0fc8 ebfc",
    "660fefc1 ebfa","dbe3 0f57c0 ebf9"]) {
    const {cpu}=paged(modules[1][1],snippet(code),{tier:0,trace:true});
    assert.equal(cpu.run(120n),120n,code);
    const before=cpu.transfers();
    assert.equal(cpu.run(6n),6n);
    const after=cpu.transfers();
    assert.equal(after.directRetired-before.directRetired,6,code);
    for(const key of ["restores","saves","loaded","stored"]) assert.equal(after[key],0,code+" "+key);
  }
});

test("prepared blocks read the newly bound frame and preserve earlier changes", () => {
  // Short slices can end in integer, SSE or x87 blocks, including
  // a general operation after a previous block modified XMM0.
  const input=snippet("ffc0 eb00 f30f58c1 660f7ec2 eb00 dbe3 d9e8 ebec");
  const mod=modules[1][1], machines=[true,false].map(reference=>paged(mod,input,{tier:0,reference}));
  const initial=machines[0].cpu.frame.slice();
  for (let i=0;i<60;++i) {
    const n=i<12 ? 45n : BigInt(i%28+1);
    for (const {cpu} of machines) {
      cpu.bindFrame(i%2 ? 2048n : 0n);
      const f=cpu.frame;
      f.set(initial);
      f[0]=BigInt(i);
      for (let k=26;k<124;++k) f[k]=BigInt(1000*i+k);
      f[26]=0x112233443f800000n;
      f[28]=i%2 ? 0x40000000n : 0x3f000000n;
      f[58]=0x1f80n;
      f[59]=0x37fn;
      f[60]=0n;
      f[61]=0xffffn;
      assert.equal(cpu.run(n),n);
    }
    assert.deepEqual(machines[1].cpu.frame,machines[0].cpu.frame,"slice "+i);
  }
});

for(const level of [0,1]) test("prepared Win64 runs match single steps at short slices, split operands and faults, tier="+level, () => {
  const cases=[
    "488d43fc 488b4804 4889ca 4803ca 4883e901 4883f9ff 7401 90",
    "4883c001 488943fc 8b4bfc 89ca 39d1 7501 90",
    "b8ffffffff 89c2 6683c201 80c201 30c0 6685d2 7401 90",
    "488b03 0fb64bff 480fbf53fe 4863c9 480303 483903 7301 90",
    "480fbe03 480fbf4b04 48635308 4801c8 4801d0",
    "0fbecc 660fbed5 6698 98 4898 480fbfc9 0fbed6",
    "88cc 0fb6c4 88d5 0fb6cd 01c2 88d0 0fb6c4",
    "88cc 88d0 0fb7c0 01c1 01c2 6689c8 0fb7c0",
    "88c8 88d0 88f0 0f95c4 0fbecc 01c2",
    // Read both aliases before a swap. AH..BH preserve all other bytes,
    // including after a split or fault on the original memory operand.
    "b47f b580 86c4 86e9 86cc 0f95c4 0fb6c4 01c1",
    "6687c1 4887c2 87c8 4587c1 86c4 660fbed5",
    "8a23 886301 668b4b01 660fbe5302 66895303 0f94c6",
    "b600 88f4 88e5 448ac1 66458bc8 66450fb6d1 66410fbeca",
    "6631c0 6641b8ffff 66458bc8 664587ca 66450fbec8",
    "83c001 83e802 0f92c1 19ca 83c07f 4883e87f 0f90c5",
    "4883e801 4883c002 0f92c1 486bc005 486bc008 0f90c5",
    "48c1e03f 48c1e001 48c1f91f 48c1f92a 48c1ea38 48c1ea08",
    "48ffc0 50 54 5a 58 488d4bf0 408863ff 660fefc0 4831d0",
    "4889d0 4883c008 488903 488b0b 4885c9 7401 90",
    // A retained graph at entry or mid-block can still fault, write
    // memory or change the inputs to the rest of the prepared run.
    "480fc8 488903 480fc9 488b03 4831c8 7501 90",
    "4889d0 f048ff03 480303 4883f801 7201 90",
    "660fefc0 0f1103 488b43fc 4885c0 7501 90",
    // RIP-relative, no base, and all four scale factors with negative displacements.
    "488b05f9ffffff 488d0c9507000000 488d15feffffff 4801ca 7501 90",
    "b902000000 488d444bf8 48c744cbf0ffffffff 480fb7544bfc 4839144b 7501 90",
    "41b902000000 4a89448bf8 4a8b440bfe 4a837ccbfe01 7501 90",
    "4889d1 48d3e0 480fafc2 0f40d0 0f90c0 90 7501 90",
    "6bc2ff 66c1f804 660f44d0 0f95c1 48c1e820 7201 90",
    // Full replacements, partial writes, a surviving carry and a
    // potentially faulting load between two flag definitions.
    "4883c001 4889c1 488d5110 4831c9 4801d1 4883c103 7501 90",
    "6683e801 6685c0 30d0 80c003 6641b8ffff 4885c0 7401 90",
    "4883c0ff 48ffc2 480f42ca 488b03 4883c001 7301 90",
    "4883c001 488b0b 4883e801 7501 90",
    // Zero idioms keep the high bytes of 8/16-bit destinations.
    // Every short Jcc must respect polarity and composite conditions.
    "30c0 4889c2 6629d2 4889d1 31c0 7a01 90",
    "4883fa00 0f92c1 6685d2 7901 90",
    ...Array.from({length:16},(_,cc)=>`4801d0 ${(0x70+cc).toString(16)}01 90`),
    // Calls and jumps must read the live target, including the old SP.
    "ff1424", "ff13", "ff23", "ffe2", "ffd4", "b901000000 ff54cbf8",
    // The branch itself still consumes one instruction even on a
    // jump-only entry or when the slice ends immediately before it.
    "eb01 90", "7401 90", "4889d0 eb01 90", "4885d2 7501 90",
    // MOVD/Q in both directions must zero the high bits of XMM and
    // zero-extend 32-bit GPR writes. Include split and invalid memory.
    "66480f6ec0 660f7ec2 66440f6ec8 664c0f7ec9 450f57c9",
    "660f6e43fc 660f7e03 66480f6e0b 66480f7e4bfc",
    "660f6ec0 0f57c0 660f7ec1 66480f6eca 660fefc9",
    "0f1003 0f28c8 0f114b10 f30f6f53f8 660f7fd3",
    "f30f1003 f30f10c8 f30f114b04 f20f10d1 f20f105308 f20f1113",
    "440f2803 450f28c8 440f294b10 66440f6f53f0 66440f7f5310",
    "0f5903 0f584310 440f5153f0 410f5cca 0f5e03",
    // Permute whole dwords, then mix in byte and word selectors.
    "664c0f6ef8 664c0f6ef2 450fc6fe4e 66450fc6f701 66450f60fe f3450f70f71b",
    // Preserve all flags except carry. Register indices wrap at the
    // operand width, including a bit index in the modified register.
    "480fa3d0 0f92c1 660fbae8ff 480fb3d0 0fbbd2 7201 90",
    "660fbbd0 660fb3d0 480fbae03f 0fbaea20 480fbaf83f 7301 90",
    "6699 99 4899 4889d1 48f7d8 4899",
  ];
  for(const code of cases) for(const versionedLocks of [false,true]) {
    const input=snippet(code+" cc");
    input.data=Buffer.alloc(8192,0x81);
    const [ref,fast]=[true,false].map(reference=>paged(modules[1][1],input,{
      tier:reference?0:level,reference,lock:1024n,lockMask:192n,versionedLocks,warmup:1024,
      trace:true,follow:"observed",deopt:true,
    }));
    const initial=ref.cpu.frame.slice();
    // First retain a complete path. Change operands on later visits and
    // end a slice at every interior PC, including before and after a fault.
    for(const offset of [64,64,64,64,4094,8190,8192,8196,0]) {
      for(const budget of [32, ...code.split(" ").map((_,i)=>i+1)]) {
        for(const {cpu} of [ref,fast]) {
          const f=cpu.frame;
          f.set(initial);
          f[0]=0x7fffffffffffffffn;
          f[2]=BigInt(offset)*0x8000000000000001n;
          f[3]=input.dataBase+BigInt(offset);
          f[4]=input.dataBase+(offset===0?4n:4100n);
          writeFlags(f,budget%2?0xad7n:0x202n);
        }
        const label=[code,versionedLocks,offset,budget].join("/");
        assert.equal(fast.run(BigInt(budget)),ref.run(BigInt(budget)),label);
        assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
        for(const p of [98304,90112])
          assert.deepEqual(fast.data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      }
    }
    assert.equal(fast.cpu.counters().retired,0n);
  }
});

test("standalone Win64 Tier 0 reuses visited pages without promotion or DLL offers", () => {
  // INC EAX and INC ECX alternate between two pages.
  const input=snippet("ffc0 e9f90f0000");
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-7),Buffer.from("ffc1e9f9efffff","hex")]);
  for(const linked of [true,false]) {
    const unexpected=()=>assert.fail("Tier 0 requested a compiled entry");
    const {cpu,space}=paged(modules[1][1],input,{
      tier:0,linked,trace:true,warmup:unexpected,onInstall:unexpected,pages:{observe:unexpected},
    });
    assert.equal(cpu.run(4n),4n);
    const usage={};
    cpu.profile(usage);
    assert.equal(usage.decoded,0);
    assert.equal(usage.prepared,4);
    assert.equal(cpu.residency().steps,4);
    assert.equal(cpu.run(4096n),4096n);
    assert.equal(cpu.frame[PC],input.start);
    assert.equal(cpu.frame[0],1025n);
    assert.equal(cpu.frame[1],1025n);
    assert.equal(cpu.residency().visits,2);
    assert.equal(cpu.residency().entries,0);
    assert.equal(cpu.park(),2);
    assert.equal(cpu.residency().images,0);
    assert.equal(cpu.run(32n),32n);
    // Rewrite the second INC to DEC via a writable alias.
    space.map(input.dataBase,12288n,3);
    space.write(input.dataBase+1n,Uint8Array.of(0xc9));
    assert.equal(cpu.run(1024n),1024n);
    assert.equal(cpu.frame[0],1289n);
    assert.equal(cpu.frame[1],777n);
    assert.equal(cpu.counters().calls,0n);
  }
});

test("prepared zero branches keep exact flags, loads and fault PCs at every budget", () => {
  for (const [body,steps] of [
    ["85c0",1],["4885c0",1],["6685c0",1],["84c0",1],["a880",1],["83f800",1],
    ["488b03 4885c0",2],["0fb603 a881",2],["8b1b 4885db",2],["488b03 6685c0",2],
    ["f60380",1],["48833b00",1],["804b0000 488b03 85c0",3],
    ["488b03 488b4b08 4885c9",3],["488b03 488b4b08 488b5310 85d2",4],
    ["4801c8 481303 4819c2",3],["01c8 ffc1 488b13 11c2",4],
    ["4885c9 1b03 18c0 6685c0",4],["19c0 ffc9 10c8 488b13 11d0",5],
  ]) for (const jump of ["7402","7502"]) {
    const input=snippet(body+" "+jump+" 11c1 cc");
    input.data=Buffer.alloc(8192);
    const [ref,fast]=[true,false].map(reference=>paged(modules[1][1],input,{
      tier:0,reference,lock:1024n,versionedLocks:true,trace:true,follow:"observed",
    }));
    const initial=ref.cpu.frame.slice();
    for (const offset of [0,0,0,0,0,0,0,0,0,4095,8183,8189,8191,8192,24]) {
      for (let n=1;n<=steps+2;++n) {
        for (const {cpu,data} of [ref,fast]) {
          const f=cpu.frame;
          f.set(initial);
          writeFlags(f,0xad7n);
          f[0]=n%2 ? 0n : 0xf000000000008081n;
          f[1]=0x1122334455667788n;
          f[3]=input.dataBase+BigInt(offset);
          data.fill(n%2 ? 0 : 0x81,98304,102400);
          data.fill(0x80,90112,94208);
        }
        const label=[body,jump,offset,n].join("/");
        assert.equal(fast.run(BigInt(n)),ref.run(BigInt(n)),label);
        assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
      }
    }
    assert(fast.cpu.transfers().prepared>0,body);
  }
});

test("Tier 0 publishes the complete register load only after both pages succeed", () => {
  // Include MOVZX, loads into the address base, MOVD/Q, POP RSP and RET.
  for(const code of ["0fb603","480fb703","8b03","488b1b","66440f6e3b",
                     "664c0f6e3b","f30f1003","f20f1003","5c","415f","c3","c22000"]) {
    const input=snippet(code+" cc");
    input.data=Buffer.alloc(8192,0x89);
    input.data.fill(0x23,4096);
    const [ref,fast]=[true,false].map(reference=>paged(modules[1][1],input,{
      tier:0,reference,lock:1024n,versionedLocks:true,
    }));
    const initial=ref.cpu.frame.slice();
    for(const offset of [8192,32,32,32,32,32,32,32,32,4095,8189,8191,8192,16]){
      for(const {cpu} of [ref,fast]){
        const f=cpu.frame;
        f.set(initial);
        f[0]=f[15]=0x1122334455667788n;
        f[3]=f[4]=input.dataBase+BigInt(offset);
        f.fill(0xabcdef0123456789n,26,58);
      }
      const label=code+" at "+offset;
      assert.equal(fast.run(1n),ref.run(1n),label);
      assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
    }
  }
});

test("prepared register transfers require a complete lease and a stable address base", () => {
  const mod=modules[1][1],lock=1024n;
  const programs=[
    "50 51 52 54 4158 4159 59 58 4c01c8",
    "4889442408 48894c2410 4889542418 4889642420 4c8b442408 4c8b4c2410 488b4c2418 488b542420",
    "488943f0 48894bf8 48895300 488b4bf0 488b53f8 488b4300",
    // XMM slots cannot be encoded in the four-bit GPR list.
    "488903 f20f114308 48895310 48894b18",
    "f20f1103 48895308 48894b10",
    // Reloading RSP changes the address of the following load.
    "488b0424 488b4c2408 488b642410 488b542418",
    "50 51 52 5a 5a 59",
    "58 59 5a 5c 58",
    // Sixteen registers fill a descriptor. Further instructions continue
    // at the next guest PC, even with duplicate slots or a high register.
    ("4157 ".repeat(19)+"4158 ".repeat(19)).trim(),
    "415f c3",
    "5b 415c 415d 415f 5d c22000",
    "415f ".repeat(16)+"c3",
    "58 5c c3",
  ];
  for(const code of programs) {
    const input=snippet(code+" cc");
    input.data=Buffer.alloc(8192,0x85);
    const options={tier:0,lock,versionedLocks:true,trace:true};
    const ref=paged(mod,input,{...options,reference:true});
    const {space,data}=paged(mod,input,options);
    space.tagOffset=1536;
    const cpu=new PagedCpu(mod,{space,maximum:2n,...options});
    const words=new BigUint64Array(data.buffer);
    const stamp=Number(lock/8n);
    const initial=ref.cpu.frame.slice();
    const length=BigInt(code.split(" ").length);
    function run(offset,budget,access=3,generation=0n) {
      const label=[code,offset,budget,access].join("/");
      cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,access,lock,0n);
      words[stamp]=generation;
      for(const f of [ref.cpu.frame,cpu.frame]) {
        f.set(initial);
        f[0]=0x8877665544332211n;
        f[1]=123n;
        f[2]=456n;
        f[3]=input.dataBase+BigInt(offset);
        f[4]=input.dataBase+BigInt(offset);
        f[15]=0xff0badc0ffeef00dn;
        f[26]=0x0123456789abcdefn;
      }
      assert.equal(cpu.run(budget),ref.run(budget),label);
      assert.deepEqual(cpu.frame,ref.cpu.frame,label);
      for(const p of [98304,90112])
        assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      assert.equal(words[stamp]&1n,0n);
    }
    const returns=code.endsWith("c3") || code.endsWith("c22000");
    if (returns) {
      const slot=(98304+512)/8+Number(length)-1;
      for (const area of [words,new BigUint64Array(ref.data.buffer)]) area[slot]=input.entry+16n;
    }
    for(let i=0;i<8;++i) run(512,length);
    if(programs.indexOf(code)<3) assert.equal(words[stamp],2n,"only the write group publishes");
    if(returns) {
      if(length>2n && !code.split(" ").includes("5c")) {
        assert.equal(words[stamp],0n,"all pops and the return share one read sample");
        run(512,length,1,0xfffffffffffffffen);
        assert.equal(words[stamp],0xfffffffffffffffen,"saturated generations require the locked path");
      }
      // Replace the return address after warmup. Its last byte may be
      // on another page, or the next page can be inaccessible.
      const bytes=Number(length)*8;
      for (const area of [words,new BigUint64Array(ref.data.buffer)]) {
        area[(98304+512+bytes-8)/8]=input.entry+0x187n;
      }
      run(512,length,1);
      for (const end of [4096,8192]) for(let k=0;k<=8;k++) run(end-bytes+k,length);
    }
    for(let budget=0n;budget<=length;++budget) run(513,budget);
    for(const off of [0,16,21,4090,4104,8190,8192]) run(off,length);
    // A cached read cannot authorize a push. Both CPUs must report
    // the exact faulting instruction without advancing RSP.
    for(const s of [ref.space,space]) s.map(input.dataBase,98304n,1);
    run(512,length,1);
  }
});

test("prepared two-word reloads commit one generation during aliased wide stores", {timeout:20000}, async t=>{
  const compiler=modules[1][1], base=0x190000000n, entry=0x140001000n;
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(compiler,memory);
  const code=new Uint8Array(memory.buffer,16384,4096);
  // Compare adjacent words. A torn pair would leave the reader early.
  code.set(snippet("488b03 488b4b08 4839c8 7505 ffca 75f0 cc cc").bytes);
  code.set(snippet("660f76c0 f30f7f03 660fefc0 f30f7f03 ffc9 75ec cc").bytes,64);
  space.map(entry,16384n,5);
  space.map(base,8192n,3);
  space.tagOffset=1536;
  const lock=12288n,ready=24576,gate=new Int32Array(memory.buffer,ready,1);
  const cpu=new PagedCpu(compiler,{space,maximum:1n,tier:0,lock,versionedLocks:true});
  const words=new BigUint64Array(memory.buffer);
  cacheTranslation(words,space.tagOffset/8,base,8192n,3,lock,0n);
  function run(n) {
    cpu.frame[PC]=entry;
    cpu.frame[2]=n;
    cpu.frame[3]=base;
    assert.equal(cpu.run(6n*n+1n),6n*n+1n);
    assert.equal(cpu.frame[2],0n);
    assert.equal(cpu.frame[STOP],11n);
  }
  run(1024n);
  const index=Number(lock/8n);
  const before=words[index];
  run(1024n);
  assert.equal(words[index],before);
  const iterations=65000n;
  const writer=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
    workerData:{memory,compiler,tier:0,frame:4096n,ready,lock,versionedLocks:true,
      base:base+65536n,variable:0n,offset:8192n,second:20480n,entryOffset:64n,iterations,perIteration:7n},
  });
  t.after(()=>writer.terminate());
  await once(writer,"message");
  const done=once(writer,"message");
  Atomics.store(gate,0,1);
  Atomics.notify(gate,0);
  run(iterations);
  const [[retired,,stop]]=await done;
  assert.equal(stop,11n);
  assert.equal(retired,6n*iterations+1n);
  assert(words[index]>before && !(words[index]&1n));
});

test("prepared memory loops validate the full span and publish across back edges", () => {
  const mod=modules[1][1],lock=1024n,mask=448n;
  const bodies=[
    "48ffc0 488903 ffc9",
    "480303 480303 ffc9",
    "488b43f8 48034308 488903 ffc9",
    "0fb643ff 48894301 48394301 ffc9",
    "c7430401000000 837b0401 480f44d0 ffc9",
    "480303 48ffc3 ffc9", // each iteration changes the base
    "488903 488b5b08 ffc9", // the base can be replaced by a load
    "488903 48d1e3 ffc9",
    "488903 f048ff03 ffc9", // a locked access always has its own barrier
  ];
  for(const body of bodies) {
    const input=snippet(body+"75"+(254-body.replaceAll(" ","").length/2).toString(16)+"cc");
    const per=BigInt(body.split(" ").length+1);
    input.data=Buffer.alloc(8192,0x81);
    const options={tier:0,lock,lockMask:mask,versionedLocks:true,trace:true};
    const ref=paged(mod,input,{...options,reference:true});
    const {space,data}=paged(mod,input,options);
    space.tagOffset=1536;
    const cpu=new PagedCpu(mod,{space,maximum:2n,...options});
    const words=new BigUint64Array(data.buffer),host=98304n;
    const stripe=Number((lock+(((host>>6n)^(host>>14n))&mask))/8n);
    const initial=ref.cpu.frame.slice();
    function check(offset,budget,count=99n,access=3) {
      const label=[body,offset,budget,count,access].join("/");
      words[stripe]=0n;
      cacheTranslation(words,space.tagOffset/8,input.dataBase,host,access,lock,mask);
      for(const f of [ref.cpu.frame,cpu.frame]){
        f.set(initial);
        f[0]=0x7ffffffffffffffen;
        f[1]=count;
        f[3]=input.dataBase+BigInt(offset);
      }
      assert.equal(cpu.run(budget),ref.run(budget),label);
      assert.deepEqual(cpu.frame,ref.cpu.frame,label);
      for(const p of [98304,90112])
        assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      for(let i=0;i<=Number(mask);i+=64)
        assert.equal(words[Number(lock/8n)+i/8]&1n,0n,label);
    }
    for(let i=0;i<7;i++) check(512,per);
    if(body===bodies[0]) {
      check(512,per*600n,600n);
      // Four instructions per visit and at most 1024 per publication.
      assert.equal(words[stripe],6n);
    }
    for(const offset of [512,3,4092,4104,8184,8192]) {
      for(let budget=per*3n-1n;budget<=per*4n+1n;budget++) check(offset,budget,4n);
    }
    for(const s of [space,ref.space]) s.map(input.dataBase,host,1);
    check(512,per*9n,42n,1);
  }
});

test("prepared cursor loops recheck each record before the first dependent access", () => {
  const mod=modules[1][1],lock=1024n,lockMask=448n;
  const opts={tier:0,lock,lockMask,versionedLocks:true,trace:true};
  for(const [body,walk] of [
    ["488b5b08 480303 ffc9",true], // next, ADD RAX,[RBX]
    ["488b5b08 488943f8 ffc9",true], // next, store at a negative offset
    ["480303 4883c308 ffc9",false], // advance after the last access
    ["488b5b08 4883c308 480303 ffc9",true], // another change before the read
  ]) {
    const per=BigInt(body.split(" ").length+1);
    const input=snippet(body+"75"+(254-body.replaceAll(" ","").length/2).toString(16)+"cc");
    input.data=Buffer.alloc(8192,0x11);
    const ref=paged(mod,input,{...opts,reference:true});
    const {space,data}=paged(mod,input,opts);
    space.tagOffset=1536;
    const cpu=new PagedCpu(mod,{space,maximum:2n,...opts});
    const initial=ref.cpu.frame.slice();
    function check(offset,budget) {
      const label=[body,offset,budget].join("/");
      for(const [f,bytes] of [[cpu.frame,data],[ref.cpu.frame,ref.data]]) {
        f.set(initial);
        f[0]=0x8000000000000001n;
        f[1]=512n;
        f[3]=input.dataBase+BigInt(walk?64:offset);
        bytes.fill(0x11,90112,94208);
        bytes.fill(0x11,98304,102400);
        if(walk) for(const [from,to] of [[64,96],[96,128],[128,offset],[offset,64]]) {
          for(let j=0;j<8;j++) {
            const at=from+8+j;
            if(at<8192) bytes[98304-2*(at&~4095)+(at&4095)]=Number((input.dataBase+BigInt(to))>>BigInt(8*j)&255n);
          }
        }
      }
      const words=new BigUint64Array(data.buffer);
      cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,3,lock,lockMask);
      const before=cpu.transfers().batched;
      assert.equal(cpu.run(budget),ref.run(budget),label);
      assert.deepEqual(cpu.frame,ref.cpu.frame,label);
      for(const p of [98304,90112]) assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      for(let i=0;i<=Number(lockMask);i+=64) assert.equal(words[Number(lock/8n)+i/8]&1n,0n,label);
      return cpu.transfers().batched-before;
    }
    for(let i=0;i<7;++i) check(160,per);
    const batched=check(160,per*370n);
    if(per===4n) assert(batched>0,body);
    // The extra ADD advances the cursor past the link. The second
    // trip releases its lease before the dependent load on a new page.
    else assert.equal(batched,7,body);
    for(const offset of [0,4080,4084,4088,4096,4104,8176,8188,8192,8200])
      for(const budget of [per*2n-1n,per*3n,per*5n+2n]) check(offset,budget);
  }
});

test("prepared memory loops leave at the exact promotion boundary", () => {
  const input=snippet("48ffc0 488903 ffc9 75f6 cc");
  const mod=modules[1][1],{space,data}=paged(mod,input,{tier:0});
  space.tagOffset=1536;
  cacheTranslation(new BigUint64Array(data.buffer),space.tagOffset/8,input.dataBase,98304n,3,1024n,0n);
  let compiles=0;
  const cpu=new PagedCpu(mod,{space,maximum:2n,tier:1,warmup:13,trace:true,
    follow:"observed",deopt:true,lock:1024n,versionedLocks:true,onCompile(){++compiles;}});
  cpu.frame[PC]=input.start;
  cpu.frame[3]=input.dataBase;
  cpu.frame[1]=40n;
  assert.equal(cpu.run(4n*13n),52n);
  assert.equal(cpu.transfers().batched,32);
  assert.equal(cpu.transfers().pendingPrepared,0);
  assert.equal(compiles,0);
  assert.equal(cpu.frame[0],13n);
  assert.equal(cpu.run(4n),4n);
  assert.equal(compiles,1);
  assert.equal(cpu.frame[0],14n);
  assert.equal(new BigUint64Array(data.buffer,98304,1)[0],14n);
});

test("prepared memory loops reject a lease with an executable alias", () => {
  const mod=modules[1][1],input=snippet("488903 ffc9 75f9 cc");
  const {space,data}=paged(mod,input,{tier:0});
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  space.tagOffset=1536;
  const words=new BigUint64Array(data.buffer);
  const cpu=new PagedCpu(mod,{space,maximum:2n,tier:0,lock:1024n,versionedLocks:true});
  cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,3,1024n,0n);
  const f=cpu.frame;
  f[PC]=input.start;
  f[1]=42n;
  f[3]=input.dataBase;
  assert.equal(cpu.run(48n),48n);
  assert.equal(f[1],26n);
  // The next store overwrites DEC and the back edge with NOPs.
  cacheTranslation(words,space.tagOffset/8,alias,4097n,3,1024n,0n);
  f[0]=0x9090909090909090n;
  f[3]=alias+3n;
  assert.equal(cpu.run(6n),6n);
  assert.equal(f[1],26n);
  assert.equal(f[PC],input.start+8n);
  assert.equal(words[128]&1n,0n);
});

test("a PUSH through an executable alias stops before the rest of a prepared group", () => {
  const mod=modules[1][1],input=snippet("50 51 52 cc");
  input.bytes=Buffer.concat([Buffer.alloc(64),input.bytes]);
  input.entry+=64n;
  const {space,data}=paged(mod,input,{tier:0});
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  space.tagOffset=1536;
  const cpu=new PagedCpu(mod,{space,maximum:2n,tier:0,lock:1024n,versionedLocks:true});
  cacheTranslation(new BigUint64Array(data.buffer),space.tagOffset/8,input.dataBase,98304n,3,1024n,0n);
  for(let i=0;i<9;++i) {
    const f=cpu.frame;
    f[PC]=input.entry;
    f[0]=0x909090909090c1ffn; // INC ECX and NOPs
    f[1]=41n;
    f[4]=i===8?alias+73n:input.sp;
    assert.equal(cpu.run(3n),3n);
    assert.equal(f[4],i===8?alias+65n:input.sp-24n);
    assert.equal(f[1],i===8?42n:41n);
    assert.equal(f[PC],input.entry+(i===8?4n:3n));
  }
});

test("a prepared store that rewrites its successor stops before the old instruction", () => {
  const input=snippet("4889d0 8903 ffc1 90 90 cc");
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:100,lock:1024n,versionedLocks:true,trace:true,follow:"observed",
  });
  // The store first targets ordinary data. The alias is present throughout.
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  for(let i=0;i<8;i++) {
    const f=cpu.frame;
    f[PC]=input.start;
    f[1]=42n;
    f[2]=0x9090c9ffn; // dec ecx, nop, nop
    f[3]=i===7?alias+5n:input.dataBase;
    assert.equal(cpu.run(3n),3n);
    assert.equal(f[1],i===7?41n:43n);
    assert.equal(f[PC],input.start+7n);
  }
  assert.equal(cpu.counters().retired,0n);
});

test("decoded integer warmup matches every lifted flag across shift counts and signed products", () => {
  const mod=modules[1][1];
  function compare(code,values) {
    const input=snippet(code+" cc");
    input.data=Buffer.alloc(8192,0x80);
    const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,reference:tier===0,lock:1024n,lockMask:192n,
      versionedLocks:true,warmup:10000,trace:true,follow:"observed",deopt:true}));
    const initial=ref.cpu.frame.slice();
    for(const [i,[x,y,offset=0n]] of values.entries()) {
      for(const {cpu} of [ref,jit]) {
        const f=cpu.frame;
        f.set(initial);
        f[0]=x;
        f[1]=y;
        f[2]=y;
        f[3]=input.dataBase+offset;
        writeFlags(f,i%2?0xad7n:0x202n);
      }
      const label=code+" "+[x,y,offset];
      assert.equal(jit.run(1n),ref.run(1n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
    }
    assert.equal(jit.cpu.counters().retired,0n);
  }
  for(const [bits,prefix] of [[8,""],[16,"66"],[32,""],[64,"48"]]) {
    const sign=1n<<BigInt(bits-1);
    const xs=[0n,1n,-1n,sign-1n,sign,sign+1n,-sign,0x8123456789abcdefn];
    const counts=[0,1,2,bits-1,bits,bits+1,31,32,63,64,255];
    for(const op of ["e0","e8","f8"])
      compare(prefix+(bits===8?"d2":"d3")+op,xs.flatMap(x=>counts.map(n=>[x,BigInt(n)])));
    for(const op of bits===8?["fec0","fec8","f6d0","f6d8"]:["ffc0","ffc8","f7d0","f7d8"])
      compare(prefix+op,xs.flatMap(x=>[[x,0n],[x,1n]]));
    if(bits===8) continue;
    compare(prefix+"0fafc2",xs.flatMap(x=>xs.map(y=>[x,y])));
    compare(prefix+"6bc0ff",xs.map(x=>[x,0n]));
    for(const op of ["0faf03","6b0380"])
      compare(prefix+op,[4095n,8191n].flatMap(offset=>xs.map(x=>[x,0n,offset])));
  }
  compare("48d3e1",[[1n,0x8000000000000001n],[1n,63n]]);
  compare("0f94c0",[[-1n,0n],[-1n,0n]]);
});

test("decoded scalar SSE warmup preserves sticky flags, upper lanes and the faulting PC", () => {
  const mod=modules[1][1];
  for(const [prefix,one,inf] of [
    ["f3",0x3f800000n,0x7f800000n],["f2",0x3ff0000000000000n,0x7ff0000000000000n],
  ]) {
    const upper=prefix==="f3"?0xdeadbeef00000000n:0n;
    const sign=prefix==="f3"?0x80000000n:0x8000000000000000n;
    const values=[0n,1n,one,one+1n,one|sign,inf-1n,inf,inf+1n,inf|(one>>1n)];
    for(const op of ["58","5c","59","5e","51"]) for(const src of ["c1","c0","03"]) {
      const input=snippet("ffc0 "+prefix+"0f"+op+src+" cc");
      input.data=Buffer.alloc(8192);
      const [ref,fast]=[0,1].map(tier=>paged(mod,input,{tier,reference:tier===0,lock:1024n,lockMask:192n,
        versionedLocks:true,warmup:1024,trace:true,follow:"observed",deopt:true}));
      const initial=ref.cpu.frame.slice();
      const offsets=src==="03"?[16,4095,8191]:[0];
      for(const offset of offsets) for(const b of values) {
        const bytes=Buffer.alloc(8);
        bytes.writeBigUInt64LE(b);
        if(src==="03" && offset+8<=input.data.length)
          for(const {space} of [ref,fast]) space.write(input.dataBase+BigInt(offset),bytes);
        for(const control of [0n,0x1f80n,0x1fa0n,0x1020n,0x0fa0n,0x3fa0n,0x5fa0n,0x7fa0n,0x9fe0n]) {
          for(const {cpu} of [ref,fast]) {
            cpu.frame.set(initial);
            cpu.frame[3]=input.dataBase+BigInt(offset);
            cpu.frame[26]=one|upper;
            cpu.frame[27]=0x1122334455667788n;
            cpu.frame[28]=b|upper;
            cpu.frame[58]=control;
          }
          const label=prefix+"0f"+op+src+" "+[b,offset,control];
          assert.equal(fast.run(2n),ref.run(2n),label);
          assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
        }
      }
      assert.equal(fast.cpu.counters().retired,0n);
    }
  }
});

test("decoded XMM warmup preserves lanes, split faults and stores to executable aliases", () => {
  const mod=modules[1][1];
  const cases=[
    "0f1003 0f28c8 0f114b10 f30f6f53f8 660f7fd3",
    "440f2803 450f28c8 440f294b10 66440f6f53f0 66440f7f5310",
    "f30f1003 f30f10c8 f30f114b04 f20f10d1 f20f105308 f20f1113",
    "f3440f7e0b 66440fd6cb f30f7ec3 660fd603",
    "0f110b","0f290b","f30f110b","f20f110b",
  ];
  for(const code of cases) {
    const input=snippet(code+" cc");
    input.data=Buffer.from(Array.from({length:8192},(_,i)=>i*17^93));
    const [ref,fast]=[0,1].map(tier=>paged(mod,input,{tier,reference:tier===0,lock:1024n,lockMask:192n,
      versionedLocks:true,warmup:100,trace:true,follow:"observed",deopt:true}));
    for(const offset of [32,33,4080,4081,4091,4095,8189,8192]) {
      for(const {cpu} of [ref,fast]) {
        const f=cpu.frame;
        f[PC]=input.start;
        f[3]=input.dataBase+BigInt(offset);
        for(let k=26;k<58;++k) f[k]=0xffeeddcc88776600n+BigInt(k);
      }
      for(const _ of code.split(" ")) {
        const label=code+" at "+offset;
        assert.equal(fast.run(1n),ref.run(1n),label);
        assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
        if(ref.stop()) break;
      }
      for(const p of [98304,90112])
        assert.deepEqual(fast.data.subarray(p,p+4096),ref.data.subarray(p,p+4096),code);
    }
    assert.equal(fast.cpu.counters().retired,0n);
  }
  const input=snippet("0f110b cc");
  const {cpu,space,data}=paged(mod,input,{tier:1,lock:1024n,versionedLocks:true,warmup:10,follow:"observed"});
  cpu.frame[3]=input.dataBase;
  cpu.frame[28]=0xc0ff48n; // inc rax
  cpu.frame[29]=0x1122334455667788n;
  space.map(input.dataBase,4096n,3);
  assert.equal(cpu.run(1n),1n);
  assert.equal(new DataView(data.buffer).getBigUint64(4104,true),cpu.frame[29]);
  cpu.frame[PC]=input.start;
  assert.equal(cpu.run(1n),1n);
  assert.equal(cpu.frame[0],1n);
});

test("warmup reads the indirect call target before pushing and preserves both fault sites", () => {
  // CALL [RSP] uses the old stack pointer even on a split read.
  // CALL [RBX] can have an invalid source, an invalid stack, or both.
  for (const [hex, src, sp] of [
    ["ff1424",4093,4093], ["ff13",4093,4098], ["ff13",8190,4],
    ["ff13",4093,4], ["ff13",8190,4098], ["ff13",32,40],
  ]) {
    const input=snippet(hex+" cc c3");
    input.data=Buffer.alloc(8192,0xed);
    input.sp=input.dataBase+BigInt(sp);
    if(src+8<=8192) input.data.writeBigUInt64LE(input.start+BigInt(input.bytes.length-1),src);
    for(const versionedLocks of [false,true]) {
      const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
        tier,reference:tier===0,lock:1024n,versionedLocks,warmup:16,trace:true,follow:"observed",deopt:true}));
      for(const vm of [ref,jit]) vm.cpu.frame[3]=input.dataBase+BigInt(src);
      const label=[hex,src,sp,versionedLocks].join("/");
      for(let k=0;k<3;k++) {
        assert.equal(jit.run(1n),ref.run(1n),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        for(const p of [98304,90112])
          assert.deepEqual(jit.data.slice(p,p+4096),ref.data.slice(p,p+4096),label);
        if(ref.stop()!==0) break;
      }
      assert.equal(jit.cpu.counters().retired,0n);
    }
  }
});

test("retained Win64 fall-through stops at the exact budget, fault or code store", () => {
  // INC, RIP-relative LEA, load, store, INC, PXOR, INT3.
  const input=snippet("48ffc1 488d3500000000 488b13 488907 49ffc2 660fefc0 cc");
  const alias=0x50000000n;
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
    tier,reference:tier===0,lock:1024n,versionedLocks:true,warmup:32,trace:true,follow:"observed",deopt:true,
  }));
  const initial=ref.cpu.frame.slice();
  for(const vm of [ref,jit]) vm.space.map(alias,4096n,3);
  function check(budget,read=input.dataBase,write=input.dataBase+8n) {
    for(const vm of [ref,jit]) {
      const f=vm.cpu.frame;
      f.set(initial);
      f[0]=0xccn;
      f[3]=read;
      f[7]=write;
      f[26]=42n;
      vm.data[98304]=99;
      vm.data.fill(0,98312,98320);
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.slice(98312,98320),ref.data.slice(98312,98320));
  }
  check(9n);
  check(9n); // Retain the second visit before varying the slice.
  for(let n=1n;n<=7n;n++) check(n);
  check(9n,input.dataBase+4093n);
  assert.equal(jit.get(PC),input.entry+10n);
  check(9n,input.dataBase,input.dataBase+4093n);
  assert.equal(jit.get(PC),input.entry+13n);
  check(9n,input.dataBase,alias+16n);
  assert.equal(jit.get(PC),input.entry+17n);
  assert.equal(jit.get(10),0n);
  assert.equal(jit.cpu.counters().retired,0n);
});

test("a decoded warmup store refetches code written through an alias", () => {
  const input=snippet("488903 48ffc1 cc");
  const alias=0x50000000n;
  for(const tier of [0,1]) {
    const vm=paged(modules[1][1],input,{tier,lock:1024n,versionedLocks:true,warmup:8});
    vm.space.map(alias,4096n,3);
    vm.cpu.frame[0]=0xccn;
    vm.cpu.frame[3]=alias+3n;
    assert.equal(vm.run(10n),2n);
    assert.equal(vm.get(PC),input.entry+4n);
    assert.equal(vm.get(1),0n);
  }
});

test("a peeled private store stops before executing overwritten bytes through an alias", () => {
  const input=snippet("48ffc0 488902 ffc9 75f6 cc");
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:3,deopt:true,follow:"observed",trace:true,
  });
  cpu.frame[2]=input.dataBase;
  cpu.frame[1]=80n;
  assert.equal(cpu.run(320n),320n);
  assert(cpu.counters().retired>0n);
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  cpu.frame[PC]=input.start;
  cpu.frame[0]=0xcbn;
  cpu.frame[1]=80n;
  cpu.frame[2]=alias+6n;
  assert.equal(cpu.run(320n),3n);
  assert.equal(cpu.frame[PC],input.start+7n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.frame[0],0xccn);
  assert.equal(cpu.frame[1],80n);
});

test("indexed reads and writes retain the original fault address and partial results", () => {
  const mod=modules[1][1];
  for(const code of [
    "03048b 03448b04 03448b08 cc", // add eax,[rbx+rcx*4+d]
    "89448b08 89548b04 89048b cc", // descending writes
    "89048b 89548b04 89448b08 cc", // ascending writes
    "03040b 03440b04 03440b08 cc", // unscaled register pair
    "8b0c8b 03448b04 cc", // first load changes the index
    "8b048b ffc0 03448b04 d1e0 33448b08 cc", // arithmetic between three indexed reads
    "8b048b ffc1 03448b04 cc", // INC changes the index between loads
    "8b048b 48ffc3 03448b04 cc", // INC changes the base between loads
  ]) {
    const input=snippet(code);
    for(const soleThread of [false,true]) {
      const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,lock:1024n,versionedLocks:true,
        soleThread,warmup:1,follow:"observed",deopt:true,trace:true}));
      const unscaled=code.startsWith("03040b");
      function check(offset,budget) {
        const runs=[];
        for(const {cpu,data} of [ref,jit]) {
          const f=cpu.frame;
          f[PC]=input.entry;
          f[0]=0x12345678n;
          f[1]=5n;
          f[2]=0x99999999n;
          f[3]=input.dataBase+BigInt(offset)-(unscaled?5n:20n);
          for(let i=0;i<16;++i) data[98304+4080+i]=i*7+9;
          runs.push(cpu.run(budget));
        }
        assert.equal(runs[0],runs[1]);
        assert.deepEqual(ref.cpu.frame,jit.cpu.frame);
        assert.deepEqual(ref.data.slice(98304+4080,98304+4096),jit.data.slice(98304+4080,98304+4096));
      }
      check(4080,10n);
      check(4080,10n);
      assert(jit.cpu.counters().retired>0n);
      for(let n=0n;n<5n;++n) check(4080,n);
      for(let i=4084;i<4096;++i) check(i,10n);
    }
  }
});

test("store cycles keep every field version and publish final flags on each exit", () => {
  for (const tier of [1,2]) for (const shared of [false,true]) {
    for (const stores of ["8903 ffc0 894304 ffc0 894308","894308 ffc0 894304 ffc0 8903",
      "8903 ffc0 894302 ffc0 894301"]) {
      const input=snippet(stores+" ffc9 75f0 cc");
      const locks=shared?{lock:1024n,versionedLocks:true}:{};
      const [ref,jit]=[0,tier].map(level=>paged(modules[1][1],input,{
        ...locks,tier:level,deopt:true,warmup:3,trace:true,follow:"observed",
      }));
      const start=ref.cpu.frame.slice();
      function check(offset,budget,count=257n) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          cpu.frame[0]=0xfffffffffffffffdn;
          cpu.frame[1]=count;
          cpu.frame[3]=input.dataBase+BigInt(offset);
          data.fill(0xa5,98304,102400);
        }
        assert.equal(jit.run(budget),ref.run(budget));
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
        assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
        assert.equal(new BigUint64Array(jit.data.buffer,1024,1)[0]&1n,0n);
      }
      check(128,2000n);
      assert(jit.cpu.counters().retired>0n);
      for (let n=0n;n<=29n;++n) check(129,n,4n);
      for (const n of [1023n,1024n,1025n,1798n,1799n,1800n]) check(4084,n);
      for (let at=4085;at<4096;++at) check(at,128n);
    }
  }
});

test("loop field groups preserve gaps and commit only the prefix before a split fault", () => {
  for(const shared of [false,true]) for(const write of [false,true]) {
    // Read in ascending order or write in descending order. No access
    // may touch the twelve bytes following each 32-bit field.
    const input=snippet(write ? "894320 895310 890b ebf6" : "8b03 034310 8b5320 ebf6");
    const locks=shared?{lock:1024n,versionedLocks:true}:{};
    const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
      ...locks,tier,deopt:true,warmup:3,trace:true,follow:"observed",
    }));
    const start=ref.cpu.frame.slice();
    function check(offset,budget) {
      for(const {cpu,data} of [ref,jit]) {
        cpu.frame.set(start);
        cpu.frame.set([0x11223344n,0x55667788n,0x99aabbccn,input.dataBase+BigInt(offset)]);
        for(let i=0;i<4096;i++) data[98304+i]=(i*17+3)&255;
      }
      assert.equal(jit.run(budget),ref.run(budget));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
    }
    check(216,128n);
    assert(jit.cpu.counters().retired>0n);
    for(let n=1n;n<=8n;n++) check(123,n);
    check(write?-16:4080,16n);
    assert.equal(jit.get(PC),input.entry+(write?6n:2n));
    assert.equal(jit.get(STOP),write?8n:7n);
    assert.equal(jit.get(FAULT),input.dataBase+(write?-16n:4096n));
    for(let i=-40;i<0;i++) check(write?i:i+4096,4n);
  }
});

test("compact Tier 1 preserves the read that opens a cycle and honors sustained loop counts", () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  const input = snippet("833b03 ffc9 75f9 cc"); // cmp dword [rbx],3; dec ecx; jnz
  const entries = [0, 32, 64, 96];
  const bytes = Buffer.alloc(4096, 0xcc);
  bytes.set(input.bytes);
  for (const offset of entries.slice(1))
    bytes.set(snippet("488b13 488b7308 48034310 488903 cc").bytes, offset);
  input.bytes = bytes;
  input.data.fill(3);
  function compile(taken) {
    return optimize({ tier:"tier1", bytes, entries, hints:Uint32Array.from([...entries, 7]),
      weights:BigUint64Array.of((64n<<12n) | (3n<<26n) | (taken<<35n) | (64n<<49n)),
      shared:2, longMode:true, maximum:2n, measure:true });
  }
  const short = compile(30n), long = compile(63n);
  assert.equal(short.metrics.loops, 1);
  assert.equal(long.metrics.sustainedLoops, 1);
  assert(short.wasm.length < long.wasm.length);
  for (const artifact of [short, long]) {
    const pages = { observe(_bytes, _mode, _maximum, offer) {
      offer(artifact);
      return { close() {}, publish() {} };
    }};
    const config = { lock:1024n, lockMask:192n, versionedLocks:true };
    const ref = paged(mod, input, { ...config, reference:true });
    const jit = paged(mod, input, { ...config, tier:1, pages, deopt:true,
      trace:true, warmup:4, follow:"observed" });
    const initial = ref.cpu.frame.slice();
    for (const [pc, offset, budget] of [[0, 0, 1], [0, 0, 2], [0, 0, 3], [0, 0, 384],
      [0, 4093, 16], [0, 4096, 8], [32, 0, 4], [64, 4080, 10], [96, 4072, 5]]) {
      for (const { cpu, data } of [ref, jit]) {
        cpu.frame.set(initial);
        cpu.frame[PC] = input.start + BigInt(pc);
        cpu.frame[1] = 92n;
        cpu.frame[3] = input.dataBase + BigInt(offset);
        data.set(input.data, 98304);
      }
      assert.equal(jit.run(BigInt(budget)), ref.run(BigInt(budget)));
      assert.deepEqual(jit.cpu.frame, ref.cpu.frame);
      assert.deepEqual(jit.data.slice(98304, 102400), ref.data.slice(98304, 102400));
      for (const word of new BigUint64Array(jit.data.buffer, 1024, 32))
        assert.equal(word & 1n, 0n);
    }
    assert(jit.cpu.counters().retired > 0n);
  }
});

test("grouped baseline reads preserve scalar effects on saturation, short budgets and later faults", () => {
  const input=snippet("488b02 024207 480302 8b4a05 ebf2");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,
    lock:1024n,lockMask:192n,versionedLocks:true,deopt:true,warmup:3,follow:"observed",trace:true}));
  const start=ref.cpu.frame.slice();
  function check(offset,budget,saturated) {
    for(const {cpu,data} of [ref,jit]) {
      cpu.frame.set(start);
      cpu.frame[2]=input.dataBase+BigInt(offset);
      for(let i=0;i<16;i++) data[98304+4080+i]=i*13+5;
      new BigUint64Array(data.buffer,1024,1)[0]=saturated?0xfffffffffffffffen:0n;
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.equal(new BigUint64Array(jit.data.buffer,1024,1)[0]&1n,0n);
  }
  check(4080,500n,false);
  assert(jit.cpu.counters().retired>0n);
  for(let n=0n;n<18n;++n) check(4080,n,!!(n&1n));
  check(4088,50n,false);
  assert.equal(jit.cpu.frame[PC],input.start+9n);
  assert.equal(jit.cpu.frame[STOP],7n);
  check(4089,50n,true);
  assert.equal(jit.cpu.frame[PC],input.start);
});

test("an accumulating read loop commits the right registers at each slice boundary", () => {
  const input=snippet("0303 ffc0 034304 83e802 034308 ffc9 75ef cc");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,
    lock:1024n,versionedLocks:true,deopt:true,warmup:3,follow:"observed",trace:true}));
  const start=ref.cpu.frame.slice();
  for(const n of [3072n,1n,7n,9n,14n,1023n,1024n,1025n,1029n,1030n,4096n]) {
    for(const {cpu,data} of [ref,jit]) {
      cpu.frame.set(start);
      cpu.frame[0]=0xfffffffffffffff9n;
      cpu.frame[1]=500n;
      cpu.frame[3]=input.dataBase;
      new Uint32Array(data.buffer,98304,3).set([3,5,7]);
    }
    assert.equal(jit.run(n),ref.run(n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.equal(new BigUint64Array(jit.data.buffer,1024,1)[0],0n);
  }
  assert(jit.cpu.counters().retired>0n);
  assert.equal(jit.cpu.frame[0],6993n);
});

for(const pointer of [false,true]) test("a "+(pointer?"pointer":"grouped read")+" loop observes an aliased writer even on a saturated stripe", {timeout:30000}, async t => {
  const compiler=modules[1][1],entry=0x140001000n,base=0x400000000n;
  const lock=4096n,lockMask=192n,ready=5000;
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096);
  // Poll a field through a self link or sum the fields. The peer
  // counts down, then writes the second through a different mapping.
  code.set(snippet(pointer?"488b1b 488b4308 4885c0 74f4 cc":"488b03 48034308 74f7 cc").bytes);
  code.set(snippet("ffc9 75fc 48c7430801000000 cc").bytes,64);
  const space=new PageSpace(compiler,memory);
  space.map(entry,16384n,5);
  space.map(base,8192n,3);
  const cpu=new PagedCpu(compiler,{space,maximum:1n,lock,lockMask,versionedLocks:true,
    tier:1,warmup:4,follow:"observed",deopt:true,trace:true});
  const stamp=new BigUint64Array(memory.buffer,4096+128,1);
  const gate=new Int32Array(memory.buffer,ready,1);
  const data=new BigUint64Array(memory.buffer,8192,2);
  for(const generation of [0n,0xfffffffffffffffen]) {
    cpu.frame[PC]=entry;
    cpu.frame[3]=base;
    data.fill(0n);
    if(pointer) data[0]=base;
    stamp[0]=generation;
    assert.equal(cpu.run(3072n),3072n);
    assert(cpu.counters().retired>0n);
    assert.equal(stamp[0],generation);
    Atomics.store(gate,0,0);
    const iterations=8192n;
    const writer=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
      workerData:{memory,compiler,tier:0,frame:1024n,ready,lock,lockMask,versionedLocks:true,
        base:base+65536n,variable:0n,offset:8192n,entryOffset:64n,iterations},
    });
    t.after(()=>writer.terminate());
    await once(writer,"message");
    const done=once(writer,"message");
    Atomics.store(gate,0,1);
    Atomics.notify(gate,0);
    const retired=cpu.run(1n<<29n);
    const [[count,,stop]]=await done;
    assert.equal(stop,11n);
    assert.equal(count,2n*iterations+2n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal((retired-1n)%(pointer?4n:3n),0n);
    assert.equal(cpu.frame[0],1n);
    assert.equal(data[1],1n);
    assert(generation ? stamp[0]===generation : stamp[0]>0n && !(stamp[0]&1n));
  }
});

for (const shared of [false,true]) test("PE32 stack accesses preserve the first fault and wrap at 4 GiB, shared="+shared, () => {
  const start=0x401000n, mod=modules[1][1];
  // The first two operands fill eight bytes. Also vary the last two
  // widths so neither the span nor the fault address assumes dwords.
  for (const [code,push,tail] of [
    ["50 54 51 53 cc",true,4n], ["58 59 5b 5a cc",false,4n],
    ["50 54 66 51 66 53 cc",true,2n], ["58 59 66 5b 66 5a cc",false,2n],
  ]) {
    const extent=8n+2n*tail, high=0x100000000n;
    const input={...snippet(code),start,entry:start,dataBase:0n,sp:128n};
    const opts={longMode:false,...(shared && {lock:1024n,lockMask:192n,versionedLocks:true})};
    const ref=paged(mod,input,{...opts,tier:0,reference:true});
    const compiled=[1,2].map(tier=>paged(mod,input,{
      ...opts,tier,warmup:1,trace:true,follow:"observed",deopt:true,
    }));
    const startFrame=ref.cpu.frame.slice();
    function compare(sp,budget,otherPage) {
      let count;
      for(const vm of [ref,...compiled]) {
        const {cpu,data,space}=vm;
        if (otherPage) space.map(0xfffff000n,81920n,3);
        data.fill(0x77,81920,86016);
        data.fill(0x55,98304,102400);
        cpu.frame.set(startFrame);
        cpu.frame.set([11n,22n,33n,44n,sp]);
        const retired=vm.run(budget);
        if(vm===ref) {
          count=retired;
          continue;
        }
        const label=[code,sp,budget,otherPage].join("/");
        assert.equal(retired,count,label);
        assert.deepEqual(cpu.frame,ref.cpu.frame,label);
        for (const p of [81920,98304])
          assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      }
    }
    for(let i=0;i<5;i++) compare(128n,5n,false);
    for(const vm of compiled) assert(vm.cpu.counters().retired>0n);
    for(let n=1n;n<=5n;n++) compare(131n,n,false);
    compare(push ? 8n : 4088n,5n,false);
    assert.equal(ref.get(PC),start+2n);
    assert.equal(ref.get(FAULT),push ? high-tail : 4096n);
    assert.equal(ref.get(STOP),push ? 8n : 7n);
    for(let n=1n;n<=5n;n++) compare(push ? 8n : 0xfffffff8n,n,true);
    assert.equal(ref.get(4),push ? high-2n*tail : 2n*tail);
    compare(push ? 0n : high-extent,5n,true);
    assert.equal(ref.get(4),push ? high-extent : 0n);
    if(push) {
      // ESP itself is the second source. Capture it before decrementing.
      assert.equal(new DataView(ref.data.buffer).getUint32(86008,true),0xfffffffc);
    }
  }
});

test("grouped stores preserve push inputs, overlapping bytes and the first failing instruction", () => {
  const mod=modules[1][1];
  for(const shared of [false,true]) {
    const opts=shared?{lock:1024n,versionedLocks:true}:{};
    for(const [code,stack,steps] of [
      ["50 53 54 51 cc",true,5],
      ["50 4889e5 53 4892 54 cc",true,6],
      ["48894308 488913 66894b04 884309 cc",false,5],
      ["894308 66894306 884305 c643047e cc",false,5],
      ["894308 ffc0 89430c 92 894310 cc",false,6],
      ["894308 4883c308 89530c cc",false,4],
    ]) {
      const input=snippet(code);
      const [ref,jit]=[0,1].map(tier=>paged(mod,input,{...opts,tier,warmup:1,trace:true,
        follow:"observed",deopt:true}));
      function run(address,n=steps) {
        const retired=[];
        for(const vm of [ref,jit]) {
          const f=vm.cpu.frame;
          f[PC]=input.entry;
          f[0]=0x8394927b801267abn;
          f[1]=0xcd77n;
          f[2]=0x1020304050607080n;
          f[3]=stack?0x9876543210fedcban:address;
          f[4]=stack?address:input.sp;
          retired.push(vm.run(BigInt(n)));
        }
        assert.equal(retired[1],retired[0]);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
        assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
      }
      for(let round=0;round<3;round++) run(input.dataBase+208n);
      assert(jit.cpu.counters().retired>=BigInt(steps));
      for(let n=1;n<=steps;n++) run(input.dataBase+271n,n);
      run(input.dataBase-80n);
      assert.equal(jit.cpu.frame[STOP],8n);
      assert.equal(jit.cpu.frame[PC],input.entry);
      assert.equal(jit.cpu.frame[FAULT],input.dataBase-80n+(stack?-8n:8n));
      for(let i=-16n;i<=32n;i++) run(input.dataBase+i);
      for(let i=4070n;i<=4096n;i++) run(input.dataBase+i);
    }
  }
});

for(const code of ["50 53 54 51 cc","50 ffc0 53 54 cc"])
test("a grouped PUSH through an executable alias refetches the very next byte: "+code, () => {
  const input=snippet(code);
  const {space,cpu}=paged(modules[1][1],input,{
    lock:1024n,versionedLocks:true,tier:1,warmup:1,deopt:true,trace:true,follow:"observed",
  });
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  const f=cpu.frame;
  for(let i=0;i<2;i++) {
    f[PC]=input.start;
    f[4]=input.sp;
    assert.equal(cpu.run(10n),5n);
  }
  assert(cpu.counters().retired>0n);
  f[PC]=input.start;
  f[0]=0xccn;
  f[4]=alias+9n;
  assert.equal(cpu.run(10n),2n);
  assert.equal(f[0],0xccn,"an overwritten INC must not retire");
  assert.equal(f[4],alias+1n);
  assert.equal(f[PC],input.start+2n);
  assert.equal(f[STOP],11n);
});

test("outlined indirect calls and stack copies keep source and destination faults ordered", () => {
  // CALL [RBX], PUSH [RBX], POP [RBX]. The two translations can alias,
  // fail in either order or straddle nonadjacent physical pages.
  for(const op of ["ff13","ff33","8f03"]) {
    const input=snippet(op+" 90 cc"), imports=new Set();
    input.data=Buffer.alloc(8192);
    const pages={observe:()=>({publish({module}) {
      for(const {name} of WebAssembly.Module.imports(module)) imports.add(name);
    }})};
    const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,pages,lock:1024n,
      versionedLocks:true,warmup:2,trace:true,follow:"observed",deopt:true}));
    const initial=ref.cpu.frame.slice();
    function check(src,dst) {
      for(const {cpu,data} of [ref,jit]) {
        cpu.frame.set(initial);
        const pop=op==="8f03";
        cpu.frame[3]=input.dataBase+BigInt(pop?dst:src);
        cpu.frame[4]=input.dataBase+BigInt(pop?src:dst+8);
        const value=Buffer.alloc(8);
        value.writeBigUInt64LE(input.start+3n);
        for(let i=0;i<8 && src+i<8192;i++)
          data[(src+i<4096?98304:90112)+((src+i)&4095)]=value[i];
      }
      const label=op+" "+[src,dst];
      assert.equal(jit.run(4n),ref.run(4n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      for(const p of [98304,90112])
        assert.deepEqual(jit.data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
    }
    for(let i=0;i<5;i++) check(16,16);
    assert(imports.has("m3") && imports.has("m7"),op);
    for(const [src,dst] of [[8192,8192],[8192,16],[8,8192],[8,8191],[4093,40],[16,4093]])
      check(src,dst);
  }
});

test("a single outlined RET commits SP only after reading its target", () => {
  const input=snippet("c21000 cc"), imports=new Set();
  const pages={observe:()=>({publish({module}) {
    for(const {name} of WebAssembly.Module.imports(module)) imports.add(name);
  }})};
  const {cpu,data}=paged(modules[1][1],input,{tier:1,pages,lock:1024n,
    versionedLocks:true,warmup:2,follow:"observed",trace:true,deopt:true});
  const view=new DataView(data.buffer,98304,4096);
  for(let i=0;i<6;i++) {
    const target=0xffff800000000100n+BigInt(i);
    view.setBigUint64(8,target,true);
    cpu.frame[PC]=input.entry;
    cpu.frame[4]=input.dataBase+8n;
    assert.equal(cpu.run(1n),1n);
    assert.equal(cpu.frame[PC],target);
    assert.equal(cpu.frame[4],input.dataBase+32n);
  }
  assert(imports.has("m3"));
  view.setBigUint64(8,0x8000000000000100n,true);
  cpu.frame[PC]=input.entry;
  cpu.frame[4]=input.dataBase+8n;
  assert.equal(cpu.run(1n),0n);
  assert.equal(cpu.frame[PC],input.entry);
  assert.equal(cpu.frame[4],input.dataBase+8n);
  assert.equal(cpu.frame[STOP],18n);
  cpu.frame[PC]=input.entry;
  cpu.frame[4]=input.dataBase+4096n;
  assert.equal(cpu.run(1n),0n);
  assert.equal(cpu.frame[PC],input.entry);
  assert.equal(cpu.frame[4],input.dataBase+4096n);
  assert.equal(cpu.frame[STOP],7n);
  assert.equal(cpu.frame[FAULT],cpu.frame[4]);
});

test("outlined POP and RET read two full words with one version check", () => {
  const input=snippet("5b c3 cc"), imports=new Set();
  const pages={observe:()=>({publish({module}) {
    for(const {name} of WebAssembly.Module.imports(module)) imports.add(name);
  }})};
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,pages,
    lock:1024n,versionedLocks:true,warmup:3,follow:"observed",trace:true,deopt:true}));
  const saved=0xdeadbeef00123456n;
  function check(offset,budget) {
    for(const {cpu,data} of [ref,jit]) {
      const f=cpu.frame;
      f[PC]=input.start;
      f[3]=0n;
      f[4]=input.dataBase+BigInt(offset);
      const view=new DataView(data.buffer,98304,4096);
      view.setBigUint64(offset,saved,true);
      if(offset<=4080) view.setBigUint64(offset+8,input.start+2n,true);
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  for(let i=0;i<8;i++) check(7,3n);
  assert(imports.has("m8"));
  for(let n=0n;n<=3n;++n) check(4080,n);
  for(const vm of [ref,jit]) new BigUint64Array(vm.data.buffer,1024,1)[0]=0xfffffffffffffffen;
  check(9,2n);
  check(4088,2n);
  const f=jit.cpu.frame;
  assert.deepEqual([f[3],f[PC],f[STOP],f[FAULT]],
    [saved,input.entry+1n,7n,input.dataBase+4096n]);
});

test("a grouped POP and RET sequence restores through the exact stack fault", () => {
  const input=snippet("5b 415c 5f c3 cc");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,
    lock:1024n,lockMask:192n,versionedLocks:true,deopt:true,warmup:2,follow:"observed",trace:true}));
  const start=ref.cpu.frame.slice();
  function check(offset,budget) {
    for(const {cpu,data} of [ref,jit]) {
      cpu.frame.set(start);
      cpu.frame[4]=input.dataBase+BigInt(offset);
      const view=new DataView(data.buffer,98304,4096);
      for(const [i,v] of [11n,22n,33n,input.start+5n].entries())
        if(offset+8*i<=4088) view.setBigUint64(offset+8*i,v,true);
    }
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  for(let i=0;i<6;i++) check(0,10n);
  assert(jit.cpu.counters().retired>0n);
  for(let budget=1n;budget<=6n;budget++) check(4064,budget);
  check(4072,10n);
  const f=jit.cpu.frame;
  assert(jit.cpu.counters().misses>0n);
  assert.deepEqual([f[3],f[12],f[7]],[11n,22n,33n]);
  assert.equal(f[4],input.dataBase+4096n);
  assert.equal(f[PC],input.start+4n);
  assert.equal(f[STOP],7n);
  assert.equal(f[FAULT],f[4]);
  check(4080,10n);
  assert.equal(f[PC],input.start+3n);
});

for (const tier of [1,2]) test("a split Tier "+tier+" operand resumes at its own PC and repairs the invoking loop", () => {
  // INC RCX before the load makes replay of the whole block observable.
  const input=snippet("48ffc1 488b03 48ffc0 488903 ebf2");
  const {cpu,space,data}=paged(modules[1][1],input,{
    lock:1024n,lockMask:192n,versionedLocks:true,tier,warmup:4,
    deopt:true,follow:"observed",trace:true,
  });
  const view=new DataView(data.buffer);
  cpu.frame[3]=input.dataBase;
  assert.equal(cpu.run(50n),50n);
  assert.equal(view.getBigUint64(98304,true),10n);
  assert(cpu.profile().some(e=>e.tier===tier));
  const stamp=new BigUint64Array(data.buffer,1024,1);
  stamp[0]=0xfffffffffffffffcn;
  assert.equal(cpu.run(10n),10n);
  assert.equal(view.getBigUint64(98304,true),12n);
  assert.equal(stamp[0],0xfffffffffffffffen);
  cpu.frame[3]+=4093n;
  assert.equal(cpu.run(10n),1n);
  assert.equal(cpu.frame[1],13n);
  assert.equal(cpu.frame[PC],input.entry+3n);
  assert.equal(cpu.transfers().splitExits,1);
  assert.equal(cpu.transfers().splitRetired,0,"the first split faults at the load");
  assert.equal(cpu.frame[STOP],7n);
  assert.equal(cpu.frame[FAULT],input.dataBase+4096n);
  space.map(input.dataBase+4096n,36864n,3);
  assert.equal(cpu.run(4n),4n);
  assert.equal(cpu.run(500n),500n);
  assert.equal(cpu.frame[1],113n);
  assert.equal(cpu.frame[0],101n);
  assert.equal(cpu.frame[PC],input.start);
  assert.equal(data[98304+4093],101);
  assert.equal(cpu.counters().repairs,1n);
  assert(cpu.profile().some(e=>e.tier===1 && e.cache==="repair" && e.retired>0n),
    "page-crossing repair must report the baseline body, even with fixed Tier 2");
  const {misses}=cpu.counters();
  assert(misses>0n);
  const retry=cpu.transfers();
  assert.equal(retry.splitExits,Number(misses));
  assert.equal(retry.splitRetired,4*(retry.splitExits-1),"a retry retires the suffix from the load through the jump");
  assert.equal(retry.splitEligible,retry.splitExits-1);
  assert.equal(retry.splitRecompiled,1);
  assert.equal(retry.guardExits,0);
  assert.equal(cpu.run(50n),50n);
  assert.equal(cpu.frame[0],111n);
  assert.equal(cpu.counters().misses,misses);
  assert.equal(stamp[0],0xfffffffffffffffen);
});

test("register streams retain independent translations and permissions across baseline links", () => {
  // ADD RAX,[RBX] / JMP next / ADD RAX,[RDI+8] / MOV [RSI],RAX / JMP start
  const input=snippet("480303 eb00 48034708 488906 ebf2");
  const mod=modules[1][1];
  for(const soleThread of [false,true]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory),page=space.page;
    const calls=[];
    space.page=(va,access)=>{
      if(access!==4) calls.push([va,access]);
      return page(va,access);
    };
    const cpu=new PagedCpu(mod,{space,maximum:1n,tier:1,warmup:4,trace:true,
      lock:1024n,lockMask:192n,versionedLocks:true,soleThread,follow:"observed",deopt:true});
    const words=new BigUint64Array(memory.buffer),a=input.dataBase,b=a+4096n,d=b+4096n;
    new Uint8Array(memory.buffer).set(input.bytes,4096);
    space.map(input.entry,4096n,5);
    space.map(a,16384n,1);
    space.map(b,24576n,1);
    space.map(d,36864n,3);
    words[16384/8]=3n;
    words[24576/8+1]=5n;
    const f=cpu.frame;
    f[PC]=input.entry;
    f[3]=a;
    f[7]=b;
    f[6]=d;
    assert.equal(cpu.run(500n),500n);
    assert(cpu.counters().retired>0n);
    calls.length=0;
    assert.equal(cpu.run(500n),500n);
    assert.equal(f[0],1600n);
    assert.equal(words[36864/8],1600n);
    assert.deepEqual(calls,[[a,1],[b+8n,1],[d,2]]);
    f[6]=a;
    assert.equal(cpu.run(500n),3n);
    assert.equal(f[0],1608n);
    assert.equal(f[PC],input.entry+9n);
    assert.equal(f[STOP],8n);
    assert.equal(f[FAULT],a);
    assert.equal(words[16384/8],3n);
  }
});

test("a private split repair retains both data pages and the stack until it leaves the module", () => {
  // mov rax,[rbx] / mov rcx,[rsp] / add rax,rcx / mov [rbx],rax / jmp start
  const input=snippet("488b03 488b0c24 4801c8 488903 ebf1");
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const mod=modules[1][1], space=new PageSpace(mod,memory), page=space.page;
  const bytes=new Uint8Array(memory.buffer), words=new BigUint64Array(memory.buffer);
  const calls=[];
  space.page=(va,access)=>{
    if(access!==4) calls.push([va,access]);
    return page(va,access);
  };
  const cpu=new PagedCpu(mod,{space,frame:1024n,maximum:1n,tier:1,warmup:4,trace:true,
    lock:0n,lockMask:192n,versionedLocks:true,soleThread:true,follow:"observed",deopt:true});
  bytes.set(input.bytes,4096);
  const ptr=input.dataBase+4095n, stack=input.dataBase+8192n;
  space.map(input.start,4096n,5);
  space.map(input.dataBase,16384n,3);
  space.map(ptr+1n,32768n,3);
  space.map(stack,24576n,1);
  words[24576/8]=3n;
  cpu.frame[PC]=input.start;
  cpu.frame[3]=ptr;
  cpu.frame[4]=stack;
  assert.equal(cpu.run(500n),500n);
  assert.equal(cpu.counters().repairs,1n);
  const before=words.slice(0,32);
  calls.length=0;
  assert.equal(cpu.run(500n),500n);
  assert.equal(cpu.frame[0],600n);
  assert.deepEqual(calls,[[ptr,1],[ptr+1n,1],[stack,1],[ptr,2],[ptr+1n,2]]);
  assert.deepEqual(words.slice(0,32),before);
  assert.equal(bytes[16384+4095],600&255);
  assert.equal(words[32768/8],2n);
  space.map(ptr+1n,32768n,1);
  assert.equal(cpu.run(500n),3n);
  assert.equal(cpu.frame[STOP],8n);
  assert.equal(cpu.frame[FAULT],ptr+1n);
  assert.equal(bytes[16384+4095],600&255);
});

test("a split load repair keeps the loop, call, and return in a single baseline", () => {
  const input=snippet("e802000000 ebf9 488b03 c3");
  const {cpu,space,data}=paged(modules[1][1],input,{tier:1,warmup:4,trace:true,
    follow:"observed",deopt:true,lock:1024n,lockMask:192n,versionedLocks:true});
  space.map(input.dataBase+4096n,36864n,3);
  cpu.frame[3]=input.dataBase+4095n;
  data[98304+4095]=0x12;
  data[36864]=0x11;
  assert.equal(cpu.run(512n),512n);
  assert.equal(cpu.counters().repairs,1n);
  const {calls}=cpu.counters();
  assert.equal(cpu.run(512n),512n);
  assert.equal(cpu.counters().calls,calls+1n);
  assert.equal(cpu.frame[0],0x1112n);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.frame[PC],input.start);
});

test("a versioned baseline samples both XMM halves together before exposing an unaligned word", async t => {
  const compiler=modules[1][1], memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096);
  // A writer stores zero and -1 through a different mapping. The qword
  // straddles both halves of the reader's MOVDQU and a cache line.
  code.set(snippet("48c7c0ffffffff 488903 488913 ffc9 75ef").bytes);
  // Extract bytes 4..11, add 1 and trap if the result exceeds 1.
  code.set(snippet("f30f6f03 660f73d804 66480f7ec0 48ffc0 4883f801 7704 ffc9 75e5 cc").bytes,64);
  const lock=4096n,lockMask=192n,base=0x400000000n,entry=0x140001000n,ready=5000;
  const space=new PageSpace(compiler,memory);
  const cpu=new PagedCpu(compiler,{space,maximum:1n,lock,lockMask,versionedLocks:true,
    tier:1,warmup:4,follow:"observed",deopt:true,trace:true});
  space.map(entry,16384n,5);
  space.map(base,8192n,3);
  const f=cpu.frame,iterations=240000n,charge=8n*iterations;
  f[PC]=entry+64n;
  f[1]=iterations+128n;
  f[3]=base+55n;
  const words=new BigUint64Array(memory.buffer,Number(lock),32);
  assert.equal(cpu.run(128n*8n),128n*8n);
  assert(cpu.counters().retired>0n);
  assert(words.every(n=>n===0n),"an uncontended read must not advance a generation");
  const gate=new Int32Array(memory.buffer,ready,1);
  const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
    workerData:{memory,compiler,tier:1,frame:1024n,ready,lock,lockMask,versionedLocks:true,
      base:base+65536n,variable:59n,offset:8192n,iterations,perIteration:5n},
  });
  t.after(()=>worker.terminate());
  await once(worker,"message");
  const done=once(worker,"message");
  Atomics.store(gate,0,1);
  Atomics.notify(gate,0);
  assert.equal(cpu.run(charge),charge);
  assert.equal(f[STOP],0n);
  const [[n,,stop]]=await done;
  assert.equal(n,iterations*5n);
  assert.equal(stop,0n);
  assert(words.some(n=>n!==0n));
  assert(words.every(n=>!(n&1n)));
  f[PC]=entry+64n;
  f[1]=2n;
  words.fill(0xfffffffffffffffen);
  new DataView(memory.buffer).setBigUint64(8192+59,0xffffffffffffffffn,true);
  assert.equal(cpu.run(8n),8n);
  assert.equal(f[0],0n);
  assert(words.every(n=>n===0xfffffffffffffffen));
});

test("versioned reads distinguish uncontended, split, failed and saturated mappings", () => {
  const mod=modules[1][1], input=snippet("488b03 488903 cc");
  assert.throws(()=>paged(mod,input,{lock:1028n,versionedLocks:true}),RangeError);
  assert.throws(()=>paged(mod,input,{versionedLocks:true}),RangeError);
  for(const tier of [0,1,2]) {
    const {cpu,data,space}=paged(mod,input,{tier,lock:1024n,versionedLocks:true});
    const stamp=new BigUint64Array(data.buffer,1024,1);
    data.fill(0xab,98304,98312);
    cpu.frame[3]=input.dataBase;
    assert.equal(cpu.run(1n),1n);
    assert.equal(cpu.frame[0],0xababababababababn);
    assert.equal(stamp[0],0n);
    stamp[0]=0xfffffffffffffffcn;
    cpu.frame[0]=134n;
    assert.equal(cpu.run(2n),2n);
    assert.equal(stamp[0],0xfffffffffffffffen);
    cpu.frame[PC]=input.start;
    assert.equal(cpu.run(3n),3n);
    assert.equal(cpu.frame[0],134n);
    assert.equal(stamp[0],0xfffffffffffffffen);
    cpu.frame[PC]=input.start;
    cpu.frame[3]+=4093n;
    stamp[0]=0n;
    assert.equal(cpu.run(3n),0n);
    assert.equal(cpu.frame[STOP],7n);
    assert.equal(stamp[0],0n);
    space.map(input.dataBase+4096n,32768n,3);
    data[32768]=0x5a;
    assert.equal(cpu.run(1n),1n);
    assert.equal(cpu.frame[0],0x5a000000n);
    // Both pages map to the same stripe. The interpreter still takes
    // the lock. A compiled split read can sample it without a write.
    assert.equal(stamp[0],tier===0 ? 2n : 0n);
  }
});

test("scalar escape prefixes, reserved hints and long-mode stack widths", () => {
  for (const tier of [0,1,2,3]) {
    const source="f30f1efa f20f1c84d311223344 0f19c2 0f1fee 0f18cb 0f0dce";
    const input=snippet(source+" f30f44c1 f20f95c2 f30fca cc");
    const {cpu,run}=paged(modules[1][1],input,{tier});
    const f=cpu.frame;
    f[0]=5n; f[1]=17n; f[2]=0x12345678n; f[3]=0n;
    writeFlags(f,0x246n);
    assert.equal(run(6n),6n);
    assert.equal(f[PC],input.start+BigInt(source.replaceAll(" ","").length/2));
    assert.equal(run(3n),3n);
    assert.equal(f[0],17n);
    assert.equal(f[2],0x563412n);
    assert.equal(readFlags(f),0x246n);
    // An effective REX.W overrides 66. A later legacy prefix cancels it.
    for (const [bytes,size,n] of [["66486834128080",8,7],["4866683412",2,5]]) {
      const a=snippet(bytes+"cc");
      const x=paged(modules[1][1],a,{tier});
      assert.equal(x.run(1n),1n);
      assert.equal(x.cpu.frame[4],a.sp-BigInt(size));
      assert.equal(x.cpu.frame[PC],a.start+BigInt(n));
      const written=Array.from({length:size},(_,i)=>x.getData(4088-size+i));
      assert.deepEqual(written,size===8?[0x34,0x12,0x80,0x80,255,255,255,255]:[0x34,0x12]);
    }
    const call=snippet("66e801000000 cc c3");
    const x=paged(modules[1][1],call,{tier});
    assert.equal(x.run(2n),2n);
    assert.equal(x.cpu.frame[4],call.sp);
    assert.equal(x.cpu.frame[PC],call.start+6n);
  }
});

test("legacy repeat prefixes leave scalar execution intact and retain mode-specific operands", () => {
  for (const wide of [false,true]) for (const tier of [0,1,2,3]) {
    // REP ADD, REPNE NOT, PAUSE, then a mode-specific move or group 1.
    const input=snippet("f303c2 f2f7d0 f390 "+(wide?"63ca 6663da 4863f2":"82c105 82cc10 82f301")+" cc");
    if (!wide) {
      input.entry=input.start=0x400000n;
      input.dataBase=0x500000n;
    }
    const {cpu,run}=paged(modules[1][1],input,{tier,longMode:wide});
    const f=cpu.frame;
    f[0]=7n;
    f[1]=0x12345678n;
    f[2]=0x80001234n;
    f[3]=0x13214569n;
    const label=[wide,tier].join("/");
    assert.equal(run(3n),3n,label);
    assert.equal(f[PC],input.start+8n,label);
    assert.equal(f[0],0x7fffedc4n,label);
    assert.equal(f[1],0x12345678n,label);
    assert.equal(run(3n),3n,label);
    assert.equal(f[PC],input.start+BigInt(input.bytes.length-1),label);
    assert.equal(f[1],wide?0x80001234n:0x1234567dn,label);
    assert.equal(f[3],wide?0x13211234n:0x13214568n,label);
    if (wide) assert.equal(f[6],0xffffffff80001234n,label);
    else assert.equal(f[0],0x7ffffdc4n,label);
  }
});

test("LOOPcc and JCXZ use address size, preserve flags and stop exactly at either edge", () => {
  for (const wide of [false,true]) for (const addr of [false,true]) {
    const bits=wide?(addr?32:64):(addr?16:32);
    const mask=(1n<<BigInt(bits))-1n;
    const prefix=addr?"6667":"66";
    for (const tier of [0,1,2,3]) for (let op=0xe0;op<=0xe3;op++) {
      const input=snippet(prefix+op.toString(16)+"02 b011 b022 cc");
      if (!wide) {
        input.entry=input.start=0x400000n;
        input.dataBase=0x500000n;
      }
      const {cpu,run}=paged(modules[1][1],input,{tier,longMode:wide});
      const next=input.start+BigInt(prefix.length/2+2);
      for (const zero of [false,true]) for (const count of [0n,1n,2n,mask]) {
        const label=[bits,wide,tier,op,zero,count].join("/");
        const initial=count|(BigInt.asUintN(wide?64:32,0xfeedbeefcafe0000n)&~mask);
        const flags=zero?0xad7n:0xa97n;
        cpu.frame[PC]=input.start;
        cpu.frame[1]=initial;
        writeFlags(cpu.frame,flags);
        assert.equal(run(1n),1n,label);
        const after=(count-1n)&mask;
        const taken=op===0xe3?count===0n:after!==0n&&(op===0xe2||zero===(op===0xe1));
        assert.equal(cpu.frame[PC],next+(taken?2n:0n),label);
        assert.equal(cpu.frame[1],op===0xe3?initial:after|(bits===16?initial&~mask:0n),label);
        assert.equal(readFlags(cpu.frame),flags,label);
        assert.equal(cpu.frame[STOP],0n,label);
      }
    }
  }
});

test("ICEBP retains its own opcode and INTO takes a post-instruction trap only on overflow", () => {
  for (const wide of [false,true]) for (const tier of [-1,0,1,2,3]) {
    function machine(code) {
      const input=snippet(code);
      if (!wide) {
        input.start=input.entry=0x400000n;
        input.dataBase=0x500000n;
      }
      const {cpu,run}=paged(modules[1][1],input,{tier,longMode:wide,reference:tier<0});
      return {run,f:cpu.frame,start:input.start};
    }
    for (const [op,stop] of [["f1",28n],["f366f1",28n],["cc",11n],["cd03",13n]]) {
      const {run,f,start}=machine(op+" ffc0 cc");
      f[0]=42n;
      assert.equal(run(5n),1n,[op,wide,tier].join("/"));
      assert.equal(f[STOP],stop);
      assert.equal(f[PC],start+BigInt(op.length/2));
      assert.equal(f[0],42n);
      assert.equal(run(1n),1n);
      assert.equal(f[0],43n);
    }
    if (wide) {
      const {run,f,start}=machine("ce cc");
      assert.equal(run(2n),0n);
      assert.equal(f[PC],start);
      continue;
    }
    for (const overflow of [false,true]) for (const count of [1n,2n,3n,4n]) {
      const {run,f,start}=machine("83c001 ce 41 cc");
      f[0]=overflow?0x7fffffffn:1n;
      f[1]=3n;
      const done=overflow&&count>=2n?2n:count;
      assert.equal(run(count),done,[tier,count,overflow].join("/"));
      assert.equal(f[PC],start+done+2n);
      assert.equal(f[STOP],overflow&&count>=2n?29n:count===4n?11n:0n);
      assert.equal(f[1],done>=3n?4n:3n);
      if (done<=2n) assert.equal(readFlags(f)&0x800n,overflow?0x800n:0n);
    }
  }
});

test("MOVBE handles a split operand in either direction and preserves flags", () => {
  for (const wide of [false,true]) for (const tier of [-1,0,1,2,3]) {
    for (const bytes of wide?[2,4,8]:[2,4]) {
      const prefix=bytes===2?"66":bytes===4?"":"48";
      const input=snippet(prefix+"0f38f003 "+prefix+"0f38f107 cc");
      if (!wide) {
        input.start=input.entry=0x400000n;
        input.dataBase=0x500000n;
      }
      input.data=Buffer.alloc(8192,0x55);
      const order=Buffer.from("8123456789abcdef","hex").subarray(0,bytes);
      const at=4096-bytes/2;
      input.data.set(order,at);
      const {cpu,run,getData}=paged(modules[1][1],input,{tier,longMode:wide,reference:tier<0});
      const f=cpu.frame;
      writeFlags(f,0xad7n);
      f[0]=wide?0x1122334455667788n:0x55667788n;
      const high=bytes===2?f[0]&~65535n:0n;
      f[3]=input.dataBase+BigInt(at);
      f[7]=f[3];
      assert.equal(run(1n),1n);
      assert.equal(f[0],high|BigInt("0x"+order.toString("hex")));
      f[0]^=255n;
      assert.equal(f[PC],input.entry+BigInt(4+prefix.length/2));
      assert.equal(run(1n),1n);
      assert.equal(f[PC],input.entry+BigInt(8+prefix.length));
      assert.equal(readFlags(f),0xad7n);
      const stored=Buffer.from(order);
      stored[bytes-1]^=255;
      assert.deepEqual(Array.from(order,(_,i)=>getData(at+i)),[...stored]);
    }
  }
});

test("ARPL writes only for an RPL increase and TEST accepts the alternate group encoding", () => {
  for (const tier of [-1,0,1,2,3]) {
    const setup=(code)=>{
      const input=snippet(code+" cc");
      input.start=input.entry=0x400000n;
      input.dataBase=0x500000n;
      input.data=Buffer.alloc(4096);
      const vm=paged(modules[1][1],input,{tier,reference:tier<0,longMode:false});
      return {...vm,input,f:vm.cpu.frame};
    };
    for (const kind of ["reg","rw","ro"]) {
      const {input,space,run,data,f}=setup(kind==="reg"?"63c8":"630b");
      const view=new DataView(data.buffer);
      if (kind==="ro") space.map(input.dataBase,98304n,1);
      for (let a=0;a<4;++a) for (let b=0;b<4;++b) {
        const old=0x7654ab00+a;
        f[PC]=input.entry;
        f[0]=BigInt(old);
        f[1]=BigInt(0x1234+b);
        f[3]=input.dataBase;
        writeFlags(f,a<b?0xa97n:0xad7n);
        view.setUint32(98304,old,true);
        const fault=a<b&&kind==="ro";
        const changed=a<b&&!fault;
        assert.equal(run(1n),fault?0n:1n,[tier,kind,a,b].join("/"));
        assert.equal(f[PC],input.entry+(fault?0n:2n));
        if (fault) {
          assert.equal(f[STOP],8n);
          assert.equal(f[FAULT],input.dataBase);
        }
        assert.equal(Number(f[0]),changed&&kind==="reg"?old-a+b:old);
        assert.equal(view.getUint32(98304,true),changed&&kind==="rw"?old-a+b:old);
        assert.equal(readFlags(f),changed?0xad7n:0xa97n);
      }
    }
    for (const code of ["f6c880","66f7c80080","f7c800000080"]) {
      const {input,run,f}=setup(code);
      f[0]=0xffffffffn;
      writeFlags(f,0xad7n);
      assert.equal(run(1n),1n);
      assert.equal(f[PC],input.entry+BigInt(code.length/2));
      assert.equal(readFlags(f)&0x8c5n,code.length===6?0x80n:0x84n);
      assert.equal(f[0],0xffffffffn);
    }
  }
});

test("unprofiled update loops publish on time and repair split operands at both optimized tiers", () => {
  for (const wide of [false,true]) for (const tier of [2,3]) {
    const input=snippet(wide?"48830301 ebfa":"830301 ebfb");
    if (!wide) {
      input.entry=input.start=0x400000n;
      input.dataBase=0x500000n;
      input.sp=input.dataBase+4088n;
    }
    input.data=Buffer.alloc(4096);
    const {cpu,space,run,data}=paged(modules[1][1],input,{
      tier,longMode:wide,warmup:4,deopt:true,trace:true,
      lock:1024n,lockMask:448n,versionedLocks:true,
    });
    const f=cpu.frame, view=new DataView(data.buffer);
    const stamps=new BigUint64Array(data.buffer,1024,64);
    f[3]=input.dataBase;
    const label=[wide,tier].join("/");
    assert.equal(run(32n),32n,label);
    assert(cpu.profile().some(e=>e.tier===tier));
    const before=stamps[0];
    assert.equal(run(4096n),4096n,label);
    assert.equal(view.getUint32(98304,true),2064,label);
    // Publish at least once per 1024 guest instructions and release
    // before returning. Per-instruction acquisition would add 4096.
    assert(stamps[0]>=before+8n&&stamps[0]<=before+12n,label+" "+(stamps[0]-before));
    assert.equal(stamps[0]&1n,0n);
    assert.equal(run(1n),1n);
    assert.equal(view.getUint32(98304,true),2065);
    assert.equal(f[PC],input.entry+(wide?4n:3n));
    assert.equal(stamps[0]&1n,0n);
    assert.equal(run(1n),1n);
    f[3]+=4094n;
    const flags=readFlags(f);
    const old=stamps.slice();
    assert.equal(run(16n),0n,label);
    assert.equal(f[PC],input.entry);
    assert.equal(f[FAULT],input.dataBase+4096n);
    assert.equal(readFlags(f),flags);
    assert.deepEqual(stamps,old);
    assert.equal(view.getUint16(98304+4094,true),0);
    space.map(input.dataBase+4096n,36864n,3);
    view.setUint16(98304+4094,0xffff,true);
    assert.equal(run(512n),512n,label);
    assert.equal(view.getUint16(98304+4094,true),255);
    assert.equal(view.getUint16(36864,true),1);
    const {repairs,misses}=cpu.counters();
    assert.equal(repairs,1n,label);
    assert.equal(run(64n),64n);
    assert.equal(view.getUint16(98304+4094,true),287);
    assert.equal(cpu.counters().misses,misses);
    assert(stamps.every(n=>(n&1n)===0n));
  }
});

test("a checked scalar update locks each backing page once and never locks before a fault", () => {
  for (const wide of [false,true]) for (const prefix of ["","f0"]) for (const tier of [0,1,2,3]) {
    const input = snippet(prefix+(wide?"48":"")+"830301 cc");
    if (!wide) {
      input.entry = input.start = 0x400000n;
      input.dataBase = 0x500000n;
      input.sp = input.dataBase+4088n;
    }
    input.data = Buffer.alloc(8192);
    input.data.fill(255,4094,4094+(wide?8:4));
    for (const writable of [false,true]) {
      const {cpu,space,run,getData,data} = paged(modules[1][1],input,{
        tier,longMode:wide,trace:true,lock:1024n,lockMask:448n,versionedLocks:true,
      });
      const label = [wide,prefix,tier,writable].join("/");
      const stamps = new BigUint64Array(data.buffer,1024,64);
      if (!writable) space.map(input.dataBase+4096n,90112n,1);
      cpu.frame[3] = input.dataBase+4094n;
      const flags = readFlags(cpu.frame);
      assert.equal(run(1n),writable?1n:0n,label);
      assert.equal(cpu.frame[PC],input.start+(writable?BigInt(input.bytes.length-1):0n),label);
      if (writable) {
        assert.equal(readFlags(cpu.frame)&0x41n,0x41n,label);
      } else {
        assert.equal(readFlags(cpu.frame),flags,label);
        assert.equal(cpu.frame[STOP],8n,label);
        assert.equal(cpu.frame[FAULT],input.dataBase+4096n,label);
      }
      for (let i=0;i<(wide?8:4);i++)
        assert.equal(getData(4094+i),writable?0:255,label);
      for (let i=0;i<stamps.length;i+=8)
        assert.equal(stamps[i],writable&&(i===0||i===48)?2n:0n,label);
    }
  }
});

test("a split scalar load checks both generations and locks the pair if either is saturated", () => {
  for(const tier of [1,2]) {
    const input=snippet("488b03 cc");
    const {cpu,data,space}=paged(modules[1][1],input,{tier,lock:1024n,lockMask:192n,versionedLocks:true});
    space.map(input.dataBase+4096n,36864n,3);
    const stamps=new BigUint64Array(data.buffer,1024,16);
    data.fill(0x11,98304+4088,98304+4096);
    data.fill(0x22,36864,36872);
    const end=0xfffffffffffffffen;
    for (const [left,right] of [[4n,8n],[end,8n],[4n,end],[end,end]]) {
      stamps[0]=left;
      stamps[8]=right;
      cpu.frame[PC]=input.start;
      cpu.frame[3]=input.dataBase+4093n;
      assert.equal(cpu.run(1n),1n);
      assert.equal(cpu.frame[0],0x2222222222111111n);
      assert.equal(stamps[0],left!==end && right===end ? left+2n : left);
      assert.equal(stamps[8],right!==end && left===end ? right+2n : right);
    }
  }
});

for (const [batch,address] of [[false,61],[true,61],[false,4093],[true,4093]]) test(
  "versioned readers never observe a torn word during aliased "+
  (batch?"baseline stores":"locked NOT")+" at "+address, {timeout:30000}, async t => {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096);
  // Writers invert all 64 bits or store alternating patterns.
  // A reader reaches INT3 on any value
  // except 0 or -1, including a mixture of two halves of a word.
  code.set(snippet(batch?"48c7c0ffffffff 488903 488913 ffc9 75ef":"f048f713 9090 ffc9 75f6").bytes);
  code.set(snippet("488b03 48ffc0 4883f801 7704 ffc9 75f0 cc").bytes,64);
  const ready=5000,gate=new Int32Array(memory.buffer,ready,1);
  const workers=(batch?[1,2,0,1]:[0,2,1,2]).map((tier,i)=>{
    const writer=i<2,perIteration=writer?5n:6n,iterations=tier?160000n:12000n;
    const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
      workerData:{memory,compiler:modules[1][1],tier,frame:BigInt(i*1024),ready,
        versionedLocks:true,lock:4096n,lockMask:192n,base:0x400000000n+BigInt(i*65536),
        variable:BigInt(address),offset:8192n,entryOffset:writer?0n:64n,iterations,perIteration},
    });
    t.after(()=>worker.terminate());
    return {worker,count:perIteration*iterations};
  });
  await Promise.all(workers.map(({worker})=>once(worker,"message")));
  const done=workers.map(({worker})=>once(worker,"message"));
  Atomics.store(gate,0,1);
  Atomics.notify(gate,0);
  for(const [i,[[n,,stop]]] of (await Promise.all(done)).entries()) {
    assert.equal(stop,0n);
    assert.equal(n,workers[i].count);
  }
  assert.equal(new DataView(memory.buffer).getBigUint64(8192+address,true),0n);
});

function compare(vm, { regs, xmm, pages }, at) {
  for (let i = 0; i < 17; ++i) assert.equal(unsigned(vm.get(i)), regs[i], at + " slot " + i);
  assert.equal(unsigned(vm.flags()), regs[17], at + " flags");
  assert.equal(unsigned(vm.get(24)), regs[19], at + " FS base");
  assert.equal(unsigned(vm.get(25)), regs[20], at + " GS base");
  for (let i = 0; i < 32; ++i)
    assert.equal(unsigned(vm.get(26 + i)), xmm[(i >> 1) * 4 + (i & 1)], at + " XMM half " + i);
  for (const [i, page] of pages.entries()) {
    const result = new Uint8Array(page.length);
    for (let j = 0; j < page.length; ++j) result[j] = vm.getData(4096 * i + j);
    assert.deepEqual(result, page.slice(), at + " data page " + i);
  }
}

for(const tier of [0,1]) test("a shared store and polling loop lets an aliased peer complete before the quantum, tier="+tier, {timeout:30000}, async t => {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096);
  // Publish 1, then repeat the store until the peer sets the next
  // word. Both addresses are protected by the same physical stripe.
  code.set(snippet("b801000000 488903 48837b0800 74f6 cc").bytes);
  code.set(snippet("48c7430801000000 cc").bytes,64);
  // The interpreter can retain one private-page stripe for a batch.
  // Its peer sees the same physical memory at a different guest VA.
  const tagOffset=tier===0?2048:0;
  if(tagOffset) cacheTranslation(new BigUint64Array(memory.buffer),tagOffset/8,
    0x400000000n,8192n,3,4096n,192n);
  const workers=[0,1].map(i=>{
    const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
      workerData:{memory,compiler:modules[1][1],tier:i?0:tier,tagOffset:i?0:tagOffset,frame:BigInt(i*1024),ready:5000+i*4,
        versionedLocks:true,lock:4096n,lockMask:192n,base:0x400000000n+BigInt(i*65536),
        variable:0n,offset:8192n,entryOffset:i?64n:0n,iterations:1n<<40n},
    });
    t.after(()=>worker.terminate());
    return worker;
  });
  await Promise.all(workers.map(w=>once(w,"message")));
  const done=Promise.all(workers.map(w=>once(w,"message")));
  const gates=new Int32Array(memory.buffer,5000,2);
  function release(i) {
    Atomics.store(gates,i,1);
    Atomics.notify(gates,i);
  }
  const stamp=new BigUint64Array(memory.buffer,4096+128,1);
  release(0);
  // Wait past the interpreter warmup before letting the peer write.
  while(Atomics.load(stamp,0)<1024n && !t.signal.aborted) await new Promise(setImmediate);
  release(1);
  const [[[count,,stop]],[[other,,peerStop]]]=await done;
  assert.equal(stop,11n);
  assert.equal(peerStop,11n);
  assert.equal(other,2n);
  assert(count>3n*96n);
  assert.equal((count-2n)%3n,0n);
  assert.equal(stamp[0]&1n,0n);
  assert.deepEqual([...new BigUint64Array(memory.buffer,8192,2)],[1n,1n]);
});

for (const indirect of [false,true]) test("opposite stack and data mappings can make progress in shared loops, indirect="+indirect, {timeout:30000}, async t => {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  // RSP = RBX + 4096. Store RCX to both pages, then count down.
  // In the second loop write the stack first and follow a self link
  // at RBX+8. Each worker can then contend for the other's first lock.
  const code=snippet(indirect ? "488da300100000 48890c24 48890b 488b5b08 ffc9 75f1 cc"
    : "488da300100000 48890b 48890c24 ffc9 75f5 cc");
  const perIteration=indirect?5n:4n;
  if (indirect) for (const page of [8192,12288])
    new DataView(memory.buffer).setBigUint64(page+8,0x400000000n,true);
  new Uint8Array(memory.buffer,16384).set(code.bytes);
  const iterations=250000n, ready=5000;
  const workers=[8192n,12288n].map((offset,i)=>{
    const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
      workerData:{memory,compiler:modules[1][1],tier:1,frame:BigInt(i*1024),ready,
        versionedLocks:true,lock:4096n,lockMask:192n,base:0x400000000n,variable:0n,
        offset,second:i?8192n:12288n,iterations,perIteration},
    });
    t.after(()=>worker.terminate());
    return worker;
  });
  await Promise.all(workers.map(w=>once(w,"message")));
  const done=Promise.all(workers.map(w=>once(w,"message")));
  const gate=new Int32Array(memory.buffer,ready,1);
  Atomics.store(gate,0,1);
  Atomics.notify(gate,0);
  for(const [[n,,stop]] of await done) {
    assert.equal(n,perIteration*iterations);
    assert.equal(stop,0n);
  }
  const view=new DataView(memory.buffer);
  for(const address of [8192,12288]) {
    assert.equal(view.getBigUint64(address,true),1n);
    const stamp=view.getBigUint64(4096+(address>>6),true);
    assert(stamp>0n);
    assert.equal(stamp&1n,0n);
  }
});

test("compare-exchange, implicit LOCK, fences and precise unlock on faults", t => {
  const check = checkpoints(t, "locking");
  const ops = ["f0480113", "f0fe0b", "f0660fc113", "488713", "f0480fb113", "488b03",
    "f0480fb113", "0faef0", "0faee8", "0faef8", "0fc1c2", "0fb1d1", "89d1", "0fb1ca"];
  for (const delta of [0n, 7n]) {
    const input = snippet(ops.join(" "));
    const oracle = reference(input);
    const mod = modules[1][1];
    const engines = [initialize(mod, input), translated(mod, input, { lock: 1024n }),
      translated(mod, input, { lock: 1024n, tier: 2 })];
    const values = [0xff00000000000023n, 0x0123456789abcdefn, 0x1020304050607080n, input.dataBase + delta];
    oracle.regs.set(values);
    for (const vm of engines) values.forEach((n, i) => vm.put(i, n));
    for (const op of ops) {
      assert.equal(oracle.interpret(1), 1, op);
      check.state(oracle);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, oracle, op);
      }
    }
  }
  const input = snippet("f048ff03");
  const cpu = translated(modules[0][1], input, { lock: 1024n });
  const lock = new Int32Array(cpu.memory.buffer, 1024, 1);
  cpu.put(3, input.dataBase + 4093n);
  assert.equal(cpu.run(1n), 0n);
  assert.equal(cpu.stop(), 8);
  assert.equal(Atomics.load(lock, 0), 0);
  cpu.put(3, input.dataBase);
  assert.equal(cpu.run(1n), 1n);
  assert.equal(cpu.getData(0), 1);
  assert.equal(Atomics.load(lock, 0), 0);
});

for (const name of names) test(name + " AMD64 PE against the reference CPU", t => {
  const check = checkpoints(t, name);
  const input = fixture(name);
  const oracle = reference(input);
  const engines = modules.flatMap(([target, mod]) => [
    [target, initialize(mod, input)],
    [target + " JIT", translated(mod, input)],
    [target + " SSA", translated(mod, input, { tier: 2 })],
  ]);
  engines.push(["paged JIT", paged(modules[1][1], input, { tier: 2 })]);
  engines.push(["live interpreter", paged(modules[1][1], input, { tier: 0 })]);
  engines.push(["live baseline", paged(modules[1][1], input, {
    tier: 1, warmup: 2, follow: "observed", deopt: true, lock: 1024n,
  })]);
  engines.push(["adaptive JIT", paged(modules[1][1], input, { tier: 2, warmup: 12, lock: 1024n })]);
  let count = 0;
  for (const slice of [0, 1, 2, 3, 5, 17, 63, 4096, 100000, ...(full ? [0x7fffffff] : [])]) {
    const n = Number(engines[0][1].run(BigInt(slice)));
    assert.ok(n >= 0 && n <= slice);
    if (slice !== 0x7fffffff) assert.equal(n, slice);
    if (n) assert.equal(oracle.interpret(n), n, name + " reference retired count");
    if (slice !== 0x7fffffff) check.state(oracle);
    else checkpoints(t, name + "-end").state(oracle);
    count += n;
    for (const [index, [target, vm]] of engines.entries()) {
      if (index !== 0) assert.equal(vm.run(BigInt(slice)), BigInt(n));
      compare(vm, oracle, target + " at " + count);
      assert.equal(vm.stop(), n === slice ? 0 : vm.space ? 10 : 1, target + " at " + count);
      if (slice === 0x7fffffff) {
        assert.equal(vm.get(16), 0n);
        assert.equal(vm.get(0), 42n);
      }
    }
  }
});

test("page modules relocate across workers only after a full fetch-window match", () => {
  const mod = modules[1][1], queue = [], events = [];
  const registry=createPulmuPageRegistry({
    notify: (client,update)=>queue.push(()=>client.receive(structuredClone(update))),
    onEvent:(event,n)=>events.push([event,n]),
  });
  function worker(delta,extra={}) {
    const input=snippet("488d0500000000 cc");
    input.start=input.entry+=delta;
    input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4102)]);
    const pages=createPulmuPageClient(registry.index, msg=>registry.handle(pages,structuredClone(msg)));
    let compiled=0;
    const state=paged(mod,input,{tier:1,warmup:1,pages,lock:1024n,onCompile:()=>++compiled,...extra});
    return {...state,start:input.start,compiled:()=>compiled};
  }
  function enter(state) {
    state.cpu.frame[PC]=state.start;
    assert.equal(state.run(16n),2n);
    assert.equal(state.get(0),state.start+7n);
    assert.equal(state.stop(),11);
  }
  const a=worker(0n),b=worker(0x52000000n);
  enter(a); enter(a);
  assert.equal(a.compiled(),1);
  assert.deepEqual(events,[["published",1]]);
  enter(b);
  assert.equal(queue.length,1);
  queue.shift()();
  enter(b);
  assert.equal(b.compiled(),0);
  assert.equal(a.get(0),a.start+7n);
  // An old reply may race a write through another virtual address.
  const c=worker(0x70000n);
  enter(c);
  c.space.map(0x400002000n,4096n,3);
  c.space.write(0x400002003n,Buffer.of(1));
  c.cpu.frame[PC]=c.start;
  assert.equal(c.run(16n),2n);
  queue.shift()();
  c.cpu.frame[PC]=c.start;
  assert.equal(c.run(16n),2n);
  assert.equal(c.get(0),c.start+8n);
  assert.equal(c.compiled(),1);
  // A byte used only by a crossing instruction also belongs to the key.
  const d=worker(0x170000n);
  d.data[12288+13]=1;
  enter(d); enter(d);
  assert.equal(d.compiled(),1);
  assert.equal(queue.length,0);
});

test("a baseline-only client still exchanges translations without scheduling upgrades", () => {
  const sent=[],received=[];
  const bytes=new Uint8Array(4096);
  const artifact={starts:[16],tier:1};
  const client=createPulmuPageClient(new Int32Array(new SharedArrayBuffer(4)),m=>sent.push(m),false);
  const channel=client.observe(bytes,true,2n,m=>received.push(m));
  assert.equal(channel.promote,undefined);
  channel.publish(artifact);
  assert.equal(sent.length,1);
  assert.equal(sent[0].artifact,artifact);
  client.receive({id:sent[0].id,bytes,modules:[artifact]});
  assert.deepEqual(received,[artifact]);
  channel.close();
  assert.equal(sent.at(-1).release,true);
});

test("batched page scores use local deltas and subscribe to modules published after first use", () => {
  const bytes=new Uint8Array(4110), events=[];
  const registry=createPulmuPageRegistry({notify:(client,msg)=>client.receive(msg)});
  const worker=()=>{
    const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,msg),false,registry.heat);
    return pages;
  };
  const observe=(client,code=bytes,mode=true,max=2n,shared=true)=>
    client.observe(code,mode,max,artifact=>events.push(artifact),shared);
  const a=observe(worker()),b=observe(worker());
  assert.equal(a.charge(8,64),64);
  assert.equal(a.charge(8,64),64);
  assert.equal(b.charge(8,128),192);
  assert.equal(a.charge(8,128),256);
  assert.equal(b.charge(9,64),64);
  const changed=bytes.slice();
  changed[4109]=1;
  for (const args of [[changed],[bytes,false],[bytes,true,3n],[bytes,true,2n,2]])
    assert.equal(observe(worker(),...args).charge(8,64),64);
  const artifact={tier:1,starts:[8]};
  b.publish(artifact);
  assert.deepEqual(events,[]);
  a.charge(8,256);
  a.charge(8,512);
  assert.deepEqual(events,[artifact]);
  const more={tier:1,starts:[9]};
  b.publish(more);
  b.publish(more);
  assert.deepEqual(events,[artifact,more],"one update to existing subscribers per new body");
  a.close(); b.close();
});

test("two relocated CPUs share warmup without sharing budgets or bypassing pending code", () => {
  const registry=createPulmuPageRegistry({notify:(client,msg)=>client.receive(msg)});
  function worker(delta) {
    const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,msg),false,registry.heat);
    const input=snippet("ffc0 ebfc");
    input.start=input.entry+=delta;
    return paged(modules[1][1],input,{tier:1,warmup:()=>192,pages,follow:"observed",deopt:true,trace:true});
  }
  const a=worker(0n),b=worker(0x500000n);
  assert.equal(a.run(130n),130n);
  assert.equal(a.cpu.residency().entries,0);
  assert.equal(b.run(256n),256n);
  assert.equal(b.cpu.residency().entries,0);
  assert.equal(b.run(2n),2n);
  assert.equal(b.cpu.counters().retired,2n);
  assert.equal(a.get(0),65n);
  assert.equal(b.get(0),129n);
  assert.equal(b.get(PC)-a.get(PC),0x500000n);
  a.cpu.park();
  assert.equal(a.run(150n),150n);
  assert.equal(a.get(0),140n);
  assert.equal(a.run(2n),2n);
  assert.equal(a.cpu.residency().entries,1);
  assert.equal(a.get(0),141n);
});

test("an index collision or delayed message cannot install a different page or mode", () => {
  const source=new Uint8Array(4096),changed=source.slice();
  changed[4015]=1;
  const index=new Int32Array(new SharedArrayBuffer(4)).fill(-1);
  const sent=[], received=[];
  const client=createPulmuPageClient(index,msg=>sent.push(msg));
  const handle=client.observe(source,true,7n,entry=>received.push(entry));
  const id=sent[0].id;
  client.receive({id,bytes:changed,modules:[1]});
  assert.deepEqual(received,[]);
  client.receive({id,bytes:source,modules:[2]});
  handle.close();
  client.receive({id,bytes:source,modules:[3]});
  assert.deepEqual(received,[2]);
  const registry=createPulmuPageRegistry({notify:(to,item)=>received.push(item)});
  const thread={};
  registry.handle(thread,{id:1,source:{bytes:source,longMode:true,maximum:7n},artifact:{starts:[0]}});
  for(const [longMode,maximum,shared] of [[false,7n],[true,8n],[true,7n,false]]) {
    registry.handle(thread,{id:2,source:{bytes:source,longMode,maximum,shared}});
  }
  assert.deepEqual(received,[2]);
});

test("persistent optimized pages check compiler, entry metadata, payload and the complete code window", async () => {
  const bytes=new Uint8Array(4110);
  bytes.set(Buffer.from("48ffc0ebfb","hex"));
  const inputs={bytes,longMode:true,maximum:2n,shared:true,entries:[0],disk:["sample",4096,"key","0"]};
  const result=createPulmuOptimizer(modules[1][1])(inputs);
  let row;
  const cache={read:async()=>row,write:async(key,record)=>{row=record;}};
  await storePulmuPage(cache,"build-A",inputs,result);
  const saved=structuredClone(row);
  const restored=await restorePulmuPage(cache,"build-A",inputs);
  assert.equal(restored.cache,"disk");
  assert.equal(restored.deopt,true);
  assert.equal(await restorePulmuPage(cache,"build-B",inputs),undefined);
  assert.equal(await restorePulmuPage(cache,"build-A",{...inputs,disk:["other",4096,"key","0"]}),undefined);
  assert.equal(await restorePulmuPage(cache,"build-A",{...inputs,entries:[99]}),undefined);
  bytes[4109]++;
  assert.equal(await restorePulmuPage(cache,"build-A",inputs),undefined);
  bytes[4109]--;
  for (const change of [x=>x.wasm[0]^=1,x=>x.starts.push(9),x=>x.digest[5]^=64,x=>x.starts.push(-1)]) {
    row=structuredClone(saved);
    change(row);
    assert.equal(await restorePulmuPage(cache,"build-A",inputs),undefined);
  }
  const denied=createPulmuPageCache({open(){throw Error("Storage disabled");}});
  assert.deepEqual(await denied.list("sample"),[]);
  assert.deepEqual(await denied.profiles("sample"),[]);
  await denied.learn([[["sample",1],{calls:1}]]);
  assert.equal(await restorePulmuPage(denied,"build-A",inputs),undefined);
  await storePulmuPage(denied,"build-A",inputs,result);
  const baseline={...inputs,tier:"tier1",disk:["sample",4096,"key","tier1","0/0"]};
  row=undefined;
  await storePulmuPage(cache,"build-A",baseline,{...result,wasm:new Uint8Array(262145)});
  assert.equal(row,undefined);
  const built=createPulmuOptimizer(modules[1][1])({...baseline,hints:Uint32Array.of(0)});
  await storePulmuPage(cache,"build-A",baseline,built);
  const hit=await restorePulmuPage(cache,"build-A",baseline);
  assert.equal(hit.tier,1);
  assert.equal(hit.compileMs,built.compileMs);
  assert.equal(await restorePulmuPage(cache,"build-A",{...baseline,tier:"tier2"}),undefined);
  assert.equal(await restorePulmuPage(cache,"build-A",{...inputs,tier:"tier1"}),undefined);
});

function profileFixture(input) {
  const file=Buffer.alloc(0x2200);
  file.writeUInt16LE(0x5a4d);
  file.writeUInt32LE(0x80,60);
  file.writeUInt32LE(0x4550,0x80);
  file.writeUInt16LE(1,0x86);
  file.writeUInt16LE(0xf0,0x94);
  const section=0x98+0xf0;
  for(const [field,n] of [[8,8192],[12,4096],[16,8192],[20,512],[36,0x60000020]])
    file.writeUInt32LE(n,section+field);
  file.set(input.bytes,512);
  return file;
}

test("DLL profiles follow the process mapping and section lifetime across threads and relocations", async () => {
  const input=snippet("48ffc0 ebfb"), file=profileFixture(input);
  const bytes=pulmuExecutableWindow(file,pulmuExecutableSections(file),4096,4110);
  const jobs=[],reads=[],owner={},peer={};
  const cache={async list(key) { reads.push(key);return []; }};
  const registry=createPulmuPageRegistry({
    notify(){},
    compile(message,finish) { jobs.push(message);finish({}); },
  });
  const loader=createPulmuPageClient(registry.index,msg=>{
    assert.equal(msg.kind,"pulmuPageImage");
    assert.equal(msg.handle,17);
    void registry.map(owner,msg,file,"dll",cache);
  });
  loader.image(0x10000n,12288,17);
  await registry.map(peer,{base:0x20000n,size:12288,handle:21},file,"dll",cache);
  assert.deepEqual(reads,["dll"]);
  let serial=0;
  function run(process,base,longMode,code=bytes) {
    // Separate compile keys ensure a previous exact match cannot seed the test.
    const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,msg,process));
    const channel=client.observe(code,longMode,BigInt(++serial),()=>{},true,base);
    channel.publish({starts:[0],tier:1});
    channel.promote(0);
    channel.close();
    return jobs.shift().disk;
  }
  assert.equal(run(owner,0x21000n,true),undefined);
  assert.equal(run({},0x11000n,true),undefined);
  const changed=bytes.slice();
  changed[4109]^=1;
  assert.equal(run(peer,0x21000n,false,changed),undefined);
  const disk=run(owner,0x11000n,true);
  assert.deepEqual(disk.slice(0,2),["dll",4096]);
  assert.deepEqual(run(peer,0x21000n,false).slice(0,2),["dll",4096]);
  registry.unmap(owner,17);
  assert.equal(run(owner,0x11000n,false),undefined);
  assert.deepEqual(run(peer,0x21000n,true).slice(0,2),["dll",4096]);
  const warm=createPulmuPageRegistry({compile(message) { jobs.push(message); }});
  await warm.map({},{base:0x80000n,size:12288,handle:5},file,"dll",{list:async()=>[disk]});
  assert.equal(jobs.length,1);
  assert.equal(jobs[0].reason,"startup");
  assert.deepEqual(jobs[0].disk,disk);
});

for(const versionedLocks of [false,true]) test("previous hot RVAs start in parallel and only exact file-backed code can bind, versioned="+versionedLocks, async () => {
  const input=snippet("48ffc0 ebfb"),file=profileFixture(input);
  const sections=pulmuExecutableSections(file);
  assert.equal(sections.length,1);
  assert.equal(pulmuExecutableWindow(file,sections,4096,4110).length,4110);
  for(const [rva,len] of [[8192,4110],[7,4096],[0,4110],[4096,4111]])
    assert.equal(pulmuExecutableWindow(file,sections,rva,len),undefined);
  const mod=modules[1][1], jobs=[];
  async function launch(hints,delta) {
    const registry=createPulmuPageRegistry({
      notify:(client,message)=>client.receive(structuredClone(message)),
      compile(message,finish) { jobs.push({message,finish}); },
    });
    await registry.prepare(file,"exe",{list:async()=>hints});
    const process={};
    const pages=createPulmuPageClient(registry.index,msg=>msg.kind==="pulmuPageImage" ?
      registry.map(process,msg,file,"exe") : registry.handle(pages,structuredClone(msg),process));
    const program={...input,start:input.start+delta,entry:input.entry+delta};
    pages.image(program.start-4096n,12288);
    return paged(mod,program,{pages,lock:1024n,versionedLocks,tier:1,warmup:1,promoteAfter:10,trace:true});
  }
  const cold=await launch([],0n);
  assert.equal(cold.run(50n),50n);
  const first=jobs.shift().message;
  assert.equal(first.reason,"promote");
  assert.equal(first.disk[1],4096);
  const warm=await launch([first.disk,["exe",-1,"bad","1"],null],0x10000n);
  assert.equal(jobs.length,1);
  const {message,finish}=jobs.shift();
  assert.equal(message.reason,"startup");
  assert.equal(Number(message.shared),versionedLocks?2:1);
  finish({...createPulmuOptimizer(mod)(message),cache:"disk"});
  assert.equal(warm.run(50n),50n);
  assert.equal(warm.cpu.counters().tier2Retired,50n);
  assert.equal(warm.get(0),25n);
  file[514]^=1;
  const changed=await launch([first.disk],0n);
  assert.equal(jobs.length,0);
  assert.equal(changed.run(50n),50n);
  assert.equal(jobs[0].message.disk,undefined);
});

test("a guarded Tier 2 path forwards caller-specific returns and removes only fully covered stores",()=>{
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod),lock=1024n;
  const opts={tier:0,versionedLocks:true,lock};
  function build(parts,entries,counts) {
    const input=snippet("cc");
    input.bytes=Buffer.alloc(64,0xcc);
    for(const [at,body] of parts) snippet(body).bytes.copy(input.bytes,at);
    input.data=Buffer.alloc(8192,0x35);
    const request={bytes:input.bytes,maximum:2n,entries,hints:Uint32Array.from(entries),
      weights:BigUint64Array.from(entries,(v,i)=>BigInt(v)|(256n<<12n)|(BigInt(counts[i])<<26n)),
      longMode:true,shared:2,measure:true};
    assert.equal(optimize({...request,tier:"tier1"}).metrics.recordPaths,0);
    const result=optimize({...request,tier:"tier2"});
    const pages={observe(_code,_mode,_max,offer){offer(result);return {close(){},publish(){}};}};
    const ref=paged(mod,input,{...opts,reference:true});
    const initial=ref.cpu.frame.slice();
    const check=(at,offset,budget,rights=3,tag=rights,returnTo=input.entry+13n)=>{
      const {space,data}=paged(mod,input,opts),words=new BigUint64Array(data.buffer);
      space.tagOffset=1536;
      const jit=new PagedCpu(mod,{...opts,space,maximum:2n,tier:1,pages,deopt:true,warmup:4,trace:true});
      for (const mapping of [space,ref.space]) mapping.map(input.dataBase,98304n,rights);
      for (const p of [98304,90112]) ref.data.fill(0x35,p,p+4096);
      if (tag) cacheTranslation(words,192,input.dataBase,98304n,tag,lock,0n);
      for (const f of [ref.cpu.frame,jit.frame]) {
        f.set(initial);
        f[PC]=input.entry+BigInt(at);
        f[0]=0x06050403ffffffffn;
        f[1]=returnTo;
        f[2]=0x9091929394959697n;
        f[3]=input.dataBase+BigInt(offset);
        f[4]=f[3];
        writeFlags(f,0xad7n);
      }
      const label=[parts[0][1],at,offset,budget,rights,tag].join("/");
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.frame,ref.cpu.frame,label);
      for(const p of [98304,90112])
        assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      assert.equal(words[128]&1n,0n,label);
      return {retired:jit.counters().tier2Retired,stamp:words[128]};
    };
    return {m:result.metrics,check};
  }
  for (const [body,dead] of [
    ["488913 488b0b eb00",1], // replace all eight bytes
    ["8913 894b04 488b43f8 eb00",1], // two halves
    ["8913 488b4b08 eb00",0], // upper half survives
    ["488b0b 488913 eb00",1], // use the forwarded old word
    ["488b0b 8913 eb00",0],
  ]) {
    const {m,check}=build([[0,"488903 eb00"],[5,body]],[0,5],[2,body.split(" ").length]);
    assert.equal(m.deadStores,dead,body);
    const n=BigInt(2+body.split(" ").length);
    for (let b=1n;b<=n+1n;b++) check(0,512,b);
    for (const offset of [0,5,4084,4092,4095,8188,8192]) check(0,offset,n);
    check(0,512,n,1);
    check(0,512,n,3,0);
    check(5,512,n-2n);
    if (dead) assert.deepEqual(check(0,512,n),{retired:n,stamp:2n});
  }
  // Each CALL has its own return site, even with a shared leaf.
  for(const rewrite of [false,true]) {
    const leaf=rewrite?"48890c24 c3":"4801d0 c3";
    const {m,check}=build([[0,"e81b000000 ffc0 eb00"],[16,"e80b000000 ffc2 eb00"],[32,leaf]],
      [0,5,16,21,32],[1,2,1,2,2]);
    assert.equal(m.recordCalls,2);
    assert.equal(m.recordPaths,2);
    assert.equal(m.recordBlocks,rewrite?4:6);
    assert.equal(m.deadStores,rewrite?2:0);
    for(const at of [0,16]) {
      for (let b=1n;b<=6n;b++) check(at,512,b);
      for(const offset of [0,4,8,4098,8199]) check(at,offset,6n);
      check(at,512,6n,1);
      check(at,512,6n,3,0);
      assert.equal(check(at,512,rewrite?3n:5n).stamp,2n);
      if (rewrite) check(at,512,6n,3,3,0x800000000000n);
    }
    check(32,512,2n);
  }
  // Stable records and restored stack pointers can stay under one
  // bounded acquisition. A moving record must be checked again.
  for (const [parts,entries,sizes] of [
    [[[0,"e81b000000"],[5,"ffc0 ebf7"],[32,"4801d0 c3"]],[0,5,32],[1,2,2]],
    [[[0,"488943f8 eb00"],[6,"488953f8 488b4bf8 ebf0"]],[0,6],[2,3]],
  ]) {
    const {m,check}=build(parts,entries,sizes);
    assert.ok(m.recordLoops>0);
    assert.deepEqual(check(0,512,1000n),{retired:1000n,stamp:2n});
    assert.ok(check(0,512,4095n).stamp>=8n);
    for(const b of [1n,4n,5n,6n,11n,1023n,1024n,1025n,1027n]) check(0,512,b);
    check(0,512,100n,3,0);
    check(0,4095,100n);
  }
  const moving=build([[0,"488903 eb00"],[5,"488913 4883c308 ebf2"]],[0,5],[2,3]);
  assert.equal(moving.m.recordLoops,0);
  moving.check(0,4088,171n);
});

function sharedArrayReader(bytes,size) {
  const compiler=modules[1][1],entry=0x140001000n,base=0x400000000n;
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096),lock=4096n,lockMask=192n,ready=5000;
  bytes[bytes.length-2]=1-bytes.length;
  code.set(bytes);
  code.set(snippet("48c7c0ffffffff 488903 488913 ffc9 75ef").bytes,64);
  const result=createPulmuOptimizer(compiler)({bytes:code.slice(),tier:"tier2",entries:[0],
    hints:Uint32Array.of(0),weights:BigUint64Array.of((128n<<12n)|(size<<26n)|(63n<<35n)|(64n<<49n)),
    shared:2,maximum:1n,longMode:true,measure:true});
  const pages={observe(_code,_mode,_max,offer){offer(result);return {close(){},publish(){}};}};
  const space=new PageSpace(compiler,memory);
  space.tagOffset=2048;
  space.map(entry,16384n,5);
  space.map(base,8192n,3);
  const words=new BigUint64Array(memory.buffer);
  cacheTranslation(words,256,base,8192n,3,lock,lockMask);
  const cpu=new PagedCpu(compiler,{space,maximum:1n,lock,lockMask,versionedLocks:true,
    tier:1,warmup:4,follow:"observed",deopt:true,trace:true,pages});
  async function race(t,variable,attempts,trips,pass) {
    pass();
    assert.equal(cpu.counters().tier2Retired,size*trips);
    const iterations=320000n;
    const writer=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
      workerData:{memory,compiler,tier:1,frame:1024n,ready,lock,lockMask,versionedLocks:true,
        base:base+65536n,variable,offset:8192n,entryOffset:64n,iterations,perIteration:5n},
    });
    t.after(()=>writer.terminate());
    await once(writer,"message");
    const done=once(writer,"message");
    const gate=new Int32Array(memory.buffer,ready,1);
    Atomics.store(gate,0,1);
    Atomics.notify(gate,0);
    for(let i=0;i<attempts;i++) pass();
    const [[n,,stop]]=await done;
    assert.equal(n,iterations*5n);
    assert.equal(stop,0n);
    assert(words[(4096+128)/8]>0n);
    assert.equal(words[(4096+128)/8]&1n,0n);
  }
  return {cpu,entry,base,memory,metrics:result.metrics,race};
}

test("a concurrent write cannot commit a partial SIMD array prefix", {timeout:30000}, async t=>{
  const {cpu,entry,base,memory,metrics,race}=sharedArrayReader(snippet("483303 4883c308 ffc9 7500 cc").bytes,4n);
  assert.equal(metrics.vectorReductions,1);
  // Exactly one word can change. Its two valid values give complementary
  // reductions. Replaying a prefix twice drops the other words in it.
  const input=new BigUint64Array(memory.buffer,8192,241);
  let expected=0n;
  for(let i=0;i<input.length;i++) {
    if (i!==133) input[i]=BigInt(i+137)**11n;
    expected^=input[i];
  }
  const inverse=BigInt.asUintN(64,~expected);
  function pass() {
    const f=cpu.frame;
    f[PC]=entry;
    f[0]=0n;
    f[1]=241n;
    f[3]=base;
    assert.equal(cpu.run(964n),964n);
    assert(f[0]===expected || f[0]===inverse);
    assert.equal(f[1],0n);
    assert.equal(f[3],base+1928n);
    assert.equal(f[PC],entry+11n);
    assert.equal(f[STOP],0n);
  }
  await race(t,133n*8n,4800,241n,pass);
});

test("streaming readers retry one uncommitted trip on a concurrent generation change", {timeout:30000}, async t=>{
  // For every qword, (value + 1) < 2 holds only for zero and -1.
  // Subtract the carry from RDX, including on the unaligned seventh
  // element. That qword straddles two cache lines and has an alias.
  const body=snippet("488b03 48ffc0 4883f802 4883da00 4883c309 ffc9 7500 cc").bytes;
  const {cpu,entry,base,metrics,race}=sharedArrayReader(body,7n);
  assert.equal(metrics.sampledArrays,1);
  assert.equal(metrics.alignedArrays,0);
  function pass() {
    cpu.frame[PC]=entry;
    cpu.frame[1]=cpu.frame[2]=128n;
    cpu.frame[3]=base+5n;
    assert.equal(cpu.run(128n*7n),128n*7n);
    assert.equal(cpu.frame[2],0n);
    assert.equal(cpu.frame[3],base+5n+128n*9n);
    assert.equal(cpu.frame[STOP],0n);
  }
  await race(t,59n,2400,128n,pass);
});

for(const tier of ["tier1","tier2"]) test("array trips reuse one frame without crossing a stripe, page or partial budget, "+tier,()=>{
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod), lock=1024n;
  function compile(body,taken=62n) {
    const size=BigInt(body.split(" ").length+1);
    const input=snippet(body+"7500 cc");
    input.bytes[input.bytes.length-2]=1-input.bytes.length;
    input.data=Buffer.alloc(8192,0x5a);
    const result=optimize({tier,bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),
      weights:BigUint64Array.of((192n<<12n)|(size<<26n)|(taken<<35n)|(64n<<49n)),
      shared:2,longMode:true,maximum:2n,measure:true});
    return {input,result,size};
  }
  for (const [body,read,aligned,vector=false] of [
    ["0303 4883c304 ffc9",true,true,true],
    ["482b13 4883c308 48ffc9",true,true,true],
    ["3303 4883c304 83e901",true,true,true],
    ["483303 4883c308 4883c1ff",true,true,true],
    ["440303 4883c304 48ffc9",true,true,true],
    ["480303 4883c308 ffc9",true,true,true],
    ["1303 4883c304 ffc9",true,true],
    ["480303 488d5bf8 ffc9",true,true],
    ["488b53f8 4801d0 4883c310 ffc9",true,true],
    ["488903 4883c308 ffc9",false,true],
    ["488b13 4801c2 48895308 4883c310 ffc9",false,true],
    ["8903 0fb65301 01d0 4883c304 ffc9",false,true],
    ["8b03 894304 4883c309 ffc9",false,false],
  ]) {
    const {input,result,size}=compile(body), m=result.metrics;
    assert.equal(m.arrayLoops,1,body);
    assert.equal(m.sampledArrays,+read,body);
    assert.equal(m.alignedArrays,+aligned,body);
    assert.equal(m.vectorReductions,Number(tier==="tier2" && vector),body);
    if (vector && tier==="tier2") {
      assert.equal(compile(body,56n).result.metrics.vectorReductions,0);
      assert(Buffer.from(result.wasm).includes(Buffer.from([0xfd,0,body.includes("c308")?3:2,0])));
    }
    assert.equal(compile(body,40n).result.metrics.arrayLoops,0);
    const pages={observe(_code,_mode,_max,offer){
      offer(result);
      return {close(){},publish(){}};
    }};
    const opts={tier:0,lock,versionedLocks:true};
    const ref=paged(mod,input,{...opts,reference:true});
    const initial=ref.cpu.frame.slice();
    function run(offset,budget,counter=65n,rights=3,access=rights,stamp=0n) {
      const {space,data}=paged(mod,input,opts), words=new BigUint64Array(data.buffer);
      space.tagOffset=1536;
      const jit=new PagedCpu(mod,{...opts,space,maximum:2n,tier:1,pages,deopt:true,warmup:4,trace:true});
      for (const mapping of [space,ref.space]) mapping.map(input.dataBase,98304n,rights);
      for(const p of [98304,90112]) for(let i=0;i<4096;i++)
        ref.data[p+i]=data[p+i]=(i*137+(i>>4)*53+p/4096)&255;
      if (access) cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,access,lock,0n);
      words[128]=stamp;
      for (const f of [ref.cpu.frame,jit.frame]) {
        f.set(initial);
        f[0]=0x8172635445362718n;
        f[1]=counter;
        f[2]=f[8]=0xfffffffefffffffcn;
        f[3]=input.dataBase+BigInt(offset);
      }
      const label=[body,offset,budget,rights,access,stamp].join("/");
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.frame,ref.cpu.frame,label);
      for (const p of [98304,90112])
        assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      assert.equal(words[128]&1n,0n,label);
      if ((offset===1024 || offset===1025) && budget===size*65n && access===3 && !stamp) {
        assert.equal(jit.counters().retired,budget,label);
        assert.equal(words[128],read?0n:2n,label);
      }
    }
    for (const n of [1n,size-1n,size,2n*size-1n,size*65n-1n,size*65n]) run(1024,n);
    run(1025,size*65n);
    for (const d of [1,2,3,5,7,15]) run(4096-d-16*8,23n*size);
    for (const offset of [0,3,16,4080,4093,4096,8184,8192]) run(offset,63n*size+1n);
    run(1024,size*23n,23n,3,0);
    run(1024,size*65n,65n,1);
    run(1024,size*65n,65n,3,1);
    run(1024,size*65n,65n,3,3,0xfffffffffffffffen);
    run(1024,size*650n,650n);
    if (tier==="tier2" && vector) {
      for (const counter of [0n,1n,3n,4n,5n,7n,8n,9n,0x10100000006n,0xffffffffffffffffn])
        for (const budget of [4n*size+3n,5n*size,17n*size,1023n,1025n]) run(3104,budget,counter);
    }
  }
  for (const body of ["488b1b 4883c308 ffc9","488903 4883c304 ffc9",
    "8903 01d3 ffc9","8b03 894204 4883c304 ffc9","f0ff03 4883c304 ffc9"])
    assert.equal(compile(body).result.metrics.arrayLoops,0,body);
});

for(const tier of ["tier1","tier2"]) test("a mixed record holds one stripe and forwards covered reads, "+tier,()=>{
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod),lock=1024n;
  function compile(body,visits=64n) {
    const size=body.split(" ").length+1;
    const input=snippet(body+" eb00 cc");
    input.data=Buffer.alloc(8192,0x5a);
    const result=optimize({tier,bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),
      weights:BigUint64Array.of((visits<<12n)|(BigInt(size)<<26n)),
      shared:2,longMode:true,maximum:2n,measure:true});
    return {input,result,size:BigInt(size)};
  }
  for(const [body,stack,forward,reuse] of [
    ["488b0b 48894308 0fb7530a 488b03",false,1,1], // Read across a disjoint store.
    ["488903 4883c308 488b53f8 488b0b",false,1,0], // Renamed base.
    ["488903 894b02 0fb64303",false,1,0], // Nearest covering store.
    ["50 53 59 5a",true,2,0], // PUSH RAX, PUSH RBX, POP RCX, POP RDX.
    ["48894c2408 488b442408 4889442410",true,1,0],
  ]) {
    const {input,result,size}=compile(body);
    const m=result.metrics;
    assert.equal(m.mixedBlocks,1,body);
    assert.equal(m.mixedStack,+stack,body);
    assert.equal(m.forwardedLoads,forward,body);
    assert.equal(m.reusedLoads,reuse,body);
    const opts={tier:0,lock,versionedLocks:true};
    const ref=paged(mod,input,{...opts,reference:true});
    const initial=ref.cpu.frame.slice();
    const pages={observe(_code,_mode,_maximum,receive) {
      receive(result);
      return {close(){},publish(){}};
    }};
    function run(offset,budget,rights=3,access=rights) {
      const {space,data}=paged(mod,input,opts);
      space.tagOffset=1536;
      const jit=new PagedCpu(mod,{...opts,space,maximum:2n,tier:1,pages,deopt:true,warmup:4,trace:true});
      for(const mapping of [space,ref.space]) mapping.map(input.dataBase,98304n,rights);
      for(const p of [98304,90112]) ref.data.fill(0x5a,p,p+4096);
      const words=new BigUint64Array(data.buffer);
      if(access) cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,access,lock,0n);
      for(const f of [ref.cpu.frame,jit.frame]) {
        f.set(initial);
        f[0]=0x8172635445362718n;
        f[1]=0xabcd98ffn;
        f[3]=0xffeeddccbbaa9988n;
        f[stack?4:3]=input.dataBase+BigInt(offset);
      }
      const label=[body,offset,budget,rights,access].join("/");
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.frame,ref.cpu.frame,label);
      for(const p of [98304,90112])
        assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      assert.equal(words[128]&1n,0n,label);
      if(offset===512 && budget===size && access===3) {
        assert.equal(jit.counters().retired,size);
        assert.equal(words[128],2n,label);
      }
    }
    for(let budget=1n;budget<=size;++budget) run(512,budget);
    for(const offset of [0,3,4084,4095,4100,8180,8192]) run(offset,size);
    run(512,size,3,0);
    run(512,size,3,1);
    run(512,size,1);
  }
  for(const body of ["8903 488b03","488903 488b0a","488903 f048ff03 488b03","488b1b 488903"])
    assert.equal(compile(body).result.metrics.mixedBlocks,0,body);
  assert.equal(compile("488903 488b03",8n).result.metrics.mixedBlocks,0);
});

test("a promoted mixed block releases the preceding loop's stripes on a tag hit",()=>{
  const mod=modules[1][1], lock=1024n;
  // Store, decrement and loop. The fallthrough writes the same stripe
  // and immediately reloads its result. Keep both blocks in one module.
  const input=snippet("48895308 ffc9 75f8 488903 488b13 eb00 cc");
  input.data=Buffer.alloc(8192,0x5a);
  const shared={bytes:input.bytes,entries:[0,8],hints:Uint32Array.of(0,8),longMode:true,shared:2,maximum:2n,measure:true};
  const weights=BigUint64Array.from([0n,8n],pc=>pc|(64n<<12n)|(3n<<26n));
  const optimize=createPulmuOptimizer(mod);
  const baseline=optimize({...shared,weights,tier:"tier1"});
  assert.equal(baseline.metrics.mixedBlocks,0);
  const result=optimize({...shared,weights,tier:"tier2"});
  assert.equal(result.metrics.mixedBlocks,1);
  assert.equal(result.metrics.forwardedLoads,1);
  const opts={tier:0,lock,versionedLocks:true};
  const pages={observe(_code,_mode,_maximum,receive) {
    receive(result);
    return {close(){},publish(){}};
  }};
  function run(offset,budget,rights=3,tag=rights,stamp=0n) {
    const ref=paged(mod,input,{...opts,reference:true}),{space,data}=paged(mod,input,opts);
    space.tagOffset=1536;
    const jit=new PagedCpu(mod,{...opts,space,maximum:2n,tier:1,pages,deopt:true,warmup:4,trace:true});
    const words=new BigUint64Array(data.buffer);
    for(const mapping of [space,ref.space]) mapping.map(input.dataBase,98304n,rights);
    if(tag) cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,tag,lock,0n);
    words[128]=stamp;
    jit.frame.set(ref.cpu.frame);
    for(const frame of [jit.frame,ref.cpu.frame]) {
      frame[0]=0x8877665544332211n;
      frame[1]=3n;
      frame[2]=0xabcd98ffn;
      frame[3]=input.dataBase+BigInt(offset);
    }
    const label=[offset,budget,rights,tag,stamp].join("/");
    assert.equal(jit.run(budget),ref.run(budget),label);
    assert.deepEqual(jit.frame,ref.cpu.frame,label);
    for (const p of [98304,90112])
      assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
    assert.equal(words[128]&1n,0n,label);
    if (offset===512 && budget===12n && tag===3) {
      assert.equal(jit.counters().retired,budget,label);
      assert.equal(jit.frame[2],jit.frame[0],label);
      if(stamp) assert.equal(words[128],stamp,label);
    }
  }
  for (let budget=1n;budget<=13n;budget++) run(512,budget);
  for (const offset of [0,3,4081,4088,4093,4096,8184]) run(offset,12n);
  run(512,12n,1);
  run(512,12n,3,1);
  run(512,12n,3,0);
  run(512,12n,3,3,0xfffffffffffffffen);
});

test("Tier 2 groups remaining integer checks only on hot matching Tier 1 evidence",()=>{
  const mod=modules[1][1],baseline=createPulmuOptimizer(mod),promote=createPulmuOptimizer(mod),lock=1024n;
  const groups=m=>[m.profiledReadGroups,m.profiledWriteGroups,m.profiledSections,m.profiledChecksSaved];
  function compile(body,loop=false) {
    // Each space delimits an instruction. Include the terminating JMP.
    const size=BigInt(body.split(" ").length+1),input=snippet(body+" eb00 cc");
    const entries=loop?[0,32]:[0];
    if(loop) {
      const bytes=Buffer.alloc(4096,0xcc);
      input.bytes.copy(bytes);
      bytes[input.bytes.length-2]=33-input.bytes.length;
      bytes.set([0xeb,0xde],32);
      input.bytes=bytes;
    }
    const common={bytes:input.bytes,entries,hints:Uint32Array.from(entries),shared:2,longMode:true,maximum:2n,measure:true};
    const profile=n=>BigUint64Array.from(entries,pc=>BigInt(pc)|(n<<12n)|((pc?1n:size)<<26n));
    const first=baseline({...common,tier:"tier1",weights:profile(256n),advice:true});
    const [section]=WebAssembly.Module.customSections(first.module,"pulmu:advice");
    const src=new DataView(section);
    const advice=Uint32Array.from({length:(src.byteLength-1)/4},(_,i)=>src.getUint32(1+i*4,true));
    const notes=word=>advice.map(w=>(w&4095)===0?word:w);
    const run=(hints,n=256n)=>promote({...common,tier:"tier2",weights:profile(n),advice:hints});
    function withProfile(weights) {
      return promote({...common,tier:"tier2",weights,advice}).metrics;
    }
    const empty=m=>assert.deepEqual(groups(m),[0,0,0,0],body);
    empty(first.metrics);
    if(!loop) {
      const w=advice[0];
      empty(run().metrics);
      empty(run(advice,31n).metrics);
      empty(withProfile(undefined));
      const [row]=profile(256n);
      empty(withProfile(BigUint64Array.of(row+1n))); // neighboring PC
      empty(withProfile(BigUint64Array.of(row+(1n<<26n)))); // wrong instruction count
      for(const invalid of [w|0x80000000,w^4096,w&~(15<<20)]) empty(run(notes(invalid)).metrics);
    }
    return {input,size,result:run(advice),empty};
  }
  // Adjacent fields already share a check. Distinct bases, an excessive
  // span, or a locked operation cannot qualify solely from a profile.
  for(const body of ["488b03 488b4b08 488b5310","488903 48894b08 48895310",
    "488b03 488b4f18 488b5330","488903 48894f18 48895330","488b03 488b9300100000","488b03 f048ff4310"]) {
    const {empty,result}=compile(body);
    empty(result.metrics);
  }
  // The original loop can keep its translations and write stripes.
  for(const body of ["48894328 48890b 4801c1 48894b10 48897718"]) {
    const {empty,result}=compile(body,true);
    empty(result.metrics);
  }
  for(const [body,expected,stores] of [
    ["488b4328 488b0b 4831c1 488b5310",[1,0,0,2],0],
    ["48894328 48890b 4801c1 48894b10",[0,1,0,2],1],
    ["488b4328 488b0b 4801c1 488b5310 488b7718",[0,0,1,2],0],
    ["48894328 48890b 4801c1 48894b10 48897718",[0,0,1,2],2],
    ["488b07 48894328 488b4b10 4801c1 48890b 48897718",[0,0,1,2],2],
    ["488b07 488b4328 488b0b 4801c1 488b5310 488b7718",[0,0,1,2],0],
  ]) {
    const {input,result,size}=compile(body);
    assert.equal(result.metrics.mixedBlocks,0,body);
    assert.deepEqual(groups(result.metrics),expected,body);
    input.data=Buffer.from(Array.from({length:8192},(_,i)=>i*139+(i>>9)));
    const pages={observe(_code,_mode,_maximum,receive) {
      receive(result);
      return {close(){},publish(){}};
    }};
    const opts={tier:0,lock,versionedLocks:true};
    const ref=paged(mod,input,{...opts,reference:true});
    const initial=ref.cpu.frame.slice();
    function compare(offset,budget,other=384,rights=3,access=rights,stamp=0n) {
      const {space,data}=paged(mod,input,opts);
      space.tagOffset=1536;
      const jit=new PagedCpu(mod,{...opts,space,maximum:2n,tier:1,pages,deopt:true,warmup:4,trace:true});
      for(const mapping of [space,ref.space]) mapping.map(input.dataBase,98304n,rights);
      for(const p of [98304,90112]) ref.data.set(data.subarray(p,p+4096),p);
      const words=new BigUint64Array(data.buffer);
      words[128]=stamp;
      // Force a hit, a miss or insufficient rights in the CPU's private table.
      if(access) cacheTranslation(words,space.tagOffset/8,input.dataBase,98304n,access,lock,0n);
      for(const f of [ref.cpu.frame,jit.frame]) {
        f.set(initial);
        f[0]=0xa12233445566b477n;
        f[1]=0x321010f0n;
        f[3]=input.dataBase+BigInt(offset);
        f[7]=input.dataBase+BigInt(other);
      }
      const label=[body,offset,budget,other,rights,access,stamp].join("/");
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.frame,ref.cpu.frame,label);
      for(const p of [98304,90112]) assert.deepEqual(data.subarray(p,p+4096),ref.data.subarray(p,p+4096),label);
      assert.equal(words[128]&1n,0n,label);
      if(offset===512 && budget===size && other===384 && access===3 && !stamp) {
        assert.equal(jit.counters().retired,size,label);
        assert.equal(words[128],BigInt(2*stores),label);
      }
    }
    for(let budget=1n;budget<=size+1n;budget++) compare(512,budget);
    for(const offset of [1,4048,4049,4056,4079,4095,4096,8145,8185]) compare(offset,size);
    for(const addr of [512,8168,8192]) compare(512,size,addr);
    compare(512,size,384,1);
    compare(512,size,384,3,1);
    compare(512,size,384,3,0);
    compare(512,size,384,3,3,0xfffffffffffffffcn);
    compare(512,size,384,3,3,0xfffffffffffffffen);
  }
});

test("Tier 1 advice suppresses repeated failures without licensing loads across workers",()=>{
  const mod=modules[1][1],base=createPulmuOptimizer(mod),promote=createPulmuOptimizer(mod);
  const input=body=>({bytes:snippet(body+" eb00 cc").bytes,entries:[0],hints:Uint32Array.of(0),
    weights:BigUint64Array.of((64n<<12n)|(3n<<26n)),shared:2,longMode:true,maximum:2n,measure:true});
  function words(module) {
    const [section]=WebAssembly.Module.customSections(module,"pulmu:advice");
    if (!section) return;
    const data=new DataView(section);
    assert.equal(data.getUint8(0),1);
    return Uint32Array.from({length:(data.byteLength-1)/4},(_,i)=>data.getUint32(i*4+1,true));
  }
  const good=input("488903 488b03"),bad=input("488903 488b0a");
  assert.equal(words(base({...bad,tier:"tier1"}).module),undefined);
  const advice=words(base({...bad,tier:"tier1",advice:true}).module);
  assert.deepEqual([...advice],[3<<12|2<<20|4<<24|1<<28]);
  const run=(source,notes)=>promote({...source,tier:"tier2",advice:notes});
  const skip=run(bad,advice);
  assert.equal(skip.metrics.advisedBlocks,1);
  assert.equal(skip.metrics.avoidedMixed,1);
  assert.equal(skip.metrics.mixedAddress,0);
  const again=run(bad);
  assert.equal(again.metrics.advisedBlocks,0);
  assert.equal(again.metrics.mixedAddress,1);
  assert.deepEqual(skip.wasm,again.wasm);
  const success=words(base({...good,tier:"tier1",advice:true}).module);
  assert.equal((success[0]>>>24)&15,1);
  // A passing summary from another page never authorizes a bad merge.
  assert.equal(run(bad,success).metrics.mixedAddress,1);
  assert.equal(run(good,success).metrics.mixedBlocks,1);
  // A parked CPU can retain the proof outcome without any visit
  // counts. Rebuild the proof and refuse an unrelated address.
  assert.equal(run({...good,weights:undefined},success).metrics.mixedBlocks,1);
  assert.equal(run({...bad,weights:undefined},success).metrics.mixedAddress,1);
  assert.equal(run({...good,weights:undefined}).metrics.mixedCold,1);
  for(const invalid of [advice[0]+1,advice[0]+4096,advice[0]|15<<24]) {
    const m=run(bad,Uint32Array.of(invalid)).metrics;
    assert.equal(m.advisedBlocks,0);
    assert.equal(m.mixedAddress,1);
  }
  const failed=run(good,Uint32Array.of(success[0]|0x80000000)).metrics;
  assert.equal(failed.failedGuards,1);
  assert.equal(failed.avoidedMixed,1);
  assert.equal(failed.mixedBlocks,0);
  const loop={...good,bytes:snippet("488b1b 4883c308 ffc9 75f5 cc").bytes,
    weights:BigUint64Array.of((128n<<12n)|(4n<<26n)|(64n<<35n)|(64n<<49n))};
  const refused=words(base({...loop,tier:"tier1",advice:true}).module);
  assert.ok(refused[0] & 1<<30);
  assert.equal(run(loop,refused).metrics.avoidedArrays,1);
  assert.equal(run(loop).metrics.skippedArrays,1);
});

test("mixed access proofs and specific failures follow the original block across tiers", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  const reasons=["mixedBlocks","mixedPolicy","mixedCold","mixedShape","mixedBarrier",
    "mixedAddress","mixedExtent","mixedAccess","mixedOverlap","mixedEffect"];
  function build(body,tier,visits=64n) {
    const size=BigInt(body.split(" ").length+1);
    return optimize({tier,bytes:snippet(body+" eb00 cc").bytes,entries:[0],hints:Uint32Array.of(0),
      weights:BigUint64Array.of((visits<<12n)|(size<<26n)),inputHash:45,
      shared:2,longMode:true,maximum:2n,measure:true});
  }
  for(const [body,reason] of [
    ["488903 488b03","mixedBlocks"],
    ["8903 488b03","mixedOverlap"],
    ["488903 488b0a","mixedAddress"],
    ["488903 f048ff03 488b03","mixedBarrier"],
    ["488903 488b83ff0f0000","mixedExtent"],
    ["488903","mixedShape"],
    ["488903 488b03","mixedBlocks"],
  ]) {
    const first=build(body,"tier1").metrics;
    const cold=build(body,"tier2",2n).metrics;
    const hot=build(body,"tier2").metrics;
    assert.equal(cold.mixedCold,1);
    assert.equal(cold.cachedMixed,0);
    assert.equal(first.cachedMixed,0);
    assert.equal(hot.cachedMixed,1);
    for(const m of [first,hot]) {
      assert.equal(m[reason],1,body);
      assert.equal(reasons.reduce((n,r)=>n+m[r],0),1,body);
    }
  }
});

test("linked whole-block guards distinguish an exact budget from a short slice before a fault", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // Read, take either the back edge or the fallthrough, then store to
  // a read-only page. A spent slice must not try the next instruction.
  const input=snippet("8b03 eb00 01c2 ffc9 75f6 8913 ebf2");
  for(const tier of ["tier1","tier2"]) {
    const entries=[0,4,10];
    const {module}=optimize({tier,bytes:input.bytes,entries,hints:Uint32Array.from(entries),
      maximum:2n,longMode:true,shared:2});
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory), f=new BigUint64Array(memory.buffer,0,128);
    const env={memory,page:space.page};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const run=new WebAssembly.Instance(module,{env}).exports.f;
    space.map(input.dataBase,8192n,1);
    new Uint32Array(memory.buffer,8192)[0]=13;
    for(const laps of [1,17]) for(const extra of [0,1,2,3,4,5,6,7]) {
      f.fill(0n);
      f[PC]=input.start;
      f[1]=BigInt(laps);
      f[3]=input.dataBase;
      f[LOCK]=1024n;
      const prior=5*(laps-1), whole=extra<2?0:extra<5?2:5;
      assert.equal(run(0n,input.start,0n,0n,BigInt(prior+extra)),BigInt(prior+whole));
      assert.equal(f[PC],input.start+BigInt(whole*2));
      assert.equal(f[2],BigInt(13*(laps-1+Number(whole===5))));
      assert.equal(f[STOP],extra===7?8n:extra===whole?0n:24n);
      assert.equal(f[FAULT],extra===7?input.dataBase:0n);
    }
  }
});

test("integer paths keep side exits, intermediate budgets and externally entered tails exact", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  const locks={lock:1024n,versionedLocks:true};
  const cases=[
    ["01c8 eb00 ffc9 75f8 cc",0,0], // ADD EAX,ECX then the count-down block.
    ["ffca 7406 01d0 ffc9 75f6 cc",1,0], // The preferred path changes after several trips.
    ["ffc0 ffe3 01c2 ffc9 75f6 cc",1,(1<<24)|(2<<12)|4], // A guarded JMP RBX.
  ];
  for(const [body,guard,hint] of cases) for(const tier of ["tier1","tier2"]) {
    const input=snippet(body);
    const compile=bytes=>optimize({tier,bytes,entries:[0,4],hints:Uint32Array.of(0,4,hint),
      weights:BigUint64Array.of((64n<<12n)|(2n<<26n)|(64n<<49n)),
      shared:2,longMode:true,maximum:2n,measure:true});
    const result=compile(input.bytes),m=result.metrics;
    const expected=!guard || tier==="tier2";
    assert.equal(m.integerPaths,Number(expected),body+" "+tier);
    assert.equal(m.pathBlocks,expected?2:0);
    assert.equal(m.pathLoops,Number(expected));
    assert.equal(m.pathGuards,expected?guard:0);
    const pages={observe(_code,_mode,_maximum,receive) {
      receive(result);
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...locks,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...locks,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for(const from of [0,4]) for(const branch of [1,2,12,49]) {
      for(const n of [1,2,3,4,5,6,7,8,9,16,17,29,48,49,128,513]) {
        for(const {cpu} of [ref,jit]) {
          cpu.frame.set(initial);
          cpu.frame[PC]=input.start+BigInt(from);
          cpu.frame[0]=0x87654321fffffffen;
          cpu.frame[1]=48n;
          cpu.frame[2]=BigInt(branch);
          cpu.frame[3]=input.start+(branch%2?4n:10n);
          writeFlags(cpu.frame,0x8d7n);
        }
        const label=[tier,body,from,branch,n].join("/");
        assert.equal(jit.run(BigInt(n)),ref.run(BigInt(n)),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      }
    }
    assert(jit.cpu.counters().retired>0n);
    assert.equal(compile(snippet("8b03 eb00 ffc9 75f8 cc").bytes).metrics.integerPaths,0);
    assert.equal(compile(snippet("8903 eb00 ffc9 75f8 cc").bytes).metrics.integerPaths,0);
  }
});

test("a biased two-target register jump keeps its rarer destination and an unknown exit", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // INC EAX / JMP RBX, either ADD or SUB EDX,EAX, then DEC ECX / JNZ head.
  const input=snippet("ffc0 ffe3 01c2 ffc9 75f6 cc 29c2 ffc9 75ef cc cc");
  const edge=1<<24 | 2<<12;
  const common={tier:"tier2",bytes:input.bytes,entries:[0,4,11],
    shared:2,longMode:true,maximum:2n,measure:true};
  const locks={lock:1024n,versionedLocks:true};
  for(const [first,second] of [[4,11],[11,4]]) for(const hits of [49n,32n]) {
    const result=optimize({...common,hints:Uint32Array.of(0,4,11,edge|second,edge|first),
      weights:BigUint64Array.of((64n<<12n)|(2n<<26n)|(hits<<35n)|(64n<<49n))});
    assert.equal(result.metrics.sampledIndirect,1);
    assert.equal(result.metrics.twoDestinations,1);
    assert.equal(result.metrics.pathGuards,hits===49n?1:0);
    const pages={observe(_code,_mode,_max,offer) {offer(result);return {close(){},publish(){}};}};
    const jit=paged(mod,input,{...locks,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...locks,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for(const target of [first,second,17,18,0x800000000000,first]) for(const n of [1n,2n,3n,5n,6n,57n,201n]) {
      for(const {cpu} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[1]=30n;
        cpu.frame[3]=input.start+BigInt(target);
      }
      const label=[first,second,hits,target,n].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
    }
  }
});

test("sparse register writes leave other JIT arms, short slices and faulting loads untouched", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const longMode of [false,true]) for (const tier of ["tier1","tier2"]) {
    const input=snippet("cc");
    if (!longMode) {
      input.start=input.entry=0x40001000n;
      input.dataBase=0x20000000n;
      input.sp=input.dataBase+4088n;
    }
    // LEA, XCHG, SETC, MOVDQA, NOT and a faulting MOV. No public
    // label except the selected one may change its destination.
    const bodies=["8d4001","87ca","0f92c1","660f6fd0","f7d6","8b2f","fec0","8d7f04"];
    const entries=bodies.map((_,i)=>i*16);
    input.bytes=Buffer.alloc(4096,0xcc);
    bodies.forEach((hex,i)=>input.bytes.set(Buffer.from(hex+"ffe3","hex"),entries[i]));
    const compile=(visits,size)=>optimize({tier,bytes:input.bytes,longMode,entries,
      hints:Uint32Array.from(entries),measure:true,maximum:2n,shared:2,
      weights:BigUint64Array.from(entries, pc=>BigInt(pc)|(pc===0?4096n:visits)<<12n|(pc===0?2n:size)<<26n)});
    const result=compile(12n,2n);
    assert(result.metrics.frameOutputs<8);
    // ECX is written twice on cold arms. A stale block size must
    // keep both the common input and the store needed on short exits.
    const hot=compile(4096n,2n).metrics, stale=compile(12n,1n).metrics;
    assert.equal(stale.frameInputs,hot.frameInputs);
    assert.equal(stale.frameOutputs,hot.frameOutputs);

    assert(result.metrics.frameInputs<hot.frameInputs);
    assert(result.metrics.frameOutputs<hot.frameOutputs);
    const setup={longMode,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...setup,tier:0,reference:true});
    const pages={observe(_code,_mode,_max,offer) {offer(result);return {close(){},publish(){}};}};
    const jit=paged(mod,input,{...setup,tier:1,warmup:4,trace:true,deopt:true,pages});
    const initial=ref.cpu.frame.slice();
    for (const pc of entries) for (const target of [16,32,80,2048]) for (const budget of [1n,2n,3n,12n]) {
      const frame=jit.cpu.frame;
      frame.set(initial);
      frame[PC]=input.entry+BigInt(pc);
      frame[0]=0xffffffffffffffffn;
      frame[1]=0x10001234n;
      frame[2]=0x3100n;
      frame[3]=input.entry+BigInt(target);
      frame[5]=0x55555555n;
      frame[6]=0x66666666n;
      frame[7]=0n;
      frame[26]=0x11223344ffeeddccn;
      frame[27]=0x123456789abcdef0n;
      frame[30]=4n;
      frame[31]=7n;
      writeFlags(frame,0xad7n);
      ref.cpu.frame.set(frame);
      assert.equal(jit.run(budget),ref.run(budget));
      assert.deepEqual(frame,ref.cpu.frame);
    }
    const {retired,tier2Retired}=jit.cpu.counters();
    assert(retired>0n);
    assert.equal(tier2Retired>0n,tier==="tier2");
  }
});

test("linked labels follow the final layout once, then indirect jumps use the live PC", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const locks={lock:1024n,versionedLocks:true};
  for (const longMode of [true,false]) for (const tier of ["tier1","tier2"]) for (const cycle of [false,true]) {
    const input=snippet("cc");
    if (!longMode) {
      input.start=input.entry=0xffffe000n;
      input.dataBase=input.sp=0x81000n;
    }
    input.bytes=Buffer.alloc(4096,0xcc);
    const entries=[0,16,32,48,64,80,96,112];
    for (const [i,pc] of entries.entries()) {
      // Add a different constant at every root and finally jump to RBX.
      // A loop through two roots also exercises the backedge table.
      const tail=cycle && i===0 ? [0xeb,11] : cycle && i===1 ? [0xff,0xc9,0x75,0xe9] : [];
      input.bytes.set([0x83,0xc0,i+1,...tail,0xff,0xe3],pc);
    }
    const roots=[0,96,16,32,112,80,48,64];
    const result=optimize({tier,bytes:input.bytes,entries:roots,hints:Uint32Array.from(roots),
      longMode,measure:true,maximum:2n,shared:2});
    const m=result.metrics;
    if (cycle) assert(m.indexedLabels>=entries.length);
    else assert.equal(m.indexedLabels,0);
    assert.equal(cycle ? m.backwardDispatch : m.directDispatch,1);
    const contract=new DataView(WebAssembly.Module.customSections(result.module,"pulmu:layout")[0]);
    assert.equal(contract.byteLength,4+4*m.indexedLabels);
    const pages={observe(_code,_mode,_max,offer) {
      offer(result);
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...locks,longMode,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...locks,longMode,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for (const pc of entries) for (const target of [16,48,96,112,260]) for (const budget of [1n,2n,3n,9n,62n]) {
      for (const {cpu} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[PC]=input.entry+BigInt(pc);
        cpu.frame[1]=4n;
        cpu.frame[3]=input.entry+BigInt(target);
      }
      const at=[longMode,tier,cycle,pc,target,budget].join("/");
      assert.equal(jit.run(budget),ref.run(budget),at);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,at);
    }
    assert(jit.cpu.counters().retired>0n);
    if(!cycle) {
      assert(!WebAssembly.Module.exports(result.module).some(e=>e.name==="j"));
      continue;
    }
    const labels=new Map();
    for(let i=0;i<m.indexedLabels;i++) labels.set(contract.getInt32(4+4*i,true),BigInt(i+1));
    for(const pc of entries) assert(labels.has(pc));
    const env={memory:jit.space.memory,page:jit.space.page};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const {f,j}=new WebAssembly.Instance(result.module,{env}).exports;
    for(const pc of entries.slice(2)) for(const [run,arg] of [
      [f,labels.get(0)],[j,0n],[j,labels.get(pc)],[j,65535n],
    ]) {
      const frame=jit.cpu.frame;
      frame.set(initial);
      frame[PC]=input.entry+BigInt(pc);
      frame[3]=input.entry+6000n;
      assert.equal(run(0n,input.entry,0n,arg,80n),2n);
      assert.equal(frame[0],BigInt(1+pc/16));
      assert.equal(frame[PC],frame[3]);
    }
  }
});

test("direct label dispatch validates interior PCs, both layouts and unobserved jumps", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // TEST R8D / JNE right / INC EAX / JMP join / DEC EAX / INC ECX / JMP RBX.
  const input=snippet("4585c0 7504 ffc0 eb02 ffc8 ffc1 ffe3 cc");
  const locks={lock:1024n,versionedLocks:true};
  for(const tier of ["tier1","tier2"]) for(const taken of [0n,64n]) {
    const entries=[0,5,9,11];
    const word=(64n<<12n)|(2n<<26n)|(taken<<35n)|(64n<<49n);
    const result=optimize({tier,bytes:input.bytes,entries,hints:Uint32Array.from(entries),
      weights:BigUint64Array.of(word),shared:2,longMode:true,maximum:2n,measure:true});
    const m=result.metrics;
    assert.equal(m.directDispatch,1);
    assert.equal(m.backwardDispatch+m.guardedDispatch+m.generalDispatch,0);
    assert(m.frameInputs>=m.frameOutputs && m.frameOutputs>=3);
    const pages={observe(_code,_mode,_max,offer) {offer(result);return {close(){},publish(){}};}};
    const jit=paged(mod,input,{...locks,tier:1,warmup:4,trace:true,deopt:true,pages});
    const ref=paged(mod,input,{...locks,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for(const from of entries) for(const dst of [0,5,9,11,13,15,4096])
      for(const n of [1,2,3,4,5,6,7,19,41]) for(const arm of [0n,1n]) {
        for(const {cpu} of [ref,jit]) {
          cpu.frame.set(initial);
          cpu.frame[PC]=input.start+BigInt(from);
          cpu.frame[3]=input.start+BigInt(dst);
          cpu.frame[8]=arm;
        }
        const label=[tier,taken,from,dst,n,arm].join("/");
        assert.equal(jit.run(BigInt(n)),ref.run(BigInt(n)),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("sustained count-down loops unroll only pure prefixes and preserve partial trips", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const options={versionedLocks:true,lock:1024n};
  for (const [body,skip] of [
    ["31d0 c1c005 ffc9"], ["4811d0 4831da 48ffc9"], ["480fafc2 4811d8 48ffc9"],
    ["01c0 01c2 ffc9"], ["488d440b03 01c2 83e901"], ["0fc8 48ffc9"],
    ["4801c8 ffc9"], ["0f94c0 00d4 4883c1ff"],
    ["01d0 ffc9","inductions"], ["31c9 01c2 ffc9","changedCounters"],
    ["8b03 31d0 ffc9","effectLoops"], ["8903 31d0 ffc9","restrictedLoops"],
    ["31d0 ".repeat(11)+"ffc9","largeLoops"],
  ]) {
    const input=snippet(body+"7500 cc"), per=BigInt(body.split(" ").length+1);
    input.bytes[input.bytes.length-2]=1-input.bytes.length;
    const make=(tier,taken)=>optimize({tier,bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),
      weights:BigUint64Array.of((192n<<12n)|(per<<26n)|(taken<<35n)|(64n<<49n)),
      shared:2,longMode:true,maximum:2n,measure:true});
    assert.equal(make("tier1",62n).metrics.unrolledLoops,0);
    if (skip) {
      const metrics=make("tier2",62n).metrics;
      assert.equal(metrics.unrolledLoops,0,body);
      assert.equal(metrics[skip],1,body+" "+skip);
      continue;
    }
    assert.equal(make("tier2",48n).metrics.shortLoops,1,body);
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    const initial=ref.cpu.frame.slice();
    for (const [taken,factor] of [[56n,2],[62n,4]]) {
      const result=make("tier2",taken);
      assert.equal(result.metrics.unrolledLoops,1,body);
      assert.equal(result.metrics.unrolledTrips,factor,body);
      assert(result.metrics.unrolledDeadWrites>0);
      const pages={observe(_code,_mode,_max,offer) {
        offer(result);
        return {close(){},publish(){}};
      }};
      const jit=paged(mod,input,{...options,tier:1,deopt:true,warmup:4,trace:true,follow:"observed",pages});
      const group=BigInt(factor+1)*per;
      for (const counter of [0n,1n,2n,4n,5n,9n,17n,0x123400000003n,0xffffffffffffffffn]) {
        for (const budget of [per-1n,group-1n,group,group+1n,2n*group-1n,17n*per,103n*per+1n]) {
          for (const {cpu} of [ref,jit]) {
            cpu.frame.set(initial);
            cpu.frame[0]=0x80000000ffffffffn;
            cpu.frame[1]=counter;
            cpu.frame[2]=0xffffffff00000003n;
            cpu.frame[3]=input.dataBase;
            writeFlags(cpu.frame,budget%2n?0xad7n:0x202n);
          }
          const label=[body,factor,counter,budget].join("/");
          assert.equal(jit.run(budget),ref.run(budget),label);
          assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        }
      }
      assert(jit.cpu.counters().tier2Retired>0n);
    }
  }
});

test("prepared induction prefixes contribute actual backedges to the worker trip estimate", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const [counter,iterations,sustained] of [[65536n,1,true],[4n,50,false]]) {
    // add eax,edx / dec ecx / jnz header
    const input=snippet("01d0 ffc9 75fa cc"), jobs=[];
    const baseline=Object.assign(request=>{jobs.push(request);return {cancel(){}};},{offload:true});
    const args={versionedLocks:true,lock:1024n};
    const jit=paged(mod,input,{...args,baseline,tier:1,trace:true,warmup:192,follow:"observed",deopt:true});
    const ref=paged(mod,input,{...args,tier:0,reference:true});
    for(let i=0;i<iterations;i++) {
      for (const {cpu} of [ref,jit]) {
        cpu.frame[PC]=input.entry;
        cpu.frame[1]=counter;
        cpu.frame[2]=7n;
      }
      const n=counter===4n?12n:601n;
      assert.equal(jit.run(n),ref.run(n));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    }
    assert.equal(jobs.length,1);
    const samples=Number(jobs[0].weights[0]>>49n);
    assert(samples>180 && samples<=192);
    for(const tier of ["tier1","tier2"]) {
      const m=optimize({...jobs[0],measure:true,tier}).metrics;
      assert.equal(m.sampledLoops,1);
      assert.equal(m.sustainedLoops,Number(sustained));
      if (sustained) assert.equal(m.sampledTrips,samples);
      else assert(m.sampledTrips>=3 && m.sampledTrips<=4);
    }
  }
});

test("worker layout follows prepared branch counts and keeps both arms executable", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // TEST R8D / JNE right / INC EAX / JMP join / DEC EAX / DEC ECX / JNZ test.
  const input=snippet("4585c0 7504 ffc0 eb02 ffc8 ffc9 75f1 cc");
  const locks={lock:1024n,versionedLocks:true};
  const common={bytes:input.bytes,entries:[0],hints:Uint32Array.of(0,5,9,11),inputHash:23,
    shared:2,longMode:true,maximum:2n,measure:true};
  const packed=(taken,n=64n,size=2n)=>(64n<<12n)|(size<<26n)|(1n<<34n)|(taken<<35n)|(n<<49n);
  for(const tier of ["tier1","tier2"]) {
    const make=word=>optimize({...common,tier,weights:BigUint64Array.of(word)});
    const left=make(packed(0n)),right=make(packed(64n));
    for(const result of [left,right]) {
      const m=result.metrics;
      assert.equal(m.weightedBlocks,1);
      assert.equal(m.slowBlocks,1);
      assert.equal(m.weightedInstructions,128);
      assert.equal(m.sampledBranches,1);
      assert.equal(m.preferredPaths,1);
      assert.equal(m.directDispatch,0);
      assert.equal(m.backwardDispatch+m.guardedDispatch,1);
      const pages={observe(_code,_mode,_maximum,receive) {
        receive(result);
        return {close(){},publish(){}};
      }};
      const jit=paged(mod,input,{...locks,tier:1,warmup:4,trace:true,deopt:true,pages});
      const ref=paged(mod,input,{...locks,tier:0,reference:true});
      const initial=ref.cpu.frame.slice();
      for(const arm of [0n,1n]) for(const n of [1n,2n,3n,4n,5n,6n,111n,1024n]) {
        for(const {cpu} of [ref,jit]) {
          cpu.frame.set(initial);
          cpu.frame[1]=64n;
          cpu.frame[8]=arm;
        }
        assert.equal(jit.run(n),ref.run(n));
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      }
      assert(jit.cpu.counters().retired>0n);
    }
    assert.notDeepEqual(left.wasm,right.wasm);
    for(const word of [packed(32n),packed(7n,7n),packed(65n),packed(0n,64n,1n),1n<<63n])
      assert.equal(make(word).metrics.preferredPaths??0,0);
    const unweighted=optimize({...common,tier});
    assert(unweighted.metrics.cachedInputs);
    assert.equal(unweighted.metrics.weightedBlocks??0,0);
  }
});

test("a promoted worker keeps observed indirect paths after transfer and parking", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const park of [false,true]) {
    const input=snippet("ffe3 cc cc ffc0 ffe2");
    const jobs=[],baselineJobs=[];
    const registry=createPulmuPageRegistry({
      notify:(client,message)=>client.receive(structuredClone(message)),
      compile(message,finish) { jobs.push({message,finish}); },
    });
    const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,structuredClone(msg)));
    const baseline=Object.assign((request,finish)=>{
      const copy=structuredClone(request,{transfer:[request.hints.buffer]});
      baselineJobs.push({copy,finish});
    },{offload:true});
    const options={tier:1,warmup:6,follow:"observed",deopt:true,lock:1024n,versionedLocks:true};
    const vm=paged(mod,input,{...options,pages,baseline,promoteAfter:30,trace:true});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    function run(n,target=4n) {
      for (const {cpu} of [vm,ref]) {
        cpu.frame[3]=input.start+target;
        cpu.frame[2]=input.start;
      }
      assert.equal(vm.run(n),ref.run(n));
      assert.deepEqual(vm.cpu.frame,ref.cpu.frame);
    }
    run(300n);
    assert.equal(baselineJobs.length,1);
    const {copy,finish}=baselineJobs[0];
    finish(optimize(copy));
    if (park) vm.cpu.park();
    run(300n);
    assert.equal(jobs.length,1);
    const job=jobs[0], request=job.message;
    assert.deepEqual(request.entries,[0]);
    assert(request.hints.includes(4));
    assert(request.hints.includes(0x1000004));
    assert(request.hints.includes(0x1000000 | (6<<12)));
    assert(copy.weights instanceof BigUint64Array && copy.weights.length>0);
    assert.equal((copy.weights[0]>>12n)&16383n,6n);
    // The indirect target distribution comes from Tier 0. Tier 1
    // contributes its completed visits, even after interpreter parking.
    assert.equal(request.weights.length,copy.weights.length);
    for (const [i,word] of request.weights.entries()) {
      assert.equal(word&~(16383n<<12n),copy.weights[i]&~(16383n<<12n));
      assert((word>>12n&16383n)>(copy.weights[i]>>12n&16383n));
    }
    const result=optimize(request);
    assert.equal(result.tier,2);
    assert.deepEqual(result.starts,[0,4]);
    job.finish(result);
    run(300n);
    assert(vm.cpu.counters().tier2Retired>=297n);
    run(60n,0n);
    run(3n,2n);
    assert.equal(vm.stop(),11);
  }
});

test("file-backed promotions replay local edge hints and ignore malformed profiles", async () => {
  const file=profileFixture(snippet("ffe3 cc cc ffc0 ffe2"));
  const bytes=pulmuExecutableWindow(file,pulmuExecutableSections(file),4096,4110);
  const owner={}, jobs=[];
  const compile=message=>{jobs.push(message);};
  const registry=createPulmuPageRegistry({compile});
  await registry.map(owner,{base:0x10000n,size:12288,handle:1},file,"dll",{list:async()=>[]});
  const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,msg,owner));
  const channel=pages.observe(bytes,true,2n,()=>{},2,0x11000n);
  const hints=Uint32Array.of(0,4,0x1000004,0x1006000);
  channel.promote(0,hints);
  const [{disk,key}]=jobs;
  const warm=createPulmuPageRegistry({compile});
  const invalid=["0/","0/1/2","0/4096","0/33554432","0/-1","0/0x40","4096/0"];
  await warm.prepare(file,"dll",{list:async()=>[...invalid.map(s=>[...disk.slice(0,3),s]),disk]});
  assert.equal(jobs.length,2);
  assert.equal(jobs[1].reason,"startup");
  assert.equal(jobs[1].key,key);
  assert.deepEqual(jobs[1].hints,hints);
  assert.deepEqual(jobs[1].disk,disk);
});

test("private choices replay positive and negative evidence by image, version, mapping and executable window",async()=>{
  const file=profileFixture(snippet("ffe3 cc cc ffc0 ffe2"));
  const page=(src,rva=4096)=>pulmuExecutableWindow(src,pulmuExecutableSections(src),rva,rva===4096?4110:4096);
  const code=page(file), next=page(file,8192);
  const key=bytes=>pulmuPageKey(bytes,true,2n,2).key;
  const items=new Map(), loads=[];
  const cache={
    profiles:async scope=>{ loads.push(scope);return structuredClone(items.get(scope)??[]); },
    learn:async rows=>{
      for(const [[scope,rva,id],record] of rows) {
        assert.equal(record.rva,rva);
        assert.equal(record.key,id);
        items.set(scope,[structuredClone(record)]);
      }
    },
    list:()=>assert.fail("a profile must not implicitly fetch code"),
  };
  async function start({src=file,version="one",app="game",image="dll",size=12288,base=0x140000000n,
      mode=true,shared=2,maximum=2n,bytes=page(src),enabled=true,store=cache}={}) {
    const owner={};
    const registry=createPulmuPageRegistry({version,autoPasses:enabled,
      notify:(client,message)=>client.receive(structuredClone(message))});
    await registry.prepare(Buffer.alloc(64),app,store);
    await registry.map(owner,{base,size,handle:7},src,image,store);
    const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,msg,owner),enabled?"auto":"paths");
    const channel=client.observe(bytes,mode,maximum,()=>assert.fail("private hint installed code"),shared,base+4096n);
    return {channel,registry,owner};
  }
  const cold=await start();
  assert(!cold.channel.prior());
  cold.channel.publish({starts:[0],tier:1});
  const plan={pc:0,peer:4096,shape:41,budget:"path",applied:"path",facts:3,bias:15,
    visits:100000,pages:[[0,key(code)],[4096,key(next)]],reason:"trial",before:12,after:6,
    setupMs:0.25,workerMs:2,recoveryMs:0,work:500000,netMs:999,unknown:new Uint8Array(99)};
  cold.channel.report(plan);
  cold.channel.report({...plan,pc:4,reason:"guard",before:0,after:0,work:0,recoveryMs:1});
  cold.channel.close();
  await cold.registry.flush();
  const scope="passes/1/game@dll";
  const [record]=items.get(scope);
  assert.equal(record.rva,4096);
  assert.equal(record.rows.length,2);
  assert.deepEqual(record.rows.map(r=>[r.pc,r.peer,r.netMs,r.wins,r.losses]),
    [[0,8192,2.75,1,0],[4,8192,-1.25,0,1]]);
  assert(!("unknown" in record.rows[0]));
  assert.deepEqual(record.rows[0].pages,[[4096,key(code)],[8192,key(next)]]);
  const warm=await start({base:0x13000n});
  assert.equal(warm.channel.promote,undefined);
  const loaded=warm.channel.prior();
  assert.deepEqual(loaded[0].pages,plan.pages);
  assert.equal(loaded[0].peer,plan.peer);
  assert.equal(loaded[1].reason,"guard");
  const patch=Buffer.from(file);
  patch[512+4096+100]^=1;
  assert.deepEqual(page(patch),code);
  const changed=code.slice();
  changed[12]^=1;
  for(const params of [{version:"two"},{app:"other"},{image:"other"},{src:patch},{size:8192},
      {mode:false},{shared:true},{maximum:3n},{bytes:changed},{store:{profiles:()=>Promise.reject(Error())}}])
    assert(!(await start(params)).channel.prior());
  const count=loads.length;
  const disabled=await start({enabled:false});
  assert.equal(disabled.channel.prior,undefined);
  assert.equal(disabled.channel.report,undefined);
  assert.equal(loads.length,count);
  // Only a PE32 open return can produce a whole-function receipt.
  const observed=await start({mode:false});
  const small=bytes=>pulmuPageKey(bytes,false,2n,2).key;
  const leaf={...plan,budget:"extended",applied:"function",facts:51,
    pages:[[0,small(code)],[4096,small(next)]]};
  observed.channel.publish({starts:[0],tier:1});
  observed.channel.report(leaf);
  observed.channel.report({...leaf,pc:4,facts:leaf.facts|4});
  observed.channel.report({...leaf,pc:8,facts:leaf.facts&~16});
  observed.channel.report({...leaf,pc:12,budget:"bounded"});
  const standalone={...leaf,pc:16,peer:16,budget:"function",pages:leaf.pages.slice(0,1)};
  observed.channel.report(standalone);
  observed.channel.report({...standalone,pc:20});
  observed.channel.report({...standalone,pc:24,peer:24,facts:59});
  observed.channel.report({...standalone,pc:28,peer:28,pages:leaf.pages});
  observed.channel.close();
  await observed.registry.flush();
  const cached=(await start({mode:false})).channel.prior();
  assert.deepEqual(cached.map(r=>[r.pc,r.budget,r.applied,r.facts]).sort((a,b)=>a[0]-b[0]),
    [[0,"extended","function",51],[16,"function","function",51]]);
  // A stale or malformed page is a miss, not a vote or a job.
  for(const bad of [{at:0},{after:Infinity},{work:1},{bias:18},{visits:1},{shape:-1},{reason:"wrong"},
      {budget:"loop"},{budget:"extended",applied:"function",facts:51},{peer:12288},{pages:[[0,null]]},{pages:[[4096,key(code)],[4096,key(code)]]}]) {
    items.set(scope,[{...record,rows:[{...record.rows[0],...bad}]}]);
    assert(!(await start()).channel.prior());
  }
  items.set(scope,[record]);
  // Results may arrive after the CPU has subscribed. An unrelated
  // mapping with identical code must receive nothing in that case.
  let resolve;
  const blocked=new Promise(done=>{ resolve=done; });
  const registry=createPulmuPageRegistry({version:"one",autoPasses:true,
    notify:(client,msg)=>client.receive(structuredClone(msg))});
  await registry.prepare(Buffer.alloc(64),"game",cache);
  const owner={},base=0x30000n;
  const ready=registry.map(owner,{base,size:12288,handle:9},file,"dll",{...cache,profiles:()=>blocked});
  function open(who) {
    const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,msg,who),"auto");
    const channel=client.observe(code,true,2n,()=>{},2,base+4096n);
    channel.publish({tier:1,starts:[0]});
    assert(!channel.prior());
    return channel;
  }
  const matched=open(owner), absent=open({});
  resolve([record]);
  await ready;
  assert.deepEqual(matched.prior(),loaded);
  assert(!absent.prior());
  matched.close();
  assert(!matched.prior());
  const fresh=await start();
  fresh.channel.report({...plan,reason:"slower",after:20});
  fresh.channel.report({...plan,pc:4,bias:3});
  fresh.channel.report({...plan,peer:999999});
  await fresh.registry.flush();
  const nextRun=await start();
  assert.deepEqual(nextRun.channel.prior().map(r=>[r.pc,r.bias,r.reason,r.wins,r.losses]),
    [[0,15,"slower",1,1],[4,3,"trial",1,0]]);
  nextRun.registry.unmap(nextRun.owner,7);
  nextRun.channel.report(plan);
  await nextRun.registry.flush();
  assert.equal((await start()).channel.prior()[0].reason,"slower");
  // A changed branch distribution starts a new history at the same
  // nomination. A truncated dependency cannot supply a new vote.
  const learned=await start();
  learned.channel.report({...plan,bias:2});
  await learned.registry.flush();
  const changedBias=(await start()).channel.prior().find(r=>r.pc===0);
  assert.deepEqual([changedBias.bias,changedBias.wins,changedBias.losses],[2,1,0]);
  const short=await start({size:8192});
  short.channel.report({...plan,peer:0,pages:[[0,key(code)]]});
  await short.registry.flush();
  assert.equal((await start()).channel.prior().find(r=>r.pc===0).bias,2);
});

test("startup baselines reuse file-relative observations and cool only the regressing version", async () => {
  const file=profileFixture(snippet("ffe3 cc cc ffc0 ffe2"));
  const bytes=pulmuExecutableWindow(file,pulmuExecutableSections(file),4096,4110);
  const key=pulmuPageKey(bytes,true,2n,2).key;
  const owner={}, history=new Map(), jobs=[];
  const cache={
    list:async()=>[],
    profiles:async scope=>history.has(scope)?[structuredClone(history.get(scope))]:[],
    async learn(rows) { for (const [[scope],record] of rows) history.set(scope,structuredClone(record)); },
  };
  async function start(version,scope="app",disk=[]) {
    const registry=createPulmuPageRegistry({version,
      notify:(client,message)=>client.receive(structuredClone(message)),
      compile(message,finish){ jobs.push({message,finish}); },
    });
    await registry.prepare(Buffer.alloc(64),scope,cache);
    await registry.map(owner,{base:0x10000n,size:12288,handle:1},file,"dll",{...cache,list:async()=>disk});
    const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,msg,owner));
    const offers=[];
    const channel=client.observe(bytes,true,2n,x=>offers.push(x),2,0x11000n);
    return {registry,client,channel,offers};
  }
  const cold=await start("one");
  const profile=BigUint64Array.of(300n<<12n|1n<<26n|350n<<35n|400n<<49n,
    4n|101n<<12n|2n<<26n|80n<<35n|100n<<49n);
  cold.channel.publish({tier:1,root:0,starts:[0,4],work:32000,compileMs:1.5,
    indirect:Uint32Array.of(0x1000004,0x1006000),sites:Uint32Array.of(0,4<<12|6),weights:profile});
  cold.channel.feedback({pc:0,peer:4});
  cold.channel.feedback({pc:0,reason:"slower",before:2.1,after:4.2});
  cold.channel.close();
  await cold.registry.flush();
  const record=history.get("app@dll");
  assert.equal(record.roots.length,1);
  const {failedAt,...root}=record.roots[0];
  assert(Number.isFinite(failedAt));
  assert.deepEqual(root,{pc:0,work:32000,ms:1.5,failure:"slower",before:2.1,after:4.2});
  assert.deepEqual(record.groups,[4]);
  assert.deepEqual(record.weights,[[0,300,1,0,224,256,0,4],[4,101,2,0,80,100,6,0]]);
  assert.equal(record.rva,4096);
  assert.equal(record.key,key);
  assert.equal(JSON.stringify(record).includes("bytes"),false);
  await start("one","other");
  assert.equal(jobs.length,0);
  const disk=[["dll",4096,key,"0/0,4"]];
  const warm=await start("one","app",disk);
  assert.equal(jobs.length,1);
  const {message,finish}=jobs.shift();
  assert.equal(message.reason,"startup");
  assert.equal(message.tier,"tier1");
  assert.equal(message.disk[3],"tier1");
  assert.deepEqual(message.entries,[0,4]);
  assert.deepEqual(message.hints,Uint32Array.of(0,4,0x1000004,0x1006000));
  // The regressing PC retains its work estimate and drops its bias.
  assert.deepEqual(message.weights,BigUint64Array.of(300n<<12n|1n<<26n,profile[1]));
  finish(createPulmuOptimizer(modules[1][1])(message));
  assert.equal(warm.offers.length,1);
  assert.equal(warm.offers[0].tier,1);
  warm.channel.promote(0);
  assert.equal(jobs.length,0);
  warm.channel.promote(4);
  jobs.shift().finish({module:modules[1][1],starts:[0,4],deopt:true});
  assert.deepEqual(warm.offers.at(-1).starts,[4]);
  await start("two","app",disk);
  assert.equal(jobs.shift().message.tier,"tier2");
  record.roots[0].failedAt-=8*86400000;
  await start("one","app",disk);
  assert.equal(jobs.shift().message.tier,"tier2");
  file[512+4109]^=1;
  await start("one");
  assert.equal(jobs.length,0,"a changed fetch suffix invalidates the old observations");
});

test("speculative baseline replay filters malformed, cold and duplicate pages within a fixed budget", async ()=>{
  const file=profileFixture(snippet("ffc0 ebfc"));
  const bytes=pulmuExecutableWindow(file,pulmuExecutableSections(file),4096,4110);
  const jobs=[];
  const registry=createPulmuPageRegistry({startupBaselines:3,compile(message,finish){jobs.push({message,finish});}});
  const item=(n,work)=>({rva:4096,key:pulmuPageKey(bytes,true,BigInt(n),2).key,starts:[],edges:[],groups:[],
    roots:[{pc:0,work,ms:0},{pc:-1,work:1e6},{pc:4096,work:1e6}]});
  await registry.prepare(file,"image",{list:async()=>[],profiles:async()=>[
    null,{},item(9,1),item(1,1024),item(2,4096),item(2,4096),item(3,6000),item(4,10000),
    {...item(5,90000),edges:new Array(65).fill(0)},
  ]});
  assert.deepEqual(jobs.map(j=>j.message.maximum),[4n,3n]);
  jobs[1].finish({});
  jobs[0].finish({});
  assert.deepEqual(jobs.map(j=>j.message.maximum),[4n,3n,2n]);
  assert.deepEqual(jobs[2].message.entries,[0]);
  jobs[2].finish({});
  assert.equal(jobs.length,3);
});

test("background promotion rebinds linked loops at the next slice and keeps the live CPU", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod), jobs=[];
  const registry=createPulmuPageRegistry({
    notify:(client,message)=>client.receive(structuredClone(message)),
    compile(message,finish) {
      const job={message,finish};
      jobs.push(job);
      return {cancel() { job.cancelled=true; }};
    },
  });
  function thread(delta) {
    const input=snippet("48ffc0 ebfb");
    input.start=input.entry+=delta;
    const tiers=[];
    const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,structuredClone(msg)));
    const state=paged(mod,input,{pages,lock:1024n,tier:1,warmup:1,promoteAfter:32,trace:true,
      onInstall:({tier})=>tiers.push(tier)});
    return {...state,input,tiers,pages};
  }
  const a=thread(0n);
  assert.equal(a.run(20n),20n);
  assert.equal(jobs.length,0);
  assert.equal(a.run(30n),30n);
  assert.equal(jobs.length,1);
  const b=thread(0x12000n);
  assert.equal(b.run(100n),100n);
  assert.equal(jobs.length,1);
  assert.deepEqual(b.tiers,[1]);
  assert.deepEqual(jobs[0].message.entries,[0]);
  const result=optimize(jobs[0].message);
  assert.equal(result.tier,2);
  jobs[0].finish(result);
  assert.deepEqual(a.tiers,[1]);
  assert.equal(a.get(0),25n);
  assert.equal(a.run(101n),101n);
  assert.equal(a.get(0),76n);
  assert.equal(a.get(PC),a.input.start+3n);
  assert.deepEqual(a.tiers,[1,2]);
  const records=a.cpu.profile();
  assert.deepEqual(records.map(r=>r.tier),[1,2]);
  // Fifty complete iterations are optimized, then the live
  // interpreter retires the final INC at exactly the requested PC.
  assert.equal(records[1].retired,100n);
  assert.equal(records[1].longest,100n);
  assert.equal(records[1].pc,a.input.start);
  assert.equal(a.cpu.counters().retired,records[0].retired+100n);
  assert.equal(a.cpu.counters().tier2Retired,100n);
  assert.equal(b.run(20n),20n);
  assert.equal(b.get(0),60n);
  assert.equal(b.get(PC),b.input.start);
  assert.deepEqual(b.tiers,[1,2]);
  const c=thread(0x15000n);
  assert.equal(c.run(100n),100n);
  assert.deepEqual(c.tiers,[2]);
  assert.equal(jobs.length,1);
});

test("a retired mapping cancels speculative compilation and drops late replies", () => {
  const mod=modules[1][1], jobs=[], tiers=[];
  const registry=createPulmuPageRegistry({
    notify:(client,message)=>client.receive(structuredClone(message)),
    compile(message,finish) {
      const job={message,finish};
      jobs.push(job);
      return {cancel(){job.cancelled=true;}};
    },
  });
  const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,structuredClone(msg)));
  const input=snippet("48ffc0 ebfb");
  const {space,run,get}=paged(mod,input,{pages,lock:1024n,tier:1,warmup:1,promoteAfter:10,
    onInstall:({tier})=>tiers.push(tier)});
  assert.equal(run(50n),50n);
  assert.equal(jobs.length,1);
  space.map(0x400002000n,4096n,3);
  space.write(0x400002002n,Buffer.of(0xc1));
  assert.equal(run(50n),50n);
  assert.equal(jobs[0].cancelled,true);
  assert.equal(jobs.length,2);
  jobs[0].finish(createPulmuOptimizer(mod)(jobs[0].message));
  assert.equal(run(50n),50n);
  assert.deepEqual(tiers,[1,1]);
  assert.equal(get(0),25n);
  assert.equal(get(1),50n);
  registry.close(pages);
  assert.equal(jobs[1].cancelled,true);
});

test("A worker reuses translations when it leases a different CPU frame", () => {
  const mod=modules[1][1],input=snippet("48ffc0 ebfb");
  for (const tier of [0,1,2]) {
    let compiles=0;
    const {cpu}=paged(mod,input,{tier,lock:1024n,warmup:2,onCompile:()=>++compiles});
    const first=cpu.frame;
    assert.equal(cpu.run(30n),30n);
    assert.equal(first[0],15n);
    cpu.bindFrame(2048n);
    const second=cpu.frame;
    second[0]=17n;
    second[PC]=input.entry;
    assert.equal(second[LOCK],1024n);
    assert.equal(cpu.run(17n),17n);
    assert.equal(second[0],26n);
    assert.equal(second[PC],input.entry+3n);
    assert.equal(first[0],15n);
    cpu.bindFrame(0n);
    assert.equal(cpu.run(10n),10n);
    assert.equal(first[0],20n);
    assert.equal(second[0],26n);
    assert.equal(compiles,tier===0 ? 0 : 1);
    assert.throws(()=>cpu.bindFrame(104n),RangeError);
    assert.throws(()=>cpu.bindFrame(4096n),RangeError);
    assert.equal(cpu.frame[PC],input.entry);
  }
});

test("the Memory64 engine preserves every slot across frame changes without touching lock metadata", () => {
  const input=snippet("90 0f0b");
  const {cpu,data}=paged(modules[1][1],input,{tier:0,lock:1280n,lockMask:192n});
  for (const [index,offset] of [0n,2048n,0n].entries()) {
    cpu.bindFrame(offset);
    const f=cpu.frame;
    const sentinel=Number(offset)+f.byteLength;
    data.fill(0x83,sentinel,sentinel+16);
    for (let i=0;i<STOP;++i) f[i]=(BigInt(index*STOP+i+1)*0x9123456789abcdefn);
    f[PC]=input.start;
    const expected=f.slice();
    expected[STOP]=expected[FAULT]=0n;
    assert.equal(cpu.run(1n),1n);
    expected[PC]++;
    assert.deepEqual(f,expected);
    assert.equal(cpu.run(1n),0n);
    expected[STOP]=23n;
    expected[FAULT]=expected[PC];
    assert.deepEqual(f,expected);
    assert(data.subarray(sentinel,sentinel+16).every(b=>b===0x83));
  }
});

test("inlined SSE arithmetic preserves rounding, sticky flags, traps and upper lanes", () => {
  let seed=0x67f04c12;
  const next=()=>BigInt(seed=(Math.imul(seed,1664525)+1013904223)>>>0);
  const word=()=>next()<<32n|next();
  const mod=modules[1][1];
  for(const [prefix,fraction,inf] of [["f3",23n,0x7f800000n],["f2",52n,0x7ff0000000000000n],
      ["66",52n,0x7ff0000000000000n]]) {
    const min=1n<<fraction,one=(inf-min)/2n,sign=inf+min;
    const edges=[0n,sign,1n,min-1n,min,min+1n,one-1n,one,one+1n,one|sign,inf-1n,
      inf,sign|inf,inf+1n,sign|inf|123n,inf+min/2n];
    for(const op of ["58","5c","59","5e","51"]) {
      const input=snippet(prefix+"0f"+op+"c1 cc");
      const ref=initialize(mod,input);
      const engines=[1,2,3].map(tier=>translated(mod,input,{tier}));
      function check(a,b,control) {
        const upper=sign===0x80000000n?0xdeadbeef00000000n:0n;
        const lanes=[a|upper,word(),b|upper,word()];
        let retired;
        for(const vm of [ref,...engines]) {
          vm.put(PC,input.start);
          vm.put(58,control);
          for(let i=0;i<4;++i) vm.put(26+i,lanes[i]);
          const count=vm.run(1n);
          if(vm===ref) { retired=count; continue; }
          assert.equal(count,retired);
          if(!count) assert.equal(vm.stop(),19);
          for(const slot of [PC,26,27,28,29,58])
            assert.equal(vm.get(slot),unsigned(ref.get(slot)),prefix+"0f"+op+" slot "+slot);
        }
      }
      for(const a of edges) for(const b of edges)
        for(const ctrl of [0x1fa0n,0x1020n,0x9fe0n]) check(a,b,ctrl);
      for(let i=0;i<256;++i) check(word(),word(),[0x1fa0n,0x1f80n,0x0fa0n,0x3fa0n][i&3]);
    }
  }
});

test("SHUFPS and PSHUFD broadcast a single dword only for identical input lanes", () => {
  const words=[0x80000000,0x7f800001,0xffffffff,0x00000001,0x12345678,0xabcdef01,0xc0ffeeff,0x7f800000];
  for (const [op,lo,hi] of [["0fc6c0",0,0],["0fc6c1",0,4],["660f70c1",4,4]]) {
    for (const imm of [0,0x55,0xaa,0xff,0x1b,0x50,0xe4,0xee]) {
      const input=snippet(op+imm.toString(16).padStart(2,"0")+"cc");
      const {cpu}=paged(modules[1][1],input,{tier:1});
      const lanes=new Uint32Array(cpu.frame.buffer,cpu.frame.byteOffset+26*8,8);
      lanes.set(words);
      assert.equal(cpu.run(2n),2n);
      const expected=[0,1,2,3].map(i=>words[(i<2?lo:hi)+((imm>>(2*i))&3)]);
      assert.deepEqual([...lanes.slice(0,4)],expected,op+" "+imm);
      assert.deepEqual([...lanes.slice(4)],words.slice(4));
    }
  }
});

test("Tier 0 resolves all SHUFPS and PSHUFD selectors before writing either half", () => {
  const words=[0x80000000,0x7f800001,0xffffffff,1,0x12345678,0xabcdef01,0xc0ffeeff,0x7f800000];
  for(const [op,lo,hi] of [["0fc6c0",0,0],["0fc6c1",0,4],["660f70c1",4,4]]) {
    let code="";
    const expected=new Uint32Array(1024);
    for(let imm=0;imm<256;imm++) {
      const disp=Buffer.alloc(4);
      disp.writeUInt32LE(16*imm);
      // MOVAPS xmm0,xmm2. Shuffle. MOVAPS [rbx+disp],xmm0.
      code+="0f28c2"+op+imm.toString(16).padStart(2,"0")+"0f2983"+disp.toString("hex");
      for(let i=0;i<4;i++) expected[imm*4+i]=words[(i<2?lo:hi)+((imm>>(i*2))&3)];
    }
    const input=snippet(code+"cc");
    const {cpu,data}=paged(modules[1][1],input,{tier:0,lock:1024n,versionedLocks:true});
    const lanes=new Uint32Array(cpu.frame.buffer,cpu.frame.byteOffset+26*8,12);
    lanes.set(words.slice(4),4);
    lanes.set(words.slice(0,4),8);
    const result=new Uint32Array(data.buffer,98304,1024);
    for(let i=0;i<8;i++) {
      cpu.frame[PC]=input.start;
      cpu.frame[3]=input.dataBase;
      result.fill(0);
      assert.equal(cpu.run(768n),768n);
      assert.deepEqual(result,expected,op+" visit "+i);
    }
  }
});

test("prepared packed arithmetic checks all lanes before changing XMM or MXCSR", () => {
  const min=0x00800000,one=0x3f800000,inf=0x7f800000;
  const pairs=[
    [one,0x40400000],[0x80000000,one],[0,0],[one,0],[1,one],[one,1],
    [min-1,one],[min,one],[min+1,0x3f000000],[min+1,0x7f7fffff],
    [inf-1,inf-1],[inf,one],[inf,inf],[one,inf+1],[0xffc00023,one],
    [one,0x33000000],[0xbf800000,one],[0,inf],[one,0x10000000],[0x10000000,one],
    [one+1,one+1],[one-1,one+1],
  ];
  for(const op of ["58","5c","59","5e","51"]) for(const [prefix,rm,dst,src] of [
    ["","c1",0,1],["45","fe",15,14],["","c0",0,0],
    ["","03",0,-1],["44","3b",15,-1],
  ]) {
    const input=snippet(prefix+"0f"+op+rm+" 48ffc0 cc");
    const [ref,fast]=[true,false].map(reference=>paged(modules[1][1],input,{
      tier:0,reference,trace:true,lock:1024n,versionedLocks:true,
    }));
    const initial=ref.cpu.frame.slice();
    function check(a,b,lane,control) {
      for(const {cpu,data} of [ref,fast]) {
        const f=cpu.frame;
        f.set(initial);
        f[58]=control;
        const words=new Uint32Array(f.buffer,f.byteOffset+26*8,64);
        f[3]=input.dataBase;
        const source=src<0?new Uint32Array(data.buffer,98304,4):words.subarray(4*src,4*src+4);
        source.fill(0x40000000);
        words.fill(0x40400000,4*dst,4*dst+4);
        source[lane]=b;
        words[4*dst+lane]=a;
      }
      const label=[op,rm,a,b,lane,control].join("/");
      assert.equal(fast.run(2n),ref.run(2n),label);
      assert.deepEqual(fast.cpu.frame,ref.cpu.frame,label);
    }
    // Warm the same block, then change the control word and one lane.
    for(let i=0;i<8;++i) check(one,0x40400000,i&3,0x1fa0n);
    for(const [a,b] of pairs) for(let lane=0;lane<4;++lane)
      for(const ctrl of [0x1fa0n,0x1f80n,0x1020n,0x0fa0n,0x3fa0n,0x5fa0n,0x7fa0n,0x9fe0n])
        check(a,b,lane,ctrl);
    assert.equal(fast.cpu.counters().retired,0n);
  }
});

test("SSE and both VEX widths preserve packed dependencies until a precise fault or budget exit",()=>{
  // VADDPS ymm0,ymm1,ymm2. MULPS xmm3,xmm4. VDIVPS ymm1,ymm0,ymm5.
  // VADDPS xmm0,xmm1,xmm3 clears the high lanes read by VADDPS ymm2,ymm0,ymm4.
  // In long mode use register 15, including its high YMM half.
  const body="c5f458c2 0f59dc c5fc5ecd c5f058c3 c5fc58d4 cc";
  const high="c57458fa 0f59dc c5845ecd c57058fb c58458d4 cc";
  const mod=modules[1][1];
  for (const longMode of [false,true]) for (const tier of ["tier1","tier2"]) {
    const input=snippet(longMode?high:body);
    if (!longMode) {
      input.entry=input.start=0xe8113000n;
      input.dataBase=0x300000n;
      input.sp=input.dataBase+4088n;
    }
    const artifact=createPulmuOptimizer(mod)({tier,bytes:input.bytes,entries:[0],longMode,
      hints:Uint32Array.of(0),maximum:2n,shared:2});
    assert(artifact.module);
    const pages={observe(_bytes,_mode,_max,offer) {
      offer(artifact);
      return {close(){},publish(){}};
    }};
    const setup={longMode,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...setup,reference:true});
    const jit=paged(mod,input,{...setup,tier:1,warmup:2,deopt:true,trace:true,pages});
    const initial=ref.cpu.frame.slice();
    const words=new Uint32Array(initial.buffer,initial.byteOffset,initial.length*2);
    const values=new Float32Array(words.buffer,words.byteOffset,words.length);
    for (let reg=0;reg<=5;reg++) for (const half of [26,88])
      values.fill(reg===5?2:reg+1,2*half+4*reg,2*half+4*reg+4);
    const run=(ctrl,budget)=>{
      for (const vm of [jit,ref]) {
        vm.cpu.frame.set(initial);
        vm.cpu.frame[MXCSR]=ctrl;
      }
      assert.equal(jit.run(budget),ref.run(budget));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    };
    for(let n=0n;n<=6n;n++) run(0x1fa0n,n);
    const counters=jit.cpu.counters();
    assert(counters.retired>=5n);
    assert.equal(counters.tier2Retired>0n,tier==="tier2");
    const f=jit.cpu.frame;
    assert.equal(f[longMode?118:88],0n);
    assert.equal(f[92],0x40a0000040a00000n);
    assert.equal(f[30],0x41dc000041dc0000n);
    assert.equal(f[94],0x4080000040800000n);
    for (const half of [26,88]) for (let lane=0;lane<4;lane++) {
      const index=2*half+5*4+lane;
      for (const value of [0,1,0x80000000,0x00800000,0x7f800000,0x7f800002]) {
        words[index]=value;
        for (const ctrl of [0x1fa0n,0x1020n,0x1f80n,0x3fa0n,0x9fe0n]) {
          run(ctrl,6n);
          if (!value && ctrl===0x1020n) {
            assert.equal(f[PC],input.start+7n);
            assert.equal(f[STOP],19n);
          }
        }
      }
      values[index]=2;
    }
  }
});

test("scalar SSE sequences preserve ordered dependencies, high lanes and exact exception PCs",()=>{
  const module=modules[1][1];
  for (const longMode of [false,true]) for (const single of [false,true]) {
    const prefix=single?"f3":"f2";
    const compile=(op,pairs)=>{
      const input=snippet(pairs.map(pair=>prefix+"0f"+op+pair).join("")+"cc");
      if (!longMode) {
        input.start=input.entry=0xf0001000n;
        input.dataBase=0x300000n;
        input.sp=input.dataBase+4088n;
      }
      const artifact=createPulmuOptimizer(module)({tier:"tier2",bytes:input.bytes,entries:[0],
        hints:Uint32Array.of(0),maximum:2n,shared:2,longMode});
      assert(artifact.module);
      return {input,artifact};
    };
    for (const [op,pairs] of [
      ["58",["c1","d3","e5","f7"]], ["5c",["c1","d3"]],
      ["59",["c1","d3","e5"]], ["5e",["c1","d3","e5","f7"]],
      ["58",["c1","d0"]], // RAW. Consume the preceding result.
      ["58",["c2","d3"]], // WAR. Read XMM2 before writing it.
      ["58",["c1","c2"]], // WAW. Keep the last result and both exceptions.
    ]) {
      const {input,artifact}=compile(op,pairs);
      const pages={observe(_code,_mode,_max,receive){
        receive(artifact);
        return {close(){},publish(){}};
      }};
      const setup={longMode,lock:1024n,versionedLocks:true};
      const jit=paged(module,input,{...setup,tier:1,warmup:2,pages,deopt:true,trace:true});
      const ref=paged(module,input,{...setup,reference:true});
      const initial=ref.cpu.frame.slice();
      const raw=single?new Uint32Array(initial.buffer):initial;
      const values=single?new Float32Array(initial.buffer):new Float64Array(initial.buffer);
      const slot=i=>(26+2*i)*(single?2:1);
      for(let i=0;i<8;i++) {
        initial[26+i*2]=0xfeeeeeeeffffffffn;
        initial[27+i*2]=0x1122334455667788n;
        values[slot(i)]=i+2;
      }
      const variants=single?[0x40800000,0,1,0x7f800001,0x3f000001]:
        [0x4010000000000000n,0n,1n,0x7ff0000000000001n,0x3fe0000000000001n];
      for(const value of variants) {
        raw[slot(3)]=value;
        for(const control of [0x1fa0n,0x1f80n,0x1020n,0x9fe0n,0x3fa0n]) {
          initial[MXCSR]=control;
          for(let n=1n;n<=5n;n++) {
            for(const vm of [jit,ref]) vm.cpu.frame.set(initial);
            assert.equal(jit.run(n),ref.run(n));
            assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
          }
          if (op==="5e" && !value && control===0x1020n) {
            assert.equal(jit.cpu.frame[PC],input.entry+4n);
            assert.equal(jit.cpu.frame[STOP],19n);
          }
        }
      }
      assert(jit.cpu.counters().tier2Retired>0n);
    }
  }
});

test("packed recurrences commit on a complete guard and replay a failing middle lane at its own PC", () => {
  // MULPS, ADDPS, DIVPS, SUBPS, then use the destination as both inputs.
  const input=snippet("0f59c1 0f58c2 0f5ec3 0f5cc4 0f58c0 ffc1 cc");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{
    tier,deopt:true,follow:"observed",warmup:2,trace:true,
  }));
  const initial=ref.cpu.frame.slice();
  const values=new Uint32Array(20);
  const halves=new BigUint64Array(values.buffer);
  function check(ctrl,budget=9n) {
    for(const {cpu} of [ref,jit]) {
      cpu.frame.set(initial);
      cpu.frame[58]=ctrl;
      cpu.frame.set(halves,26);
    }
    const expected=ref.run(budget);
    assert.equal(jit.run(budget),expected);
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
  }
  values.fill(0x40000000);
  for(let i=0;i<6;i++) check(0x1fa0n);
  assert(jit.cpu.counters().retired>0n);
  for(let budget=0n;budget<=8n;++budget) check(0x1fa0n,budget);
  for(let lane=0;lane<4;++lane) {
    values.fill(0x40000000);
    values[12+lane]=0;
    check(0x1020n);
    assert.equal(jit.cpu.frame[PC],input.start+6n);
    assert.equal(jit.cpu.frame[STOP],19n);
    for(const index of [0,4,8,12,16]) {
      for(const value of [0,0x80000000,1,0x007fffff,0x00800000,0x7f7fffff,0x7f800000,0xffc00002]) {
        values.fill(0x40000000);
        values[index+lane]=value;
        for(const csr of [0x1fa0n,0x1020n,0x9fe0n,0x3fa0n]) check(csr);
      }
    }
  }
});

test("packed temporaries survive shuffles, scalar consumers, spills and precise memory exits", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const cases=[
    "0f1003 660ffec2 660f70d81b 660ffbd8 660fd7cb 0f115b20",
    "660ffec1 660f70d01b 660ffed0 660f7ec0 660ffac2 660f67c1 0f114320",
    "660ffec1 ".repeat(11)+"660f70d04e 660ffbca 660f7ed0 0f114320",
    "0f1003 0f58c1 0fc6d09c 660f70c11b 660fefc2 0f114320",
  ];
  for(const body of cases) for(const tier of ["tier1","tier2"]) {
    const input=snippet(body+" cc");
    const artifact=optimize({tier,bytes:input.bytes,entries:[0],hints:Uint32Array.of(0),
      maximum:2n,shared:2,longMode:true});
    const pages={observe(_code,_mode,_maximum,receive) {
      receive(artifact);
      return {close(){},publish(){}};
    }};
    const locks={lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...locks,tier:0,reference:true});
    const jit=paged(mod,input,{...locks,tier:1,warmup:4,deopt:true,trace:true,pages});
    const initial=ref.cpu.frame.slice();
    for (const offset of [0,3,4064,4081]) for(let n=1;n<=body.split(" ").length+1;n++) {
      for(const {cpu,data} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[3]=input.dataBase+BigInt(offset);
        for(let i=26;i<36;i++) cpu.frame[i]=0x7fc001023f812345n*BigInt(i-24);
        cpu.frame[58]=n%2?0x1fa0n:0x1f80n;
        for(let i=0;i<4096;i++) data[98304+i]=i*31+17;
      }
      const where=[body,tier,offset,n].join("/");
      assert.equal(jit.run(BigInt(n)),ref.run(BigInt(n)),where);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,where);
      assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304),where);
      assert.equal(jit.data[1024]&1,0);
    }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("a packed memory operand survives SIMD fallback, exceptions and page faults", () => {
  // Exercise both an outlined straight-line read and a loop with inline
  // vector sampling. SQRTPS consumes the same input twice in the IR.
  for(const tail of ["cc","ffc9 75f1 cc"]) for(const soleThread of [true,false]) {
    const input=snippet("0f5903 0f584310 0f515320 "+tail);
    const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,soleThread,lock:1024n,
      versionedLocks:true,follow:"observed",warmup:2,deopt:true,trace:true}));
    const start=ref.cpu.frame.slice();
    function check(word,mxcsr,budget=50,offset=0n) {
      for(const {cpu,data} of [ref,jit]) {
        const f=cpu.frame;
        f.set(start);
        f[1]=7n;
        f[3]=input.dataBase+offset;
        f[26]=0x800000003f800000n;
        f[27]=0x40000000bf800000n;
        f[58]=mxcsr;
        const v=new Uint32Array(data.buffer,98304,12);
        v.fill(0x3f800000);
        v[3]=v[6]=v[9]=word;
      }
      assert.equal(jit.run(BigInt(budget)),ref.run(BigInt(budget)));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,[tail,soleThread,word,mxcsr,budget,offset].join("/"));
      assert.equal(jit.data[1024]&1,0);
    }
    for(let n=0;n<4;n++) check(0x3f800000,0x1fa0n);
    assert(jit.cpu.counters().retired>0n);
    for(const word of [0,1,0x80000000,0x7f812345,0xffc43210,0x7f800000,0x7f7fffff,0xbf800000]) {
      for(const mxcsr of [0x1f80n,0x1fa0n,0x1020n,0x9fe0n,0x3fa0n]) check(word,mxcsr);
    }
    for(let n=1;n<=13;n++) check(0x40400000,0x1fa0n,n);
    for(const offset of [1n,4064n,4080n,4096n]) check(0x40400000,0x1fa0n,50,offset);
    assert.equal(jit.stop(),7);
    assert.equal(jit.get(FAULT),input.dataBase+4096n);
  }
});

test("f32x4 uses SIMD only for safe packed results and preserves all exceptions on a lane fallback", () => {
  let seed=0x321cdfe7;
  const random=()=>seed=(Math.imul(seed,1664525)+1013904223)>>>0;
  const edges=[0,0x80000000,1,0x007fffff,0x00800000,0x00800001,0x3f800000,0xbf800000,
    0x3f800001,0x40000000,0x7f7fffff,0x7f800000,0xff800000,0x7f800123,0xffc00abc];
  for (const op of ["58","5c","59","5e","51"]) {
    const input=snippet("0f"+op+"c1 cc");
    const reference=initialize(modules[1][1],input);
    const runners=modules.flatMap(([,mod])=>[1,2,3].map(tier=>{
      const compiler=new Compiler(mod);
      compiler.load(input.bytes,input.start);
      const bytes=compiler.compile([input.start],1n,{tier,privateMemory:true});
      const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64"});
      const frame=new BigUint64Array(memory.buffer,0,128);
      let calls=0;
      const {fp,fpMeta}=compiler.arithmetic;
      const env={memory,fpMeta,fp(...args){++calls;return fp(...args);}};
      const run=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
      return {frame,step() {
        calls=0;
        const retired=run(0n,0n,4096n,0n,1n);
        return {calls,retired};
      }};
    }));
    const raw=new Uint32Array(8);
    const halves=new BigUint64Array(raw.buffer);
    function check(mxcsr,expectedCalls) {
      reference.put(PC,input.start);
      reference.put(58,mxcsr);
      for (let i=0;i<4;++i) reference.put(26+i,halves[i]);
      const expected=reference.run(1n);
      for (const {frame,step} of runners) {
        frame[PC]=input.start;
        frame[58]=mxcsr;
        frame.set(halves,26);
        const {retired,calls}=step();
        if (expectedCalls!==undefined) assert.equal(calls,expectedCalls,op);
        assert.equal(retired,expected,op);
        for (const i of [PC,26,27,28,29,58]) assert.equal(frame[i],unsigned(reference.get(i)),op+" slot "+i);
        if (!retired) assert.equal(frame[STOP],19n);
      }
    }
    raw.set([0,0x80000000,0x3f800000,0x40400000,0x40000000,0x40000000,0x40000000,0x40000000]);
    check(0x1fa0n,0);
    check(0x1f80n,0);
    check(0x0fa0n,4);
    check(0x3fa0n,4);
    if(op==="59" || op==="5e") {
      // In the same vector, distinguish an exact signed zero from
      // underflow to zero with two ordinary, nonzero operands.
      raw[2]=0x0d800000;
      raw[6]=op==="59"?0x0d800000:0x71800000;
      check(0x1fa0n,4);
      check(0x1020n,4);
      // Even an exact zero in the result cannot hide a denormal input.
      raw[2]=0;
      raw[6]=1;
      check(0x1fa0n,4);
      check(0x1020n,4);
      raw[6]=0x40000000;
      check(0x1fa0n,0);
    }
    // Masked precision need not be sticky on entry. The fast path
    // distinguishes a lost addend in either order, an inexact inverse
    // and a first loss in either half of the vector.
    const exact=op==="51"?0x40800000:0x40000000;
    const cases={
      "58":[[0x3f800000,0x10000000],[0x10000000,0x3f800000],[0xbf800000,0x10000000]],
      "5c":[[0x3f800000,0x10000000],[0x10000000,0x3f800000],[0xbf800000,0x10000000]],
      "59":[[0x3f800001,0x3f800001],[0x3f7fffff,0x3f800001]],
      "5e":[[0x3f800000,0x40400000],[0x3f800000,0x40a00000]],
      "51":[[0,0x40000000],[0,0x3f800001]],
    }[op];
    for (const [x,y] of cases) for(let i=0;i<4;i++) {
      raw.fill(exact);
      raw[i]=x;
      raw[4+i]=y;
      check(0x1f80n,0);
      assert.equal(unsigned(reference.get(58)),0x1fa0n);
      check(0x1001n,0);
      assert.equal(unsigned(reference.get(58)),0x1021n);
      check(0x0f80n,4);
    }
    if (op==="5e") {
      raw.set([0,0x80000000,0,0x80000000,0x7f800000,0xff800000,0x40000000,0xc0000000]);
      check(0x1f80n,0);
      assert.equal(unsigned(reference.get(58)),0x1f80n);
    }
    for (const x of edges) for (const y of edges) {
      raw.fill(0x3f800000);
      const lane=random()&3;
      raw[lane]=x;
      raw[4+lane]=y;
      for (const mxcsr of [0x1f80n,0x1fa0n,0x9fe0n,0x1020n]) check(mxcsr);
    }
    for (let i=0;i<512;++i) {
      for (let j=0;j<8;++j) raw[j]=random();
      check(0x1f80n);
      check(i&1 ? 0x1fa0n : 0x9fe0n);
    }
  }
});

test("SSE binary32 carries all four lanes' status in the result calls and preserves later binary64 metadata", () => {
  for (const [,module] of modules) for (const tier of [1,2,3]) {
    const compiler=new Compiler(module);
    const {start,bytes}=snippet("0f5ec1 f20f58d3 cc"); // DIVPS then ADDSD
    compiler.load(bytes,start);
    const binary=compiler.compile([start],1n,{tier,privateMemory:true});
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64"});
    const frame=new BigUint64Array(memory.buffer,0,128);
    const data=new Float32Array(memory.buffer,26*8,8);
    data.set([1,0,1,4,3,0,0,2]);
    new Float64Array(memory.buffer,30*8,4).set([2,0,3,0]);
    frame[PC]=start;
    frame[58]=0x1f80n;
    const {fp,fpMeta}=compiler.arithmetic;
    let math=0,meta=0;
    const env={memory,fp(...args){ ++math; return fp(...args); },fpMeta(){ ++meta; return fpMeta(); }};
    const run=new WebAssembly.Instance(new WebAssembly.Module(binary),{env}).exports.f;
    assert.equal(run(0n,0n,4096n,0n,2n),2n);
    // DIVPS has made precision sticky. ADDSD can now run inline.
    assert.equal(math,4);
    assert.equal(meta,0);
    assert.deepEqual([...data.slice(0,4)],[Math.fround(1/3),NaN,Infinity,2]);
    assert.equal(frame[58],0x1fa5n);
    assert.equal(new Float64Array(memory.buffer,30*8,1)[0],5);
    // Force the full binary64 evaluator and check the denormal flag.
    data.set([1,0,1,4,3,0,0,2]);
    new Float64Array(memory.buffer,30*8,4).set([Number.MIN_VALUE,0,5,0]);
    frame[PC]=start;
    frame[58]=0x1f80n;
    math=meta=0;
    assert.equal(run(0n,0n,4096n,0n,2n),2n);
    assert.equal(math,5);
    assert.equal(meta,1);
    assert.equal(frame[58],0x1fa7n);
    assert.equal(new Float64Array(memory.buffer,30*8,1)[0],5);
  }
});

test("a remap at a linked edge refetches the next PC before entering stale Wasm", () => {
  const mod=modules[1][1];
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const space=new PageSpace(mod,memory);
  const first=0x100000000n, second=first+4096n;
  const bytes=new Uint8Array(memory.buffer);
  bytes.set([0xff,0xe3],4096); // JMP RBX
  bytes.set([0xff,0xe2],8192); // JMP RDX
  bytes[12288]=0xcc;
  space.map(first,4096n,5);
  space.map(second,8192n,5);
  let armed=false, checks=0;
  space.codeVersion=()=>{
    if (armed) {
      ++checks;
      space.map(second,12288n,5);
    }
    return space.epoch();
  };
  const cpu=new PagedCpu(mod,{space,maximum:2n,lock:1024n,tier:1,warmup:1});
  cpu.frame[PC]=cpu.frame[2]=first;
  cpu.frame[3]=second;
  assert.equal(cpu.run(100n),100n);
  assert.equal(cpu.frame[PC],first);
  armed=true;
  assert.equal(cpu.run(100n),2n);
  assert.equal(cpu.frame[PC],second+1n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(checks,1,"a trap must not read the next link");
});

test("a repeated one-way jump leaves both baseline pages shareable", () => {
  const input=snippet("e9fb0f0000");
  // Start the target with a real compiled instruction. A bare CC now
  // uses the built-in entry and deliberately publishes no module.
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-5),Buffer.from([0x90,0xcc])]);
  const published=[];
  const pages={observe:()=>({publish:a=>published.push(a)})};
  const {cpu}=paged(modules[1][1],input,{tier:1,warmup:4,follow:"observed",deopt:true,pages});
  for (let i=0;i<6;++i) {
    cpu.frame[PC]=input.start;
    assert.equal(cpu.run(32n),3n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal(cpu.frame[PC],input.start+4098n);
  }
  assert.deepEqual(published.map(a=>a.starts),[[0],[0]]);
});

for (const tier of [1,2]) test("a later caller can use a compiled leaf without trusting its old return address, tier="+tier, () => {
  for(const gap of [128,4192]) {
    const input=snippet("ffd3 ebfc cc");
    const target=input.start+BigInt(gap);
    input.bytes=Buffer.concat([input.bytes,Buffer.alloc(gap-5),Buffer.from("ffc0c3","hex")]);
    const {cpu,space}=paged(modules[1][1],input,{tier,warmup:4,follow:"observed",
      trace:true,deopt:true,lock:1024n,versionedLocks:true});
    const f=cpu.frame;
    const address=Buffer.alloc(8);
    address.writeBigUInt64LE(input.start+4n);
    space.write(input.sp-8n,address);
    for(let i=0;i<12;i++) {
      f[PC]=target;
      f[4]=input.sp-8n;
      assert.equal(cpu.run(2n),2n);
      assert.equal(f[PC],input.start+4n);
    }
    assert(cpu.counters().retired>0n);
    f[3]=target;
    f[PC]=input.start;
    assert.equal(cpu.run(1024n),1024n);
    const before=cpu.counters().calls;
    assert.equal(cpu.run(4096n),4096n);
    assert(cpu.counters().calls-before<4n);
    assert.equal(f[0],1292n);
    assert.equal(f[4],input.sp);
    // Independent entry at the original function must still use the stack.
    f[PC]=target;
    f[4]=input.sp-8n;
    space.write(f[4],address);
    assert.equal(cpu.run(100n),3n);
    assert.equal(f[STOP],11n);
    assert.equal(f[4],input.sp);
    if(gap>4096) {
      space.map(input.start+4096n,12288n,1);
      f[PC]=input.start;
      assert.equal(cpu.run(4096n),1n);
      assert.equal(f[PC],target);
      assert.equal(f[STOP],10n);
      assert.equal(f[4],input.sp-8n);
    }
  }
});

for (const tier of [1,2]) test("a later indirect callee can rejoin the compiled caller without fixing the stack return, tier="+tier, () => {
  const input=snippet("ffd3 ebfc cc");
  const first=input.start+4192n, second=first+4096n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4192-5),Buffer.from("ffc0c3","hex"),
    Buffer.alloc(4096-3),Buffer.from("ffc1c3","hex")]);
  const {cpu,space}=paged(modules[1][1],input,{tier,warmup:4,follow:"observed",
    trace:true,deopt:true,lock:1024n,versionedLocks:true});
  cpu.frame[PC]=input.start+2n;
  cpu.frame[3]=first;
  assert.equal(cpu.run(256n),256n);
  assert.equal(cpu.frame[0],64n);
  cpu.frame[3]=second;
  const before=cpu.counters().calls;
  assert.equal(cpu.run(4096n),4096n);
  assert.equal(cpu.frame[0],64n);
  assert.equal(cpu.frame[1],1024n);
  assert.equal(cpu.frame[4],input.sp);
  assert(cpu.counters().calls-before<16n);
  assert.equal(cpu.run(2n),2n);
  assert.equal(cpu.frame[PC],second);
  const address=Buffer.alloc(8);
  address.writeBigUInt64LE(input.start+4n);
  space.write(input.sp-8n,address);
  assert.equal(cpu.run(100n),3n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.frame[1],1025n);
});

test("a baseline joins a hot call whose callee continues onto a third page", () => {
  // CALL RBX, JMP back. The INC ends on the final byte of page two.
  // Execute a RET past the caller's and callee's fetch prefixes.
  const input=snippet("ffd3 ebfc");
  const main=input.start, target=main+8190n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(8190-4),Buffer.from("ffc0"+"90".repeat(18)+"ffc1c3","hex")]);
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:4,follow:"observed",trace:true,deopt:true,
    lock:1024n,versionedLocks:true,
  });
  cpu.frame[3]=target;
  assert.equal(cpu.run(23n*128n),23n*128n);
  assert.equal(cpu.frame[0],128n);
  assert.equal(cpu.frame[1],128n);
  assert.equal(cpu.frame[PC],main);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.counters().calls,1n);
  const alias=input.dataBase+4096n;
  space.map(alias,20480n,3);
  space.write(alias+18n,Buffer.from("ffca","hex"));
  assert.equal(cpu.run(23n*16n),23n*16n);
  assert.equal(cpu.frame[0],144n);
  assert.equal(cpu.frame[1],128n);
  assert.equal(cpu.frame[2],0xfffffff0n);
  assert.equal(cpu.frame[4],input.sp);
  space.map(main+8192n,20480n,1);
  assert.equal(cpu.run(23n),2n);
  assert.equal(cpu.frame[PC],main+8192n);
  assert.equal(cpu.frame[FAULT],main+8192n);
  assert.equal(cpu.frame[STOP],10n);
});

test("a repeated baseline keeps real PCs, varying immediates, holes, faults and indirect exits", () => {
  // Each 32-byte cell writes an immediate, computes a RIP-relative
  // address and branches to either an ADD or the final indirect jump.
  const mod=modules[1][1], input=snippet(""), n=64, entries=[];
  input.bytes=Buffer.alloc(n*32,0xcc);
  for(let i=0;i<n;i++) {
    const row=Buffer.from("c70100000000 b800000000 4c8d1509000000 83f813 7403 4801c2 ffe3".replaceAll(" ",""),"hex");
    row.writeUInt32LE(0xffffffef-i*13,2);
    row.writeUInt32LE(i*3+1,7);
    row.copy(input.bytes,i*32);
    for(const j of [0,23,26]) entries.push(input.start+BigInt(i*32+j));
  }
  function build(bytes) {
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory);
    const env={memory,page:space.page,version:space.codeVersion};
    const live=bindEngine(Compiler.execution(mod),env);
    const c=new Compiler(mod,{readProfile:live.readProfile});
    keepPage(live,bytes,input.start,space.epoch(),true);
    const raw=c.compile(entries,2n,{paged:true,relocate:true,tier:1,follow:"observed",deopt:true});
    const run=new WebAssembly.Instance(new WebAssembly.Module(raw),{env}).exports.f;
    const f=new BigUint64Array(memory.buffer,0,128);
    space.map(input.dataBase,8192n,3);
    return {run,f,bytes:raw.length,word:new Uint32Array(memory.buffer,8192,1)};
  }
  const merged=build(input.bytes), irregular=Buffer.from(input.bytes);
  irregular[(n-2)*32+2]^=1;
  const separate=build(irregular);
  assert(merged.bytes*4<separate.bytes);
  const changed=Buffer.from(input.bytes);
  changed[(n-1)*32+24]=0x29; // only the last copy uses SUB instead of ADD
  const mismatch=build(changed);
  assert(merged.bytes*4<mismatch.bytes);
  mismatch.f[PC]=input.start+BigInt((n-1)*32+23);
  mismatch.f[0]=3n;
  mismatch.f[2]=10n;
  assert.equal(mismatch.run(0n,input.start,0n,0n,2n),2n);
  assert.equal(mismatch.f[2],7n);
  for(const base of [input.start,0x7ffa00004000n]) {
    for(let i=0;i<n;i++) {
      const start=base+BigInt(i*32);
      for(const {f,run,word} of [merged,separate]) {
        f.fill(0n);
        f[PC]=start;
        f[1]=input.dataBase;
        f[3]=base+17n; // in range but not a valid entry
        assert.equal(run(0n,base,0n,0n,128n),i===6?6n:7n);
        assert.equal(f[STOP],1n);
        assert.equal(f[PC],base+17n);
        assert.equal(f[10],start+27n);
        assert.equal(f[2],BigInt(i===6?0:i*3+1));
        assert.equal(word[0],0xffffffef-i*13+(i===n-2&&f===separate.f?-1:0));
      }
      assert.deepEqual(merged.f,separate.f);
      const {f,run}=merged;
      f[PC]=start;
      f[1]=input.dataBase+4096n;
      assert.equal(run(0n,base,0n,0n,128n),0n);
      assert.equal(f[STOP],8n);
      assert.equal(f[FAULT],input.dataBase+4096n);
      assert.equal(f[PC],start);
    }
    for(const pc of [base-32n,base+1n,base+BigInt(n*32),base+(1n<<32n)]) {
      merged.f[PC]=pc;
      assert.equal(merged.run(0n,base,0n,0n,32n),0n);
      assert.equal(merged.f[STOP],1n);
      assert.equal(merged.f[PC],pc);
    }
  }
});

test("irregular Win64 routines share only verified code across pages and aliases", () => {
  // LEA r10,[RIP+2], NOP, MOV EAX,a, ADD EAX,b, MOV [RCX],EAX,
  // TEST EDX,EDX, JZ return, INC EAX, RET. The first eight bytes
  // coincide even on the page with a different ALU operation.
  const input=snippet(""), n=61, offsets=[], compiled=[];
  input.bytes=Buffer.alloc(4*4096,0xcc);
  for(let i=0;i<n;i++) offsets.push(i*48+(i%3===1?8:0));
  for(let p=0;p<4;p++) for(const [i,offset] of offsets.entries()) {
    const row=Buffer.from("4c8d150200000090b8000000000500000000890185d27402ffc0c3","hex");
    row.writeUInt32LE((0x80000017+i*511+p*17)>>>0,9);
    row.writeUInt32LE((0xf0000013-i*i-p*41)>>>0,14);
    if(p===2 && i===11) row[13]=0x2d; // SUB instead of ADD
    if(p===2 && i===49) row[25]=0xc8; // DEC instead of INC
    row.copy(input.bytes,p*4096+offset);
  }
  const options={lock:1024n,versionedLocks:true};
  // A busy CPU will increase its normal threshold after the first
  // translation. All remaining pages must still reuse the template.
  const jit=paged(modules[1][1],input,{...options,tier:1,warmup:n=>n?4096:48,follow:"observed",
    deopt:true,trace:true,onCompile:x=>compiled.push(x)});
  const ref=paged(modules[1][1],input,{...options,tier:0});
  const addr=(p,i)=>input.start+BigInt(p*4096+offsets[i]);
  function check(p,i,budget=9,entry=0,data=8,edx=1) {
    function enter({cpu,data:bytes}) {
      const f=cpu.frame;
      f[PC]=addr(p,i)+BigInt(entry);
      f[1]=input.dataBase+BigInt(data);
      f[2]=BigInt(edx);
      f[4]=input.sp;
      new DataView(bytes.buffer).setBigUint64(98304+0xff8,addr(p,(i+1)%n),true);
      return cpu.run(BigInt(budget));
    }
    assert.equal(enter(jit),enter(ref));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
  }
  function sweep(p) {
    for(let i=0;i<n;i++) check(p,(i*7)%n);
    check(p,0);
  }
  sweep(0);
  assert.equal(compiled.length,1);
  assert(compiled[0].size>0);
  assert.equal(jit.cpu.residency().entries,n*3);
  assert(jit.cpu.profile().some(e=>e.cache==="template"));
  sweep(1);
  assert.equal(compiled.length,2);
  assert.equal(compiled[1].size,0);
  sweep(2);
  for(let p=0;p<3;p++) {
    for(let i=0;i<n;i++) check(p,i);
    for(let budget=0;budget<=11;budget++) check(p,11,budget);
    check(p,49,2,24);
    check(p,50,1,26);
    check(p,7,8,0,8,0);
    check(p,31,9,0,4094);
    assert.equal(jit.cpu.frame[PC],addr(p,31)+18n);
    assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n);
    assert.equal(jit.cpu.frame[STOP],8n);
  }
  // Rebinding a changed page cannot update a live entry sharing its body.
  const alias=input.dataBase+8192n;
  for(const {space} of [jit,ref]) {
    space.map(alias,12288n,3);
    space.write(alias+BigInt(offsets[15]+9),Buffer.from("feffffff","hex"));
  }
  check(1,15);
  check(0,15);
  assert(jit.cpu.park()>0);
  sweep(3);
  assert(compiled.at(-1).size>0);
  check(0,11);
  check(2,11);

  // Templates remain private, but each PC can still get its own
  // relocatable promotion. Other entries keep their original bindings.
  const hot=[];
  let offer;
  const channel={close(){},promote:pc=>hot.push(pc),publish(){assert.fail("private template escaped");}};
  const shared=paged(modules[1][1],input,{...options,tier:1,warmup:48,follow:"observed",
    deopt:true,trace:true,promoteAfter:10,pages:{observe(_code,_mode,_maximum,receive){
      offer=receive;
      return channel;
    }}});
  function enterShared(i) {
    const f=shared.cpu.frame;
    f[PC]=addr(0,i);
    f[1]=input.dataBase;
    f[2]=1n;
    f[4]=input.sp;
    assert.equal(shared.cpu.run(9n),9n);
    assert.equal(f[0],BigInt((0x80000017+i*511+0xf0000013-i*i+1)>>>0));
  }
  for(let i=0;i<=n;i++) enterShared((i*7)%n);
  assert.equal(shared.cpu.residency().entries,n*3);
  assert.deepEqual(hot,[]);
  for(let i=0;i<3;i++) enterShared(7);
  assert.deepEqual(hot,[offsets[7]]);
  shared.cpu.park();
  const promoted=createPulmuOptimizer(modules[1][1])({bytes:input.bytes.subarray(0,4110),entries:hot,
    tier:"tier2",shared:2,longMode:true,maximum:2n,hints:Uint32Array.of(hot[0],hot[0]+24,hot[0]+26)});
  offer(promoted);
  enterShared(7);
  enterShared(8);
  assert(shared.cpu.counters().tier2Retired>0n);
  assert(shared.cpu.profile().some(e=>e.pc===addr(0,8) && e.cache==="template" && e.retired>0n));
  const inc=addr(0,7)+24n;
  for(let i=0;i<65;i++) {
    shared.cpu.frame[PC]=inc;
    shared.cpu.frame[0]=BigInt(i);
    shared.cpu.frame[4]=input.sp;
    assert.equal(shared.cpu.run(2n),2n);
    assert.equal(shared.cpu.frame[0],BigInt(i+1));
  }
  assert(shared.cpu.profile().some(e=>e.pc===inc && e.cache==="fallback"),JSON.stringify(promoted.starts));
});

test("a bound record needs a complete read and write lease before reusing a stripe", () => {
  const mod=modules[1][1], input=snippet(""), n=61;
  // PUSH RBP, MOV RBP,RSP, load y, write x and z, optionally update y, POP, RET.
  const text=Buffer.alloc(4096,0xcc);
  const entry=i=>input.start+BigInt(48*i);
  for(let i=0;i<n;i++) {
    const row=Buffer.from("554889e5448b4104b80000000089014489410885d274038951045dc3","hex");
    row.writeUInt32LE(1100+i*17,9);
    row.copy(text,i*48);
  }
  const va=input.dataBase, lock=1024n, host=8192n;
  function machine(tier) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory);
    space.tagOffset=2048;
    const cpu=new PagedCpu(mod,{space,maximum:1n,lock,versionedLocks:true,tier,
      warmup:40,follow:"observed",trace:true,deopt:true});
    const bytes=new Uint8Array(memory.buffer);
    bytes.set(text,4096);
    space.map(input.start,4096n,5);
    space.map(va,host,3);
    return {cpu,space,bytes,words:new BigUint64Array(memory.buffer)};
  }
  const jit=machine(1), ref=machine(0);
  const cache=rights=>cacheTranslation(jit.words,256,va,host,rights,lock,0n);
  function check(i,limit=11,offset=0,edx=17) {
    function enter({cpu,words,bytes}) {
      const f=cpu.frame;
      f[PC]=entry(i);
      f[1]=va+BigInt(offset);
      f[2]=BigInt(edx);
      f[4]=input.sp;
      f[5]=0x8000000000000003n;
      words[1535]=entry(0);
      bytes[8196]=i+57;
      const before=words[128];
      const retired=cpu.run(BigInt(limit));
      assert.equal(words[128]&1n,0n);
      return {retired,delta:words[128]-before};
    }
    const result=enter(jit);
    assert.equal(result.retired,enter(ref).retired);
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.bytes.slice(8192,12288),ref.bytes.slice(8192,12288));
    return result;
  }
  cache(3);
  for(let i=0;i<n;i++) check(i);
  // PUSH takes the same physical stripe as the data. Publish it before POP.
  assert.equal(check(0).delta,4n);
  assert(jit.cpu.profile().some(e=>e.cache==="template" && e.retired===11n));
  for(let budget=0;budget<=11;budget++) check(13,budget);
  check(12,10,32,0);
  const {misses}=jit.cpu.counters();
  cache(1);
  check(14);
  const denied=jit.cpu.counters().misses;
  assert(denied>misses);
  cache(3);
  // The first two fields fit. The last one faults after the first write.
  assert.equal(check(51,11,4088).retired,5n);
  assert.equal(jit.cpu.frame[PC],entry(51)+15n);
  assert.equal(jit.cpu.frame[FAULT],va+4096n);
  assert.equal(jit.cpu.frame[STOP],8n);
  assert.equal(jit.cpu.counters().misses,denied+1n);
  // A persistent guard miss replaces only the failing PC.
  cache(1);
  for(let i=0;i<42;i++) check(7);
  assert(jit.cpu.counters().repairs>0n);
  cache(3);
  assert.equal(check(5).delta,4n);

  // A stack write can still invalidate the instruction following PUSH.
  for(const {cpu,space} of [jit,ref]) {
    const alias=va+8192n;
    space.map(alias,4096n,3);
    cpu.frame[PC]=entry(4);
    cpu.frame[1]=va;
    cpu.frame[4]=alias+(entry(4)-input.start)+9n;
    cpu.frame[5]=0xccn;
    assert.equal(cpu.run(11n),2n);
    assert.equal(cpu.frame[PC],entry(4)+2n);
  }
  assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
});

for (const asyncJit of [false,true]) test((asyncJit ? "asynchronous Tier 1" : "synchronous Tier 1") +
  " warms a regular page on the second sweep and respects all short slices", () => {
  const input=snippet(""), compiled=[], n=64, mod=modules[1][1];
  input.bytes=Buffer.alloc(32*n,0xcc);
  for(let i=0;i<n;i++) {
    const row=Buffer.from("b80000000001c28901ffe3","hex");
    row.writeUInt32LE(100+i*7,1);
    row.copy(input.bytes,32*i);
  }
  const options={lock:1024n,versionedLocks:true};
  const obs={tier:1,warmup:48,follow:"observed",deopt:true,...options};
  const jobs=[];
  if (asyncJit) obs.baseline=Object.assign((request,receive)=>{jobs.push({request,receive});},{offload:true});
  const jit=paged(mod,input,{...obs,trace:true,onCompile:x=>compiled.push(x)});
  const ref=paged(mod,input,{...options,tier:0});
  function enter({cpu},i,budget=4,offset=0) {
    const f=cpu.frame;
    f[PC]=input.start+BigInt(i*32);
    f[1]=input.dataBase+BigInt(offset);
    f[3]=input.start+BigInt((i*19+7)%n*32);
    return cpu.run(BigInt(budget));
  }
  function check(i,budget,offset) {
    assert.equal(enter(jit,i,budget,offset),enter(ref,i,budget,offset));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
  }
  for(let i=0;i<n;i++) check(i,4);
  assert.equal(compiled.length,0);
  check(33,4);
  if (asyncJit) {
    assert.equal(jit.cpu.residency().entries,0);
    for(let i=0;i<n;i++) check(i,4);
    assert.equal(jobs.length,1);
    const [{request,receive}]=jobs;
    assert.equal(request.entries.length,n);
    assert.equal(request.entries[0],33*32);
    const result=createPulmuOptimizer(mod)(request);
    assert.equal(result.starts.length,n);
    receive(result);
    check(0,4);
  }
  assert.equal(jit.cpu.residency().entries,n);
  for(let i=0;i<n;i++) check(i,4+(i%11)*4);
  assert.equal(compiled.length,1);
  for(let i=0;i<=51;i++) check(i,i);
  check(n-1,7,4095);
  // Skipping one entry breaks the periodic layout. A lone second
  // visit also cannot promote a group when links are disabled.
  for(const linked of [true,false]) {
    const cold=paged(mod,input,{...obs,linked});
    for(let i=0;i<n;i++) if(!linked||i!==7) enter(cold,i);
    enter(cold,0);
    assert.equal(cold.cpu.residency().entries,0);
  }
  assert.equal(jobs.length,Number(asyncJit));
});

test("independent entries that warm together share a baseline without pulling in a one-off", () => {
  const input=snippet("ffc0 cc ffc1 cc ffc2 cc");
  const compiled=[];
  const {cpu}=paged(modules[1][1],input,{tier:1,warmup:8,trace:true,follow:"observed",
    deopt:true,onCompile:({pc})=>compiled.push(pc)});
  function enter(reg) {
    cpu.frame[PC]=input.start+BigInt(reg*3);
    const before=cpu.frame[reg];
    assert.equal(cpu.run(4n),2n);
    assert.equal(cpu.frame[reg],before+1n);
    assert.equal(cpu.frame[STOP],11n);
  }
  enter(2);
  enter(1);
  enter(1);
  for(let i=0;i<9;i++) enter(0);
  assert.deepEqual(compiled,[input.start]);
  assert.equal(cpu.residency().entries,2);
  const {calls}=cpu.counters();
  enter(1);
  assert.equal(cpu.counters().calls,calls+1n);
  enter(2);
  assert.equal(cpu.counters().calls,calls+1n);
  assert.deepEqual(compiled,[input.start]);
});

test("a shared call loop reuses its stack translation and publishes the stripe on every exit", () => {
  const input=snippet("e802000000 ebf9 ffc0 c3");
  const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,warmup:4,
    follow:"observed",trace:true,deopt:true,lock:1024n,versionedLocks:true}));
  const word=new BigUint64Array(jit.data.buffer,1024,1);
  function match(budget) {
    assert.equal(jit.run(budget),ref.run(budget));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400));
    assert.equal(word[0]&1n,0n);
  }
  match(256n);
  const stamp=word[0];
  match(4096n);
  assert(jit.cpu.counters().retired>=4096n);
  assert(word[0]>stamp && word[0]-stamp<2048n,"avoid a lock per call");
  for(let n=0n;n<70n;n++) match(n);
  for(const vm of [jit,ref]) {
    vm.cpu.frame[PC]=input.entry;
    vm.cpu.frame[4]=input.sp;
    vm.space.map(input.dataBase,98304n,1);
  }
  match(2048n);
  assert.equal(jit.get(STOP),8n);
  assert.equal(jit.get(PC),input.entry);
});

for (const asyncJit of [false,true]) test((asyncJit ? "asynchronous Tier 1" : "a shared baseline") +
  " rejoins a caller on another page and checks its real return PC", () => {
  // Indirect calls cycle through 64 functions, each three instructions.
  const input=snippet("83c001 83e03f 89c2 c1e205 4801da ffd2 ffc1 ebec");
  const main=input.start, base=main+4096n;
  const bytes=Buffer.alloc(8192,0xcc);
  input.bytes.copy(bytes);
  for(let i=0;i<64;i++) {
    const row=Buffer.from("41b8000000004d01c1c3","hex");
    row.writeUInt32LE(i+1,2);
    row.copy(bytes,4096+32*i);
  }
  input.bytes=bytes;
  const jobs=[];
  const baseline=Object.assign((request,receive)=>{jobs.push({request,receive});},{offload:true});
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:48,follow:"observed",trace:true,deopt:true,lock:1024n,versionedLocks:true,
    baseline:asyncJit ? baseline : undefined,
  });
  const f=cpu.frame;
  f[3]=base;
  assert.equal(cpu.run(11n*256n),11n*256n);
  assert.equal(f[PC],main);
  assert.equal(f[1],256n);
  assert.equal(f[9],4n*32n*65n);
  if (asyncJit) {
    // Both pages warm before the caller becomes callable. Even when its
    // module arrives last, the callee can rejoin the caller's continuation.
    const optimize=createPulmuOptimizer(modules[1][1]);
    assert.equal(jobs.length,2);
    for (const {request,receive} of jobs.reverse())
      receive(request.wasm ? {module:new WebAssembly.Module(request.wasm)} : optimize(request));
  }
  const before=cpu.counters().calls;
  assert.equal(cpu.run(11n*256n),11n*256n);
  assert(cpu.counters().calls-before<=2n,"the validated page pair can run as one loop");
  assert.equal(f[PC],main);
  assert.equal(f[1],512n);
  assert.equal(f[4],input.sp);
  const ret=Buffer.alloc(8);
  ret.writeBigUInt64LE(main+1234n);
  f[4]-=8n;
  space.write(f[4],ret);
  f[PC]=base+32n*63n;
  assert.equal(cpu.run(10n),4n);
  assert.equal(f[8],64n);
  assert.equal(f[4],input.sp);
  assert.equal(f[STOP],11n);
  assert.equal(f[PC],main+1235n);
  // Modify the caller through a writable alias of its physical page.
  const alias=input.dataBase+4096n;
  space.map(alias,4096n,3);
  space.write(alias+17n,Buffer.of(0xc6)); // inc esi instead of inc ecx
  f[PC]=main;
  assert.equal(cpu.run(11n*128n),11n*128n);
  assert.equal(f[PC],main);
  assert.equal(f[1],512n);
  assert.equal(f[6],128n);
});

function pathInput(longMode,code) {
  const input=snippet("");
  if (!longMode) {
    input.entry=input.start=0xe8113000n;
    input.dataBase=0x300000n;
    input.sp=input.dataBase+4088n;
  }
  const pages=Math.max(2,...code.map(([offset])=>1+Math.floor(offset/4096)));
  input.bytes=Buffer.alloc(pages*4096,0xcc);
  for (const [offset,hex] of code) input.bytes.write(hex.replaceAll(" ",""),offset,"hex");
  return input;
}

// Compile a single hot entry against immutable snapshots. Rows are
// [byte offset, length in instructions, visits, non-fallthrough votes].
function profiledRegion(mod,longMode,rows,code,edges=[],pairCount=0,options) {
  const input=pathInput(longMode,code);
  const setup={longMode,lock:1024n,versionedLocks:true};
  const request={bytes:input.bytes,maximum:2n,longMode,shared:2,tier:"tier2",hotPath:true,measure:true,
    windows:[{delta:0,length:4096},{delta:4096,length:4096}],edges,pairCount,
    entries:rows.map(([offset])=>offset),
    advice:Uint32Array.from(rows,([,size],i)=>i+size*4096),
    weights:BigUint64Array.from(rows,([,size,n,taken],i)=>
      BigInt(i+n*4096+size*2**26) | (taken===undefined?0n:BigInt(taken)<<35n | BigInt(n)<<49n)),
  };
  const result=createPulmuOptimizer(mod,options)(request);
  function compare({side=0,di=0n,fault=false,fuel=30,control=0x37fn,status=0n,tags=0xffffn,flags,sp=input.sp,images}={}) {
    assert.deepEqual(result.starts,[0n]);
    const pages={promotions:false,observe(_code,_mode,_limit,offer,_shared,at){
      if (at===input.start) offer({...result,starts:[0]});
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
    const ref=paged(mod,input,{...setup,reference:true});
    const initial=jit.cpu.frame.slice();
    // A live join owns a snapshot for every page before the head can
    // run. Prime the other page via its unused INT3 so a short budget
    // may resume there even on the very first trip.
    jit.cpu.frame[PC]=input.start+8191n;
    assert.equal(jit.run(1n),1n);
    initial[2]=4n;
    initial[3]=fault?0n:input.dataBase;
    initial[4]=sp;
    initial[6]=BigInt(side);
    initial[7]=di;
    if(flags!==undefined) writeFlags(initial,flags);
    initial[FCW]=control;
    initial[FSW]=status;
    initial[FTW]=tags;
    if (images) initial.set(images,ST);
    initial.set([0x1234ffaaff009999n,0xfeedfaceaffedeadn,0x1122334455667788n,0x80ff8000100ff001n],26);
    for(let n=0n;n<=BigInt(fuel);++n) {
      for(const vm of [jit,ref]) {
        vm.cpu.frame.set(initial);
        vm.data.fill(0,98304,102400);
      }
      const label=[longMode,side,fault,n].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
    }
    if(!fault) assert(jit.cpu.counters().tier2Retired>0n);
    return jit.cpu.counters();
  }
  return {input,request,result,compare};
}

test("region flag inputs stay in the frame until the first committed definition",()=>{
  for(const wide of [false,true]) for(const memory of [false,true]) {
    // The memory form can fault before retirement. ADC needs the
    // incoming carry even if every other flag is overwritten.
    const make=op=>profiledRegion(modules[1][1],wide,
      [[0,2,1000],[4096,2,1000,999]],
      [[0,op+"01 e9f80f0000"],[4096,"3b3b 0f85f8efffff"]]);
    const add=make(memory?"8303":"83c7"),adc=make(memory?"8313":"83d7");
    assert.equal(add.result.metrics.traceLoops,1);
    assert.equal(adc.result.metrics.traceLoops,1);
    assert(add.result.metrics.flagRecipes>=1);
    assert.equal(adc.result.metrics.frameInputs-add.result.metrics.frameInputs,6);
    for(const {compare} of [add,adc]) for(const flags of [0x202n,0xad7n]) {
      compare({di:0xffffffffn,flags,fuel:15});
      compare({di:0x7fffffffn,flags,fault:true,fuel:8});
    }
  }
});

test("region SSA delays flags across a checked edge and recovers a faulting compare",()=>{
  for(const longMode of [false,true]) for(const prefix of ["","0f92c0","83d600","f9","f5","ffc6","c1e605","d3e6"]) {
    // add edi,1 / jmp next. Optionally read CF into AL, consume it
    // with ADC, preserve one flag or shift by an immediate or by
    // a zero count in CL before a faultable cmp edi,[ebx].
    const end=Buffer.from(prefix+"3b3b0f8500000000","hex");
    end.writeInt32LE(-4096-end.length,end.length-4);
    const code=[[0,"83c701 e9f80f0000"],[4096,end.toString("hex")]];
    const rows=[[0,2,1000],[4096,prefix?3:2,1000,999]];
    const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(result.metrics.traceLoops,1);
    if(!prefix) {
      assert(result.metrics.flagRecipes>=2);
      assert(result.metrics.recoveryOps>0);
    }
    for (const di of [0n,0x7fffffffn,0xffffffffn]) {
      compare({di,fuel:21});
      compare({di,fault:true,fuel:9});
    }
  }
});

test("Tier 2 follows either measured arm of a call-free integer loop on both ISAs",()=>{
  const mod=modules[1][1];
  const code=[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e9e80f0000"],
    [4096,"ffc1 39d1 0f82f6efffff"]];
  for (const longMode of [false,true]) for (const votes of [100,900]) {
    const rows=[[0,2,1000,votes],[4096,3,1000,999],[4,2,1000-votes],[16,2,votes],[80,5,16000]];
    const {result,compare}=profiledRegion(mod,longMode,rows,code);
    assert.equal(result.metrics.blocks,3);
    const a=compare({side:0}), b=compare({side:1});
    assert(votes===100 ? a.tier2Retired>b.tier2Retired : b.tier2Retired>a.tier2Retired);
    compare({fault:true});
    // No guessing on inconsistent counts, ambiguous arms or unrelated hot PCs.
    for(const entry of [[0,2,1000,500],[0,2,1000,1001],[0,2,0]]) {
      assert(profiledRegion(mod,longMode,[entry,...rows.slice(1)],code).result.unsupported);
    }
  }
});

test("a private prefix keeps the original crossing when a borrowed continuation cannot join",()=>{
  const code=[[0,"ff03 e9f90f0000"],[4096,"ffc1 e919f0ffff"],
    [32,"85f6 750c"],[36,"ff03 cc"],[48,"830302 cc"]];
  const rows=[[0,2,1000],[4096,2,1000],[32,2,1000,500],[36,1,500],[48,1,500]];
  for (const longMode of [false,true]) {
    const build=count=>profiledRegion(modules[1][1],longMode,rows,code,[],count);
    // Stopping before a busy internal branch would restore dispatch.
    for (const count of [0,1,3,5,128]) assert(build(count).result.unsupported);
    const {result,compare}=build(2);
    assert.equal(result.metrics?.blocks,2);
    assert.equal(result.metrics.traceLoops,0);
    for (const side of [0,1]) {
      compare({side,fuel:12});
      compare({side,fuel:5,fault:true});
    }
    // An unrelated hot self-contained cycle never visits the nominated peer.
    const other=profiledRegion(modules[1][1],longMode,[[0,2,1000],[4096,1,900],[16,3,1000,999]],
      [[0,"ff03 eb0c"],[16,"ffc1 39d1 72ea"],[4096,"ebfe"]]);
    assert(other.result.unsupported);
  }
});

test("private x87 joins keep only common tags, words and precision checks on both ISAs",()=>{
  // Alternate at the header. The second arm either leaves another
  // exact word or changes FCW before meeting the arithmetic stage.
  for (const longMode of [false,true]) for (const changes of [false,true]) {
    const rows=[[0,2,1000,500],[4096,5,1000,990],[5,3,500],[16,3,500]];
    const code=[[0,"f6c101 750b"],[5,"d9e8 d9e0 e9f20f0000"],
      [16,(changes?"d9e8 d92b":"d9ee d9e0")+" e9e70f0000"],
      [4096,"d8c0 d95b04 ffc1 39d1 0f82f1efffff"]];
    const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(result.metrics?.blocks,4);
    assert.equal(result.metrics.traceLoops,1);
    for(const [control,status] of [[0x7fn,32n],[0x7fn,0x3820n],[0x37fn,0x1020n],[0x7fn,0n]]) {
      const counts=compare({fuel:36,control,status});
      if(!changes && control===0x7fn && status&32n) assert(counts.tier2Retired>300n);
    }
    compare({fuel:18,fault:true,control:0x7fn,status:0x1820n});
  }
});

test("two busy arms close one budget-checked Tier 2 loop without a call on either ISA",()=>{
  // One branch is an instruction longer. A whole-spine budget would
  // miscount the join after the store when entering the long arm.
  const code=[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"90 830302 e9e70f0000"],
    [4096,"ffc1 39d1 0f82f6efffff"],[80,"ebfe"]];
  for (const longMode of [false,true]) {
    const rows=[[0,2,1000,500],[4096,3,1000,990],[4,2,500],[16,3,500],[80,1,12000]];
    const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(result.metrics?.blocks,4);
    assert.equal(result.metrics.traceLoops,1);
    assert.equal(result.metrics.traceCalls,0);
    assert.equal(result.metrics.traceX87,0);
    for (const side of [0,1]) {
      const counters=compare({side,fuel:36});
      assert(counters.tier2Retired>300n);
      compare({side,fuel:10,fault:true});
    }
    // A disconnected cycle and a single supported arm cannot pay
    // for an ambiguous entry. Neither can a missing measured peer.
    assert(profiledRegion(modules[1][1],longMode,rows.filter(r=>r[0]!==4),code).result.unsupported);
    const unrelated=[rows[0],rows[4],...rows.slice(1,4)];
    assert(profiledRegion(modules[1][1],longMode,unrelated,code).result.unsupported);
  }
});

test("a busy loop exits through one checked call block without publishing a second entry",()=>{
  // Both inner arms return to the head. The outer branch falls
  // through to a final store, PUSH and a call into a third page.
  const code=[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"90 830302 e9e70f0000"],
    [4096,"ffc1 39d1 0f82f6efffff"],[4106,"890b 51 e8ee0f0000"]];
  const rows=[[0,2,1000,500],[4096,3,1000,750],[4,2,500],[16,3,500],[4106,3,250]];
  for (const longMode of [false,true]) {
    assert.equal(profiledRegion(modules[1][1],longMode,rows,code).result.metrics.blocks,4);
    const make=(weights,source=code)=>profiledRegion(modules[1][1],longMode,weights,source,[],0,
      {extendExit:true});
    const {result,compare,input}=make(rows);
    assert.equal(result.metrics.blocks,5);
    assert.deepEqual(result.starts,[0n]);
    for (const side of [0,1]) {
      compare({side,fuel:38});
      // PUSH succeeded, but the guest return address touches the
      // unmapped page below the stack. The earlier store must survive.
      compare({side,sp:input.dataBase+(longMode?16n:8n)-1n,fuel:38});
    }
    // Other callers cannot make a cold edge profitable. Even a busy
    // edge must not pay for an entire unobserved suffix or a trap.
    const cold=rows.map(r=>r[0]===4096?[4096,3,1000,990]:r[0]===4106?[4106,3,12000]:r);
    assert.equal(make(cold).result.metrics.blocks,4);
    const big=rows.map(r=>r[0]===4106?[4106,7,12000]:r);
    assert.equal(make(big,[...code,[4106,"90909090 890b 51 e8ea0f0000"]]).result.metrics.blocks,4);
    assert.equal(make(rows,[...code,[4106,"890b 51 cc"]]).result.metrics.blocks,4);
  }
});

test("a second cycle inside a split Tier 2 path resumes at its own block",()=>{
  // The two arms rejoin at different entries of an inner cycle. A
  // branch to its first block must not execute the outer store again.
  const code=[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e908100000"],
    [4096,"ffc1 f6c101 7519"],[4103,"39d1 0f82f1efffff"],[4128,"ffc1 39d1 0f82d6ffffff"]];
  const rows=[[0,2,1000,500],[4096,3,2000,1000],[4,2,500],[16,2,500],
    [4103,2,1000,990],[4128,3,1500,1400]];
  for (const longMode of [false,true]) {
    const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(result.metrics?.blocks,6);
    assert.equal(result.metrics.traceLoops,1);
    assert.equal(result.metrics.traceCalls,0);
    assert.equal(result.metrics.traceX87,0);
    for (const side of [0,1]) {
      compare({side,fuel:32});
      compare({side,fuel:8,fault:true});
    }
  }
});

test("a split callee shares its predicted continuation and checks both guest returns",()=>{
  for(const longMode of [false,true]) {
    const rows=[[0,1,1000],[4096,2,1000,500],[4100,2,500],[4112,2,500],[5,3,1000,995]];
    const code=[[0,"e8fb0f0000 ffc1 39d1 72f5"],[4096,"85f6 750c"],[4100,"ff03 c3"],[4112,"830302 c3"]];
    const closed=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(closed.result.metrics?.blocks,5);
    assert.equal(closed.result.metrics.traceCalls,1);
    assert.equal(closed.result.metrics.traceLoops,1);
    for (const side of [0,1]) {
      closed.compare({side,fuel:36});
      closed.compare({side,fuel:10,fault:true});
      const changed=profiledRegion(modules[1][1],longMode,rows,[...code,[side?4112:4100,"83042406 c3"]]);
      assert.equal(changed.result.metrics.traceLoops,1);
      changed.compare({side,fuel:12});
    }
  }
});

test("a frequent prefix can end before a trap without duplicating an earlier store",()=>{
  for(const longMode of [false,true]) {
    const {result,compare}=profiledRegion(modules[1][1],longMode,[[0,2,1000],[16,2,999]],
      [[0,"ff03 eb0c"],[16,"ff03 0f0b"]]);
    assert.equal(result.metrics.blocks,2);
    compare({fuel:6});
  }
});

test("a Tier 2 path prices individual nested callees and guards actual return addresses",()=>{
  const mod=modules[1][1];
  for(const longMode of [false,true]) {
    const code=[[0,"e80b000000 ffc1 39d1 72f5"],[16,"e80b000000 c3"],[32,"e80b000000 c3"],[48,"ff03 c3"]];
    const rows=[[0,1,900],[16,1,900],[32,1,900],[48,2,900],[37,1,900],[21,1,900],[5,3,900,899]];
    const hot=profiledRegion(mod,longMode,rows,code);
    assert.equal(hot.result.metrics.blocks,7);
    hot.compare({fuel:43});
    const cold=profiledRegion(mod,longMode,rows.map(row=>row[0]===48?[48,2,40]:row),code);
    assert.equal(cold.result.metrics.blocks,3);
    cold.compare({fuel:43});
    // Visiting as frequently as the caller is not sufficient when a
    // particular callee would add a large body for the saved transfers.
    const large=profiledRegion(mod,longMode,rows.map(row=>row[0]===48?[48,52,900]:row),
      [...code,[48,"90".repeat(50)+"ff03c3"]]);
    assert.equal(large.result.metrics.blocks,3);
    large.compare({fuel:70});
    // The guest can overwrite its own return address. Its actual RET
    // must reach the trap one byte beyond the predicted continuation.
    const changed=profiledRegion(mod,longMode,rows,[...code,[48,"ff0424 c3"]]);
    assert.equal(changed.result.metrics.blocks,7);
    changed.compare({fuel:14});
  }
});

const returnPairCode=[[0,"57 56 c3"],[4096,"ff03 c3"],[16,"ffc1 39d1 72ea"]];

test("profiled x87 leaves guard rejoining arms, alternate returns and the caller budget",()=>{
  // PUSH (E)DI / FLD1 / TEST (E)SI / JZ. The longer arm can join
  // FSTP, use its own RET or even change the address on the stack.
  for (const wide of [false,true]) for (const [size,arm] of [
    [3,"d8c0 d913 eb03"],[3,"d8c0 d95b04 c3"],[4,"d8c0 d95b04 ff0424 c3"],
  ]) {
    const code=[[0,"57 d9e8 85f6 7409"],[7,arm],[16,"d95b04 c3"],[4096,"ffc1 cc"]];
    const rows=[[0,4,1000,750],[4096,1,1000],[16,2,750],[7,size,250]];
    const {input,result,compare}=profiledRegion(modules[1][1],wide,rows,code,[],0,{floatArms:true});
    assert.equal(result.metrics?.blocks,4);
    assert.deepEqual(result.starts,[0n]);
    const di=input.start+4096n;
    const options={di,side:1,control:0x7fn,status:32n,fuel:13};
    const long=compare(options), short=compare({...options,side:0});
    assert(long.tier2Retired>0n && short.tier2Retired>0n);
    compare({...options,di:di+1n});
    compare({...options,fault:true});
    // Change the arithmetic precision, status guard or destination
    // tag. On failure, the pushed address and FLD must retire once.
    compare({...options,control:0x37fn});
    compare({...options,status:0x3800n});
    compare({...options,tags:0x3fffn});
  }
});

test("a private path follows consecutive measured returns and guards both committed PCs",()=>{
  for(const longMode of [false,true]) {
    const rows=[[0,3,1000],[4096,2,1000],[16,3,1000,999]];
    const build=edges=>profiledRegion(modules[1][1],longMode,rows,returnPairCode,edges);
    assert.equal(build([]).result.metrics.blocks,2);
    const {result,input,compare}=build([0,4096,4096,16]);
    assert.equal(result.metrics.traceLoops,1);
    assert.equal(result.metrics.traceCalls,0);
    assert.equal(result.metrics.traceX87,0);
    for (const [first,second] of [[4096,16],[32,16],[4096,32]]) {
      compare({side:input.start+BigInt(first),di:input.start+BigInt(second),fuel:35});
    }
    compare({side:input.start+4096n,di:input.start+16n,fault:true,fuel:20});
    // A stale or conflicting destination cannot invent an interior root.
    assert.equal(build([4096,16,4096,128]).result.metrics.blocks,2);
  }
});

test("private inner loops execute the public prefix once, including on short budgets",()=>{
  for(const longMode of [false,true]) {
    const first=[0,"ff03 e9f90f0000"], rows=[[0,2,1000],[4096,3,4000,3000]];
    const tests=[
      [rows,[first,[4096,"ffc1 39d1 72fa"]]],
      [[[0,2,1000],[4096,2,4000],[4104,3,4000,3000]],
        [first,[4096,"ffc1 eb04"],[4104,"ff03 39d1 72f2"]]],
      // The second half and the prefix share a page. Every trip
      // crosses the epoch guard in both directions.
      [[[0,2,1000],[4096,2,4000],[16,2,4000,3000]],
        [first,[4096,"ffc1 e909f0ffff"],[16,"39d1 0f82e80f0000"]]],
    ];
    for(const [counts,code] of tests) {
      const {result,compare}=profiledRegion(modules[1][1],longMode,counts,code);
      assert.equal(result.metrics.traceLoops,1);
      assert.equal(result.metrics.traceCalls,0);
      assert.equal(result.metrics.traceX87,0);
      compare({fuel:26});
    }
    // The preheader has committed a stack write before the fault.
    const fault=profiledRegion(modules[1][1],longMode,
      [[0,2,1000],[4096,2,4000],[4104,3,4000,3000]],
      [[0,"50 e9fa0f0000"],[4096,"ffc1 eb04"],[4104,"ff03 39d1 72f2"]]);
    fault.compare({fault:true,fuel:23});
    fault.compare({fuel:24});
  }
});

test("a private prefix must remove a real handoff without splitting a busy continuation",()=>{
  for (const longMode of [false,true]) {
    // The first four blocks run entirely inside the old module.
    const code=[[0,"eb02"],[4,"eb02"],[8,"eb02"],[12,"ffc1 0f0b"]];
    const rows=[[0,1,1000],[4096,1,1000],[4,1,1000],[8,1,1000],[12,2,1000]];
    const attempt=(rows,code)=>profiledRegion(modules[1][1],longMode,rows,code);
    assert(attempt(rows,code).result.unsupported);
    // This time the prefix reaches the peer, then lands inside an
    // busy continuation. Neither arm is dominant enough to follow.
    assert(attempt([[0,1,1000],[4096,1,1000],[4100,2,2000,1000]],
      [[0,"e9fb0f0000"],[4096,"eb02"],[4100,"ffc1 75fc"]]).result.unsupported);
    // At a real exit before an event, keep all committed work.
    const kept=attempt([[0,1,1000],[4096,2,1000]],
      [[0,"e9fb0f0000"],[4096,"ff03 0f0b"]]);
    assert.equal(kept.result.metrics.traceLoops,0);
    kept.compare({fuel:5});
  }
});

test("temporary x87 cells publish tags only on an unbalanced exit",()=>{
  const mod=modules[1][1];
  const images=Array.from({length:8},(_,i)=>[0xc000000000000000n+BigInt(i),0x4000n-BigInt(i)]).flat();
  for(const wide of [false,true]) {
    // Store a signed zero, keep it and a normal value across a branch.
    // The following store must survive a fault before the second pop.
    const code=[[0,"90 d9ee d9e0 d913 d9e8 e9f20f0000"],
      [4096,"d95304 d907 d95b08 d95b0c d95b10 ffc1 39d1 0f82e8efffff"]];
    const rows=[[0,6,1000],[4096,8,1000,999]];
    const build=frameCells=>profiledRegion(mod,wide,rows,code,[],0,{frameCells});
    const {input,result,compare}=build("transient");
    assert.equal(result.metrics?.traceLoops,1);
    assert(result.metrics.frameOutputs<16);
    assert.notDeepEqual(result.wasm,build(true).result.wasm);
    for (let top=0;top<8;++top) {
      const status=BigInt((top<<11)|32);
      const tags=BigInt(0xffff^(2<<(2*((top+1)&7))));
      const options={di:input.dataBase,status,tags,images,fuel:30};
      compare(options);
      compare({...options,di:0n,fuel:16});
      compare({...options,fault:true,fuel:15});
      // Make the second push fail. The first store remains committed.
      compare({...options,tags:tags^(3n<<BigInt(2*((top+6)&7))),fuel:19});
    }
  }
});

test("temporary x87 cells sample TOP at FNSTSW before a fused pop",()=>{
  for(const wide of [false,true]) {
    // One value crosses the page boundary. FCOMP drops its input,
    // FNSTSW copies the intermediate TOP and FSTP pops again.
    for(const [body,n] of [["d9ee d903 d8da dfe0 ddd9 d91b",6],["dfe0 d91b",2]]) {
      const tail=Buffer.from((body+" ffc1 39d1 0f82 00000000").replaceAll(" ",""),"hex");
      tail.writeInt32LE(-4096-tail.length,tail.length-4);
      const code=[[0,"d9e8 d9e0 e9f70f0000"],[4096,tail.toString("hex")]];
      const rows=[[0,3,1000],[4096,n+3,1000,999]];
      const build=frameCells=>profiledRegion(modules[1][1],wide,rows,code,[],0,{frameCells});
      const {result,compare}=build("transient");
      assert.equal(result.metrics?.traceLoops,1);
      assert.notDeepEqual(result.wasm,build(true).result.wasm);
      for(let top=0;top<8;++top) {
        const status=BigInt((top<<11)|32);
        compare({status,fuel:25});
        compare({status,fault:true,fuel:12});
        compare({status,tags:0xffffn^(3n<<BigInt(2*((top+5)&7))),fuel:16});
      }
    }
  }
});

test("private x87 rotations restore a popped image after any short exit or late fault",()=>{
  for (const longMode of [false,true]) for (const frameCells of [true,"transient"]) {
    // FLD1, FCHS and a forward edge. The first store on the next
    // page commits before the second read. The full-width alternative
    // forces a raw ST consumer before the backedge.
    for (const [body,n] of [["d95304 d907 d95b08 d95b0c",4],["db7b10",1]]) {
      const tail=Buffer.from((body+" ffc1 39d1 0f82 00000000").replaceAll(" ",""),"hex");
      tail.writeInt32LE(-4096-tail.length,tail.length-4);
      const code=[[0,"d9e8 d9e0 e9f70f0000"],[4096,tail.toString("hex")]];
      const rows=[[0,3,1000],[4096,n+3,1000,999]];
      const plain=profiledRegion(modules[1][1],longMode,rows,code).result;
      const {input,result,compare}=profiledRegion(modules[1][1],longMode,rows,code,[],0,{frameCells});
      if(n===4)assert(result.metrics.frameOutputs<plain.metrics.frameOutputs);
      assert.equal(result.metrics?.traceLoops,1);
      // Empty tags do not erase the exact cells visible to FXSAVE.
      // Every cut sees distinct words even if all operands were zero.
      const images=Array.from({length:8},(_,i)=>[0xa913026b7c421d00n+BigInt(i),0x4000n-BigInt(i)]).flat();
      // The compact case cannot contain eight unconditional pairs.
      // A raw consumer requires all eight pairs even on the backedge.
      if (n===4) assert(result.metrics.frameOutputs<16);
      else assert(result.metrics.frameOutputs>=16);
      for (const top of [0,3,7]) {
        const status=BigInt((top<<11)|32);
        compare({di:input.dataBase,status,fuel:42,images});
        if (n===4) compare({di:0n,status,fuel:12,images});
        compare({fault:true,status,fuel:12,images});
      }
    }
  }
});

test("private x87 cells survive expression limits, isolated loads and partial stores",()=>{
  for(const longMode of [false,true]) for (const frameCells of [true,"transient"]) {
    const images=Array.from({length:8},(_,i)=>[0x9801000000000000n+BigInt(i),0x4000n+BigInt(i)]).flat();
    // The first FLD1 has an integer successor. The next group is
    // exactly twelve instructions. Its store begins a fresh group.
    for(const load of ["d9e8","d9eb"]) {
      const head=Buffer.from(load+"8b4304d9e8"+"d9e0".repeat(11)+"d95b04d907d95b08e900000000","hex");
      head.writeInt32LE(4096-head.length,head.length-4);
      const tail=Buffer.from("dd5b10ffc139d10f8200000000","hex");
      tail.writeInt32LE(-4096-tail.length,tail.length-4);
      const {input,result,compare}=profiledRegion(modules[1][1],longMode,
        [[0,18,1000],[4096,4,1000,999]],[[0,head.toString("hex")],[4096,tail.toString("hex")]],[],0,{frameCells});
      assert.equal(result.metrics.traceLoops,1);
      // An isolated FLDPI must retain its full-width constant.
      assert.equal(result.metrics.frameOutputs<16,load==="d9e8");
      for(const top of [0,1,7]){
        const status=BigInt((top<<11)|32);
        compare({di:input.dataBase,status,images,fuel:48});
        compare({di:0n,status,images,fuel:23});
        compare({di:input.dataBase,status,images,fault:true,fuel:23});
      }
    }
  }
});

test("a loop can overwrite one pending x87 word with an exact double and back",()=>{
  for(const longMode of [false,true]) for (const frameCells of [true,"transient"]) {
    // FLD1, FCHS, branch. Store -1 as a double, reload a double,
    // negate it, then pop. The load can fault after the first store.
    // The next trip reuses the same physical cell for a binary32.
    const tail=Buffer.from("dd5b08dd07d9e0dd5b10ffc139d10f8200000000","hex");
    tail.writeInt32LE(-4096-tail.length,tail.length-4);
    const {input,result,compare}=profiledRegion(modules[1][1],longMode,
      [[0,3,1000],[4096,7,1000,999]],
      [[0,"d9e8 d9e0 e9f70f0000"],[4096,tail.toString("hex")]],[],0,{frameCells});
    assert.equal(result.metrics.singleSteps,6);
    assert(result.metrics.frameOutputs<16);
    const images=Array.from({length:8},(_,i)=>[0x8000000000000000n+BigInt(i),0x3fffn+BigInt(i)]).flat();
    for(const top of [0,4,7]) {
      const status=BigInt((top<<11)|32);
      compare({di:input.dataBase+8n,status,images,fuel:41});
      compare({di:input.dataBase+24n,status,images,fuel:25});
      compare({di:0n,status,images,fuel:17});
    }
  }
});

test("private x87 exits preserve physical tags around raw operands and stack holes",()=>{
  for (const longMode of [false,true]) {
    // FLD1, FLDZ, exchange and store. Vary TOP with an isolated
    // zero in ST(2) and two empty cells above it on entry.
    for (const [body,n] of [["d97320 d96320 d95b0c",3],["db7b10",1]]) {
      const end=Buffer.from((body+" ffc1 39d1 0f82 00000000").replaceAll(" ",""),"hex");
      end.writeInt32LE(-4096-end.length,end.length-4);
      const code=[[0,"d9e8 d9ee d9c9 d95b08 e9f20f0000"],[4096,end.toString("hex")]];
      const rows=[[0,5,1000],[4096,n+3,1000,999]];
      const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code,[],0,{frameCells:"transient"});
      assert.equal(result.metrics?.traceLoops,1);
      assert.deepEqual(result.wasm,profiledRegion(modules[1][1],longMode,rows,code).result.wasm);
      for (let top=0;top<8;top++) {
        const status=BigInt((top<<11)|32);
        const tags=BigInt(0xffff^(2<<(2*((top+2)&7))));
        const counts=compare({status,tags,fuel:45});
        assert(counts.tier2Retired>100n);
        compare({status,tags,fault:true,fuel:8});
      }
    }
  }
});

test("call-free private loops admit SIMD or x87 independently on both ISAs",()=>{
  for(const longMode of [false,true]) for(const [ops,count,x87] of [
    ["660ffcc1",1,0], ["d9e8 ddd8",2,2],
  ]) {
    const code=[[0,"85f6 750c"],[4,ops+" e9f30f0000"],[16,"ff03 e9e90f0000"],
      [4096,"ffc1 39d1 0f82f6efffff"]];
    const rows=[[0,2,1000,10],[4096,3,1000,999],[4,count+1,990],[16,2,10]];
    const {result,compare}=profiledRegion(modules[1][1],longMode,rows,code);
    assert.equal(result.metrics.traceLoops,1);
    assert.equal(result.metrics.traceCalls,0);
    assert.equal(result.metrics.traceX87,x87);
    compare({side:0,fuel:37});
    compare({side:1,fuel:37});
  }
});

function profiledPair(longMode,{
  returns=false,directCalls=false,shareCallers=false,trace=true,promotionClock,onTrial,onInstall,defer,spares=22,sampleClock,autoPasses=false,submit,depth,prior,report,subscribe,tagOffset,
  code=returns?returnPairCode:[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e9e80f0000"],
    [4096,"ffc1 39d1 0f82f6efffff"]],
  groups=returns?[[0,16],[0]]:[[0,4,16],[0,10]],
}={}) {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const input=pathInput(longMode,code);
  const bodies=groups.map((labels,i)=>{
    const entries=labels.concat(Array.from({length:Array.isArray(spares)?spares[i]:spares},(_,j)=>256+j));
    const result=optimize({tier:"tier1",bytes:input.bytes.slice(4096*i,4096*i+4096),entries,
      hints:Uint32Array.from(entries),longMode,maximum:2n,shared:2,advice:returns?"returns":true});
    assert(result.module);
    return result;
  });
  const pages={promotions:false,callLoops:true,hotPaths:true,autoPasses,observe(_code,_mode,_limit,offer,_shared,base) {
    offer(bodies[Number((base-input.start)/4096n)]);
    if (subscribe) {
      const channel=subscribe(_code,_mode,_limit,()=>assert.fail("unexpected module"),_shared,base);
      channel.publish();
      return channel;
    }
    return {close(){},publish(){},key:pulmuPageKey(_code,_mode,_limit,_shared).key,prior,report};
  }};
  const jobs=[];
  const baseline=Object.assign((job,receive)=>{
    jobs.push(job);
    if(submit)return submit(job,receive);
    // Keep admission independent of cold WebAssembly compiler startup.
    const result={...optimize(job),compileMs:0.5};
    if (defer) defer(overrides=>receive({...result,...overrides}));
    else receive(result);
    return {cancel(){}};
  },{offload:true,depth});
  const setup={longMode,lock:1024n,versionedLocks:true,tagOffset};
  const jit=paged(mod,input,{...setup,tier:1,warmup:2,trace,follow:"observed",deopt:true,pages,baseline,promotionClock,onTrial,onInstall,sampleClock,directCalls,shareCallers});
  return {jit,input,jobs};
}

test("a sampled CALL and continuation can request an x87 proof without a RET target",t=>{
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  // INC ECX, CALL the other page, and repeat at the caller.
  // Plain Tier 1 counters deliberately omit the RET destination.
  const {jit,input,jobs}=profiledPair(false,{
    autoPasses:true,promotionClock:false,sampleClock:()=>now,
    code:[[0,"41 e8fa0f0000"],[6,"ebf8"],[4096,"d9e8 ddd8 c3"]],
    groups:[[0,6],[0]],
  });
  const f=jit.cpu.frame;
  f[4]=input.sp;
  f[FCW]=0x7fn;
  f[FSW]=32n;
  f[FTW]=65535n;
  let trips=0n;
  while(trips<131072n && !jobs.length) {
    // End the first slice at RET, before the caller's backedge
    // can consume the next CALL inside the same Tier 1 body.
    for(let i=0;i<2048;++i) {
      assert.equal(jit.run(5n),5n);
      assert.equal(jit.run(1n),1n);
    }
    trips+=2048n;
  }
  const job=jobs.find(j=>j.passPlan?.reason==="direct-continuation");
  assert(job);
  assert.equal(job.passPlan.budget,"extended");
  assert.equal(job.edges.length,0);
  assert.equal(jit.run(6n*8192n),6n*8192n);
  assert.equal(f[PC],input.start);
  assert.equal(f[1],trips+8192n);
  assert.equal(f[4],input.sp);
  assert.equal(f[FTW],65535n);
  const path=jit.cpu.profile().find(e=>e.pathTiming?.selection?.reason==="direct-continuation");
  assert(path?.pathTiming.selection.x87);
  assert.equal(path.pathTiming.selection.applied,"path");
  assert.equal(path.pathTiming.quote.extra,0);
  assert.equal(path.retired,6n*8192n);
});

function profiledLeaf(receiveJob,options) {
  // STORE [esp+8], compare, and either return directly or store
  // another word at [esp+12]. The caller pushes its return site and
  // re-enters indirectly. Its jump is outside the proof of the leaf.
  const code=[[0,"d901 d9542408 d9e8 ded9 dfe0 f6c405 7a08 c3"],
    [25,"d9442408 d95c240c c3"],[4096,"56 ffe7"]];
  const page=profiledPair(false,{returns:true,promotionClock:false,
    submit:receiveJob && ((job,receive)=>{
      receiveJob({job,receive});
      return {cancel(){}};
    }),
    sampleClock:()=>performance.now(),autoPasses:true,tagOffset:40960,code,groups:[[0,17,25],[0]],...options});
  const {jit,input}=page;
  cacheTranslation(new BigUint64Array(jit.data.buffer),40960/8,input.dataBase,98304n,3,1024n,0n);
  const f=jit.cpu.frame,head=input.start,site=head+4096n;
  const data=new DataView(jit.data.buffer);
  const stack=input.dataBase+2048n;
  f[1]=input.dataBase+256n;
  f[PC]=site;
  f[4]=stack+4n;
  f[6]=site;
  f[7]=head;
  f[FCW]=0x7fn;
  f[FSW]=32n;
  f[FTW]=65535n;
  data.setUint32(98304+2048,Number(site),true);
  data.setFloat32(98304+256,2,true);
  return page;
}

test("the worker can promote an open x87 entry and return to the actual caller",t=>{
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  const {jit,input,jobs}=profiledLeaf();
  const f=jit.cpu.frame,head=input.start,site=head+4096n;
  const data=new DataView(jit.data.buffer);
  const stack=input.dataBase+2048n;
  for(let i=0;i<2;++i) {
    assert.equal(jit.run(10n*131072n),10n*131072n);
    assert.equal(f[PC],site);
    assert.equal(f[4],stack+4n);
  }
  const path=jit.cpu.profile().find(e=>e.cache==="path" && e.pc===head);
  assert.equal(jobs[0]?.passPlan?.budget,"extended");
  assert.equal(path?.pathTiming.selection.applied,"function");
  assert.equal(path.pathTiming.closed,false);
  assert.equal(jit.run(2n),2n);
  assert.equal(f[PC],head);
  const before=jit.cpu.counters().tier2Retired;
  assert.equal(jit.run(8n),8n);
  assert.equal(f[PC],site);
  assert.equal(f[4],stack+4n);
  assert.equal(jit.cpu.counters().tier2Retired-before,8n);
  assert.equal(jit.run(2n),2n);
  assert.equal(f[PC],head);
  assert.equal(f[4],stack);
  // The other arm sees both a new argument and a changed return PC.
  // Neither the old branch vote nor the RET vote is a guard.
  const other=site+24n;
  data.setUint32(98304+2048,Number(other),true);
  data.setFloat32(98304+256,0.5,true);
  const prior=jit.cpu.counters().tier2Retired;
  assert.equal(jit.run(10n),10n);
  assert.equal(f[PC],other);
  assert.equal(f[4],stack+4n);
  assert.equal(data.getFloat32(98304+2056,true),0.5);
  assert.equal(data.getFloat32(98304+2060,true),0.5);
  assert.equal(jit.cpu.counters().tier2Retired-prior,10n);
});

test("a PE32 entry with two hot returns can win without a caller binding",t=>{
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  const optimize=createPulmuOptimizer(modules[1][1]);
  for(const mode of ["entry","path","stale","late"]) {
    const pending=[];
    const {jit,input}=profiledLeaf(offer=>pending.push(offer));
    const f=jit.cpu.frame,head=input.start,site=head+4096n;
    const data=new DataView(jit.data.buffer);
    f[PC]=head;
    f[4]-=4n;
    data.setFloat32(98304+256,0.5,true);
    assert.equal(jit.run(10n),10n);
    assert.equal(f[PC],site);
    data.setFloat32(98304+256,2,true);
    assert.equal(jit.run(10n*131072n),10n*131072n);
    const independent=pending.find(p=>p.job.passPlan?.budget==="function");
    const path=pending.find(p=>p.job.hotPath);
    assert(independent);
    assert(path);
    const {job,receive}=independent;
    assert.deepEqual(job.entries,[0n]);
    // The decoder can read the 14-byte instruction suffix. No other
    // independently executable window is part of the request.
    assert.deepEqual(job.windows,[{delta:0n,length:4110}]);
    assert.deepEqual(job.edges,[]);
    assert.equal(job.hotPath,undefined);
    const result=optimize(job);
    assert.equal(result.selection?.applied,"function");
    assert.deepEqual(result.starts,[0n]);
    assert.equal(result.selection.facts,51);
    for(const change of [{longMode:true},{entries:[0n,17n]},{hotPath:true},{callLoop:true},
        {edges:[0n,17n]},{atomicEpoch:false},{windows:[...job.windows,...job.windows]}])
      assert(!optimize({...job,...change}).module);
    const deliver=()=>receive({...result,compileMs:0.5});
    const deliverPath=()=>path.receive({...optimize(path.job),compileMs:0.5});
    if (mode==="stale") {
      jit.space.unmap(head);
      deliver();
      assert.equal(jit.run(10n),2n);
      assert.equal(jit.cpu.counters().tier2Retired,0n);
      continue;
    }
    if(mode==="late")assert.equal(jit.run(10n*300000n),10n*300000n);
    if(mode==="path")deliverPath();
    else deliver();
    if(mode!=="late") {
      assert.equal(jit.run(100n),100n);
      const trial=jit.cpu.profile().find(e=>e.pc===head && e.cache==="path");
      assert.equal(trial?.pathTiming.selection.budget,mode==="entry"?"function":"extended");
      if(mode==="path")deliver();
      else deliverPath();
    }
    assert.equal(jit.run(10n*4096n),10n*4096n);
    const trials=jit.cpu.profile().filter(e=>e.cache==="path" && e.pc===head);
    assert.equal(trials.length,Number(mode!=="late"));
    const transfer=jit.cpu.transfers();
    assert.equal(transfer.passFunctionRequested,1);
    assert.equal(transfer.passFunctionResponses,1);
    assert.equal(transfer.passFunctionPrepared,1);
    assert.equal(transfer.passFunctionWorkerMs,0.5);
    assert.equal(transfer.passFunctionLinked,Number(mode==="entry"));
    assert.equal(transfer.passFunctionLate,Number(mode==="late"));
    assert.equal(transfer.passFunctionSuperseded,Number(mode==="path"));
    if(mode==="late") {
      assert.equal(jit.cpu.counters().tier2Retired,0n);
      continue;
    }
    const [trial]=trials;
    assert.equal(trial.pathTiming.selection.budget,mode==="entry"?"function":"extended");
    assert.equal(trial.pathTiming.selection.applied,"function");
    assert.equal(f[PC],site);
    const before=jit.cpu.counters().tier2Retired;
    data.setFloat32(98304+256,0.5,true);
    assert.equal(jit.run(12n),12n);
    assert.equal(jit.cpu.counters().tier2Retired-before,10n);
    assert.equal(f[PC],site);
    assert.equal(data.getFloat32(98304+2060,true),0.5);
    const completed=jit.cpu.profile().find(e=>e.cache==="path" && e.pc===head);
    const arms=completed.functionPaths.arms;
    assert.equal(arms.length,2);
    assert.equal(arms.find(([steps])=>steps===10)[1],1);
    assert(arms.find(([steps])=>steps===8)[1]>0);
    assert.equal(completed.functionCommits,arms[0][1]+arms[1][1]);
    // An interior public label is still the same Tier 1 RET.
    f[4]-=4n;
    f[PC]=head+17n;
    const previous=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(1n),1n);
    assert.equal(jit.cpu.counters().tier2Retired,previous);
    assert.equal(f[PC],site);
  }
});

test("a slower standalone x87 function restores only its public Tier 1 entry",t=>{
  let wall=0;
  t.mock.method(performance,"now",()=>wall+=0.005);
  const optimize=createPulmuOptimizer(modules[1][1]);
  for(const slow of [true,false]) {
    let now=0,dt=0.05;
    const reports=[],pending=[];
    const {jit,input}=profiledLeaf(offer=>pending.push(offer),{
      promotionClock:()=>now+=dt,report:row=>reports.push(row),
    });
    const head=input.start,site=head+4096n, f=jit.cpu.frame;
    const data=new DataView(jit.data.buffer);
    f[PC]=head;
    f[4]-=4n;
    data.setFloat32(98304+256,0.5,true);
    assert.equal(jit.run(10n),10n);
    data.setFloat32(98304+256,2,true);
    assert.equal(jit.run(10n*131072n),10n*131072n);
    const bid=pending.find(p=>p.job.passPlan?.budget==="function");
    assert(bid);
    bid.receive({...optimize(bid.job),compileMs:0.5});
    dt=slow?1:0.001;
    for(let i=0;i<32;++i)assert.equal(jit.run(15000n),15000n);
    assert.equal(f[PC],site);
    const [row]=reports;
    assert.equal(reports.length,1);
    assert.equal(row.budget,"function");
    assert.equal(row.reason,slow?"slower":"trial");
    assert.equal(row.pages.length,1);
    assert.equal(row.pc,row.peer);
    assert.equal(row.before<row.after,slow);
    assert(row.work>=8192);
    const before=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(10000n),10000n);
    assert.equal(jit.cpu.counters().tier2Retired-before,slow?0n:8000n);
    assert.equal(f[PC],site);
    assert.equal(jit.cpu.profile().filter(row=>row.pc===head && row.cache==="fallback").length,Number(slow));
  }
});

test("one direct-call instance serves simultaneous and later dispatch roots only after their own crossing",()=>{
  const optimize=createPulmuOptimizer(modules[1][1]);
  for(const longMode of [false,true])for(const mode of ["pending","linked","stale","wrong","quiet"]) {
    const pending=[],installed=[],shareCallers=true;
    const {jit,input}=profiledPair(longMode,{returns:true,directCalls:"values",shareCallers,autoPasses:true,
      trace:mode!=="quiet",promotionClock:false,sampleClock:()=>1,
      onInstall({tier,base,starts}) {
        if(tier===2)installed.push(...starts.map(at=>base+BigInt(at)));
      },
      submit(job,receive){if(job.directCalls)pending.push({job,receive});return {cancel(){}};},
      // EBX selects one of two incoming PCs. Each complete trip takes
      // nine steps. The CALL, callee and result branch are identical.
      code:[[0,"eb02 cccc b929000000 e8f20f0000 85c0 0f85ea1f0000 cc"],
        [4096,"8d4101 c3"],[8192,"85db 0f84f8dfffff e9f7dfffff"]],
      groups:[[0,4,14],[0],[0,8]]});
    const {frame}=jit.cpu,first=input.start,second=first+4n;
    const select=other=>{
      frame[3]=other?1n:0n;
      frame[PC]=other?second:first;
    };
    const run=trips=>{
      const pc=frame[PC],steps=trips*9n;
      assert.equal(jit.run(steps),steps);
      assert.equal(frame[PC],pc);
      assert.equal(frame[4],input.sp);
      assert.equal(frame[0],42n);
    };
    select(false);
    run(131072n);
    assert.equal(pending.length,1,mode);
    const [{job,receive}]=pending;
    assert.equal(job.callRoots,2);
    const result=optimize(mode==="wrong"?{...job,callRoots:undefined}:job);
    assert(result.module);
    if(mode==="pending") {
      select(true);
      run(131072n);
      assert.equal(pending.length,1);
    }
    receive({...result,compileMs:0.1});
    select(false);
    run(512n);
    const rows=()=>jit.cpu.profile().filter(e=>e.callGroup);
    if(mode==="wrong") {
      assert.equal(rows().length,0);
      continue;
    }
    if(mode!=="quiet") {
      const [original]=rows();
      assert.equal(original.pc,first);
      assert.equal(original.callGroup.direct,512);
      assert.equal(original.callGroup.resumed,512);
      if(mode!=="pending")assert.equal(jit.cpu.transfers().passCallsLinked,1);
    }
    select(true);
    if(mode==="stale") {
      jit.space.unmap(first+4096n);
      jit.cpu.invalidate();
      assert.equal(jit.run(10n),2n);
      assert.equal(frame[STOP],10n);
      assert.equal(frame[PC],first+4096n);
      assert.equal(frame[FAULT],first+4096n);
      assert.equal(jit.cpu.transfers().passCallsReused,0);
      continue;
    }
    if(mode!=="pending") run(131072n);
    assert.equal(pending.length,1,mode);
    const old=jit.cpu.counters().tier2Retired;
    run(512n);
    assert.deepEqual(installed,[first,second],mode);
    if(mode==="quiet") {
      assert.equal(job.countPasses,false);
      continue;
    }
    assert.equal(jit.cpu.counters().tier2Retired-old,512n*6n,mode);
    const [a,b]=rows();
    assert.equal(rows().length,2);
    assert.equal(a.pc,first);
    assert.equal(b.pc,second);
    assert.equal(a.bodyId,b.bodyId);
    assert.equal(a.links,2);
    assert.equal(a.callGroup.direct,512);
    assert.equal(b.callGroup.direct,512);
    assert.equal(b.callGroup.resumed,512);
    const counters=jit.cpu.transfers();
    assert.equal(counters.passCallsLinked,2);
    assert.equal(counters.passCallsReused,1);
    assert.equal(counters.passCallsBytes,result.wasmBytes);
    // Changing or suspending one entry cannot debit the other.
    select(false);
    run(17n);
    assert.deepEqual(rows().map(e=>e.callGroup.direct),[529,512]);
  }
});

test("live senders on different pages share one leaf and depend on all three code windows",()=>{
  const optimize=createPulmuOptimizer(modules[1][1]);
  for(const longMode of [false,true])for(const directCalls of ["values","live","budget","exit"])for(const invalidate of ["queued","linked"]) {
    const pending=[];
    const {jit,input}=profiledPair(longMode,{returns:true,directCalls,autoPasses:true,
      promotionClock:false,sampleClock:()=>1,
      submit(job,receive){if(job.directCalls)pending.push({job,receive});return {cancel(){}};},
      // The same LEA and RET consume two different arguments. Each
      // TEST has its own branch, always reaching the other caller.
      code:[[0,"b929000000 e8f60f0000 85c0 0f85ee1f0000 cc"],
        [4096,"8d4101 c3"],[8192,"b9ffffffff e8f6efffff 85c0 0f84eedfffff cc"]],
      groups:[[0,10],[0],[0,10]]});
    const {frame}=jit.cpu,first=input.start,target=first+4096n,second=target+4096n;
    const run=trips=>{
      const n=12n*trips;
      assert.equal(jit.run(n),n);
      assert.equal(frame[PC],first);
      assert.equal(frame[4],input.sp);
      assert.equal(frame[0],0n);
    };
    run(131072n);
    assert.equal(pending.length,1);
    const [{job,receive}]=pending;
    assert.deepEqual(new Set(job.entries),new Set([0n,-4096n,4096n]));
    assert.equal(job.entries[0],0n);
    const result=optimize(job);
    assert(result.module);
    const unmap=()=>{
      jit.space.unmap(second);
      jit.cpu.invalidate();
    };
    if(invalidate==="queued")unmap();
    receive({...result,compileMs:0.5});
    if(invalidate==="linked") {
      const prior=jit.cpu.counters().tier2Retired;
      run(1024n);
      assert.equal(jit.cpu.counters().tier2Retired-prior,12n*1024n);
      const hits=jit.cpu.profile().filter(r=>r.callGroup);
      assert.deepEqual(new Set(hits.map(r=>r.pc)),new Set([first,second]));
      assert.equal(hits.length,2);
      assert.equal(hits[0].bodyId,hits[1].bodyId);
      for(const hit of hits) {
        assert.equal(hit.links,2);
        assert.equal(hit.callGroup.target,String(target));
        assert.equal(hit.callGroup.policy,directCalls);
        assert.equal(hit.callGroup.site,String(hit.pc+10n));
        assert.equal(hit.callGroup.direct,1024);
        assert.equal(hit.callGroup.resumed,1024);
      }
      unmap();
    }
    // Run the still valid sender, then fault fetching the other page.
    const prior=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(12n),6n);
    assert.equal(frame[PC],second);
    assert.equal(frame[FAULT],second);
    assert.equal(frame[STOP],10n);
    assert.equal(frame[0],42n);
    assert.equal(frame[4],input.sp);
    assert.equal(jit.cpu.counters().tier2Retired,prior);
    assert.equal(jit.cpu.transfers().passCallsLinked,invalidate==="queued"?0:2);
  }
});

test("live call groups bind observed callers through the worker and preserve both external entries", {timeout:30000}, async t=>{
  const source=pulmuRunnerSources(new Uint8Array())["pulmu-compiler-worker.js"];
  const worker=new Worker(
    'const {parentPort}=require("node:worker_threads");'+
    'globalThis.postMessage=value=>parentPort.postMessage(value);'+
    'parentPort.on("message",data=>globalThis.onmessage({data}));\n'+source,
    {eval:true,execArgv:[]});
  t.after(()=>worker.terminate());
  async function submit(data) {
    const answer=once(worker,"message");
    worker.postMessage(data);
    const [reply]=await answer;
    assert.equal(reply.error,undefined);
    return reply;
  }
  await submit({kind:"pulmuInit",ready:true,module:modules[1][1]});
  for(const longMode of [false,true])for(const mode of ["call","return","values","budget","exit","wrong","stale","disabled","prefix"]) {
    const prefix=mode==="prefix",offset=prefix?4n:0n,cycle=prefix?8n:7n;
    const directCalls=prefix?"values":mode==="disabled"?false:mode==="wrong" || mode==="stale"?"return":mode;
    const pending=[];
    const broker=createPulmuBaselineBroker((job,receive)=>{
      pending.push({job,receive});
      return {cancel(){}};
    },(_,reply)=>client.receive(reply));
    const port={};
    const client=createPulmuBaselineClient((data,transfer)=>
      broker.handle(port,structuredClone(data,{transfer})));
    const {jit,input}=profiledPair(longMode,{returns:true,directCalls,autoPasses:true,
      submit:client,promotionClock:false,sampleClock:()=>1,
      // The backedge uses a third module so the caller is a real dispatch start.
      code:[[0,prefix?"eb02 cccc b929000000 e8f20f0000 85c0 0f85ea1f0000 cc":"b929000000 e8f60f0000 85c0 0f85ee1f0000 cc"],[4096,"8d4101 c3"],
        [8192,"e9fbdfffff"]],groups:[prefix?[0,4,14]:[0,10],[0],[0]]});
    const f=jit.cpu.frame;
    assert.equal(jit.run(cycle*131072n),cycle*131072n);
    assert.equal(f[PC],input.start);
    const calls=pending.filter(t=>t.job.directCalls);
    if(!directCalls) {
      assert.equal(calls.length,0);
      continue;
    }
    assert.equal(calls.length,1,longMode+"/"+mode);
    const [{job,receive}]=calls;
    assert.equal(job.directCalls,directCalls);
    assert(job.key.includes((prefix?"/calls-v2-":"/calls-v1-")+directCalls+"/count/"));
    assert.deepEqual(job.entries,prefix?[0n,-4096n,-4092n]:[0n,-4096n]);
    assert.equal(!!job.callPrefix,prefix);
    const result=await submit({...job,directCalls:mode==="wrong"?"call":directCalls});
    assert(result.module);
    assert.deepEqual(result.starts,[0n,-4096n,-4086n+offset]);
    if(mode==="stale") {
      jit.space.unmap(input.start+4096n);
      jit.space.map(input.start+4096n,12288n,5);
      jit.cpu.invalidate();
    }
    receive({...result,compileMs:0.5});
    const before=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(cycle*1024n),cycle*1024n);
    assert.equal(f[PC],input.start);
    assert.equal(f[4],input.sp);
    assert.equal(f[0],42n);
    const hits=jit.cpu.profile().filter(e=>e.callGroup);
    if(mode==="stale" || mode==="wrong"){
      assert.equal(hits.length,0);
      continue;
    }
    assert.equal(hits.length,1);
    const [hit]=hits;
    assert.equal(hit.pc,input.start);
    assert.equal(hit.callGroup.policy,directCalls);
    assert.equal(hit.callGroup.target,String(input.start+4096n));
    assert.equal(hit.callGroup.site,String(input.start+10n+offset));
    if(prefix)assert.equal(hit.callGroup.via,String(input.start+4n));
    assert.equal(hit.callGroup.direct,1024);
    assert.equal(hit.callGroup.resumed,mode==="call"?0:1024);
    assert.equal(jit.cpu.counters().tier2Retired-before,BigInt(prefix?7:mode==="call"?4:6)*1024n);
    // Two short slices enter via the original target and post-call PC.
    const beforeCall=prefix?3n:2n;
    assert.equal(jit.run(beforeCall),beforeCall);
    assert.equal(f[PC],input.start+4096n);
    const old=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(2n),2n);
    assert.equal(f[PC],input.start+10n+offset);
    assert.equal(jit.run(2n),2n);
    assert.equal(jit.cpu.counters().tier2Retired,old);
  }
});

test("automatic path requests reach the compiler worker and only their own budget can install", {timeout:30000}, async t=>{
  const source=pulmuRunnerSources(new Uint8Array())["pulmu-compiler-worker.js"];
  const worker=new Worker(
    'const {parentPort}=require("node:worker_threads");'+
    'globalThis.postMessage=value=>parentPort.postMessage(value);'+
    'parentPort.on("message",data=>globalThis.onmessage({data}));\n'+source,
    {eval:true,execArgv:[]});
  t.after(()=>worker.terminate());
  async function submit(data) {
    const answer=once(worker,"message");
    worker.postMessage(data);
    const [row]=await answer;
    assert.equal(row.error,undefined);
    return row;
  }
  assert.equal((await submit({kind:"pulmuInit",ready:true,module:modules[1][1]})).kind,"pulmuCompilerReady");
  for(const wrong of [true,false]) for(const longMode of [false,true]) {
    let request,finish;
    const broker=createPulmuBaselineBroker((job,receive)=>{
      request=job;
      finish=receive;
      return {cancel(){}};
    },(_,reply)=>baseline.receive(reply));
    const port={};
    const baseline=createPulmuBaselineClient((data,transfer)=>
      broker.handle(port,structuredClone(data,{transfer})));
    const {jit,input}=profiledPair(longMode,{autoPasses:true,submit:baseline,
      sampleClock:()=>2,promotionClock:false});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    const trips=131072n;
    assert.equal(jit.run(trips*7n),trips*7n);
    assert.equal(request.passPlan.budget,"path");
    assert.equal(request.queueTime,true);
    const plan=wrong ? {...request.passPlan,budget:longMode?"path":"bounded"} : request.passPlan;
    // Exercise both a stale manual module without the section and
    // a valid module compiled under a different analysis budget.
    const result=await submit({...request,passPlan:wrong && longMode ? undefined : plan});
    assert(result.module);
    assert.equal(result.selection?.applied,wrong && longMode ? undefined : "path");
    if(result.selection) assert.equal(result.selection.x87,false);
    finish({...result,compileMs:0.5});
    assert.equal(jit.run(7n*4096n),7n*4096n);
    assert.equal(f[PC],input.start);
    assert.equal(jit.cpu.transfers().pathInstalled,Number(!wrong));
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(trips)+4096);
    const path=jit.cpu.profile().find(e=>e.cache==="path");
    if(wrong) assert.equal(path,undefined);
    else {
      assert.deepEqual(path.pathTiming.selection,result.selection);
      assert(jit.cpu.counters().tier2Retired>0n);
    }
  }
});

test("a private self loop uses its own T1 observations and installs only a proven body",()=>{
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  for(const mode of ["enabled","auto","disabled","stale","unsupported","auto-unsupported"]) {
    const autoPasses=mode.startsWith("auto"),unsupported=mode.endsWith("unsupported");
    const code="488b06 480107 8b4f04 410fbf044a 0f57c0 f30f2ac0 f30f59c1 f30f1103 4883c304 83ed01 75da";
    const input=pathInput(true,[[0,unsupported?code.replace("59c1","5ec1"):code]]);
    input.data=Buffer.alloc(3*4096);
    input.data.writeBigUInt64LE(1n<<32n,8);
    for(let i=0;i<80;i++)input.data.writeInt16LE(i-3,4096+2*i);
    const result=optimize({tier:"tier1",bytes:input.bytes.slice(0,4096),entries:[0],hints:Uint32Array.of(0),
      longMode:true,maximum:2n,shared:2,advice:"returns"});
    assert.deepEqual(result.starts,[0]);
    const pages={promotions:false,callLoops:true,hotPaths:true,autoPasses,observe(_code,_mode,_limit,offer,_shared,base) {
      if(base===input.start)offer(result);
      return {close(){},publish(){}};
    }};
    const pending=[];
    const baseline=Object.assign((job,receive)=>{
      pending.push({job,receive});
      return {cancel(){}};
    },{offload:true});
    let clock=2;
    const setup={longMode:true,lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...setup,tagOffset:2560,tier:1,warmup:2,trace:true,sampleClock:()=>clock,promotionClock:false,
      promoteAfter:32,follow:"observed",deopt:true,pages,baseline,loopBodies:!autoPasses && mode!=="disabled"});
    const ref=paged(mod,input,{...setup,reference:true});
    const regs=jit.cpu.frame;
    regs[5]=80n;
    regs[7]=input.dataBase;
    regs[6]=input.dataBase+8n;
    regs[10]=input.dataBase+4096n;
    regs[3]=input.dataBase+8192n;
    regs[MXCSR]=0x1fa0n;
    regs[XMM+2]=0x38000000n;
    ref.cpu.frame.set(regs);
    function compare() {
      for(const vm of [jit,ref])assert.equal(vm.run(176n),176n);
      assert.deepEqual(regs,ref.cpu.frame,mode);
      assert.deepEqual(jit.data.subarray(98304,98320),ref.data.subarray(98304,98320));
      assert.deepEqual(jit.data.subarray(81920,82240),ref.data.subarray(81920,82240));
    }
    compare();
    if(mode==="disabled") {
      assert.equal(pending.length,0);
      continue;
    }
    assert.equal(pending.length,1,mode);
    const [{job,receive}]=pending;
    assert.equal(job.loopBody,true);
    assert.deepEqual(job.entries,[0n]);
    // The atomic code epoch splits this fixture into smaller slices.
    // Price the hot prefix seen at submission, never future visits.
    const observed=autoPasses ? 10 : 16;
    assert.equal(Number(job.weights[0]>>12n&16383n),observed,mode);
    assert.equal(Number(job.weights[0]>>35n&16383n),observed,mode);
    const candidate=optimize(job);
    assert.equal(!!candidate.module,!unsupported);
    if(autoPasses) {
      assert.equal(job.passPlan.budget,"loop");
      assert.equal(job.queueTime,true);
      assert.equal(candidate.selection?.applied,unsupported?undefined:"window");
    }
    clock=3;
    if(mode==="stale")jit.space.unmap(input.start);
    receive(candidate);
    assert.equal(jit.run(0n),0n);
    const traces=()=>jit.cpu.profile({}).filter(e=>e.cache==="loop");
    if(mode!=="enabled" && mode!=="auto") {
      assert.equal(traces().length,0,mode);
      if(unsupported)compare();
      continue;
    }
    const [before]=traces();
    const resumed=jit.cpu.transfers().budgetRetired;
    assert.equal(before.calls,0n);
    assert.equal(before.pathTiming.selection?.applied,autoPasses?"window":undefined);
    assert.equal(before.functionCommits,autoPasses?0:undefined);
    assert.equal(before.pathTiming.requestedMs,2);
    assert.equal(before.pathTiming.installedMs,3);
    assert.equal(before.pathTiming.firstMs,undefined);
    clock=9;
    compare();
    const [after]=traces();
    // Five 11-instruction trips fit before each required epoch
    // check. All 16 still execute in Tier 2, including the last one.
    assert.equal(after.calls,autoPasses ? 4n : 1n,mode);
    // Without permission tags the whole budget retires in the
    // precise body. No specialized iteration can commit yet.
    assert.equal(after.functionCommits,autoPasses?0:undefined);
    assert.equal(after.retired,176n);
    assert.equal(after.shortBudget,0n);
    assert.equal(jit.cpu.transfers().pollRestarts,autoPasses?3:0);
    assert.equal(jit.cpu.transfers().budgetRetired-resumed,0);
    assert.equal(after.pathTiming.firstMs,9);
    if (autoPasses) {
      const words=new BigUint64Array(jit.data.buffer);
      for (let i=0;i<3;i++)
        cacheTranslation(words,jit.space.tagOffset/8,input.dataBase+BigInt(i*4096),
          BigInt(98304-i*8192),3,1024n,0n);
      compare();
      assert.equal(traces()[0].functionCommits,16);
      assert.equal(traces()[0].retired,352n);
      words.fill(0n,jit.space.tagOffset/8,jit.space.tagOffset/8+64);
      compare();
      assert.equal(traces()[0].functionCommits,16);
      assert.equal(traces()[0].retired,528n);
    }
    assert.equal(pending.length,1);
  }
});

test("traced paths separate installation from the first useful call at the same PC",()=>{
  for (const longMode of [false,true]) {
    const pending=[];
    let clock=0;
    const {jit,input}=profiledPair(longMode,{
      promotionClock:false,sampleClock:()=>clock,
      code:[[0,"ffc0 e9f90f0000"],[4096,"ff03 e9f90f0000"],[8192,"ffc1 e9f9dfffff"]],
      groups:[[0],[0],[0]],defer:deliver=>pending.push(deliver),
    });
    jit.cpu.frame[3]=input.dataBase;
    // End a slice when only the prefix has enough observations.
    // If all three edges arrive together there is only one job.
    let left=131072n;
    for(; left && !pending.length; left-=1024n)
      assert.equal(jit.run(6n*1024n),6n*1024n);
    assert.equal(pending.length,1);
    for(; left && pending.length<2; left-=1024n)
      assert.equal(jit.run(6n*1024n),6n*1024n);
    assert.equal(pending.length,2);
    const paths=()=>jit.cpu.profile().filter(e=>e.cache==="path");
    clock=3;
    pending[0]();
    assert.equal(jit.run(0n),0n);
    assert.equal(paths().length,0);
    const [installed]=jit.cpu.profile({}).filter(e=>e.cache==="path");
    assert.equal(installed.calls,0n);
    assert.equal(installed.pathTiming.installedMs,3);
    assert.equal(installed.pathTiming.firstMs,undefined);
    clock=5;
    assert.equal(jit.run(6n*2048n),6n*2048n);
    assert.equal(paths().length,1);
    clock=7;
    pending[1]();
    assert.equal(jit.run(0n),0n);
    clock=11;
    assert.equal(jit.run(6n*2048n),6n*2048n);
    clock=19;
    assert.equal(jit.run(6n*2048n),6n*2048n);
    const entries=paths();
    assert.equal(entries[0].pc,entries[1].pc);
    assert.deepEqual(entries.map(({pathTiming:p})=>[p.installedMs,p.firstMs,p.blocks.length]),
      [[3,5,2],[7,11,3]]);
  }
});

test("an unrelated loop in the same two baselines survives worker contention",()=>{
  for(const longMode of [false,true]) for(const reverse of [false,true]) {
    const pending=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      promotionClock:false,
      // Distinct two-page loops, identical owners. Once the second
      // nomination is blocked, no more guest instructions run until
      // the worker has had a chance to accept it.
      code:[[0,"ffc0 e9f90f0000"],[16,"ffc2 e9f90f0000"],
        [4096,"ffc1 e9f9efffff"],[4112,"ffc6 e9f9efffff"]],
      groups:[[0,16],[0,16]],defer:deliver=>pending.push(deliver),
    });
    const frame=jit.cpu.frame;
    frame[0]=frame[1]=frame[2]=frame[6]=0n;
    const pcs=reverse?[16n,0n]:[0n,16n];
    const n=131072n;
    for(const pc of pcs) {
      frame[PC]=input.start+pc;
      assert.equal(jit.run(4n*n),4n*n);
      assert.equal(frame[PC],input.start+pc);
      assert.equal(jobs.length,1);
    }
    pending.shift()();
    assert.equal(jit.run(0n),0n);
    assert.equal(jobs.length,2);
    pending.shift()();
    assert.equal(jit.run(0n),0n);
    assert.equal(jit.cpu.transfers().pathInstalled,2);
    for(const pc of pcs) {
      const before=jit.cpu.counters().tier2Retired;
      frame[PC]=input.start+pc;
      assert.equal(jit.run(4n*8192n),4n*8192n);
      assert(jit.cpu.counters().tier2Retired-before>=4n*8192n-8n);
    }
    for(const r of [0,1,2,6]) assert.equal(frame[r],n+8192n);
    assert.equal(jobs.length,2);
  }
});

test("a stable path survives a competing Tier 1 merge on either side of delivery",()=>{
  for (const longMode of [false,true]) for (const head of [0n,4096n])
  for (const order of ["wait","reject","late","early","forget"]) {
    const pending=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      promotionClock:false, spares:[22,22,0],
      // Loop 0 spans two large baselines. Loop 16 shares one of them
      // but its other half fits into a small Tier 1 extension.
      code:[[0,"ffc0 e9f90f0000"],[16,"ffc2 e9f91f0000"],
        [4096,"ffc1 e9f9efffff"],[8208,"ffc6 e9f9dfffff"]],
      groups:[[0,16],[0],[16]],defer:deliver=>pending.push(deliver),
    });
    const f=jit.cpu.frame;
    f[0]=f[1]=f[2]=f[6]=0n;
    // Keep the extension below the path's visit floor so that
    // moving an owner cannot increase the selected root count.
    const n=262144n,extension=32768n;
    const run=pc=>{
      f[PC]=input.start+pc;
      const count=pc===16n?extension:n;
      assert.equal(jit.run(4n*count),4n*count);
      assert.equal(f[PC],input.start+pc);
    };
    const flush=()=>assert.equal(jit.run(0n),0n);
    if(order==="early" || order==="late") {
      run(head);
      run(16n);
      assert.deepEqual(jobs.map(j=>j.tier),["tier2","tier1"]);
      // If Tier 1 wins, reject the stale worker answer and reissue
      // against the new baseline, even when the labels are identical.
      pending[order==="early"?0:1]();
      flush();
      pending[order==="early"?1:0]();
      flush();
      assert.equal(jobs.length,order==="early"?2:3,order);
      if(order==="late") {
        assert.equal(jit.cpu.transfers().pathInstalled,0);
        pending[2]();
        flush();
      }
    } else {
      run(16n);
      run(head);
      assert.deepEqual(jobs.map(j=>j.tier),["tier1"]);
      if(order==="forget")jit.space.unmap(input.start+4096n);
      pending[0](order==="reject"?{module:null}:undefined);
      flush();
      if(order==="forget") {
        assert.equal(jobs.length,1);
        assert.equal(jit.cpu.transfers().pathInstalled,0);
        continue;
      }
      assert.equal(jobs.length,2,order);
      assert.equal(jobs[1].tier,"tier2");
      pending[1]();
      flush();
    }
    assert.equal(jit.cpu.transfers().pathInstalled,1,order);
    f[PC]=input.start;
    const before=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(4n*8192n),4n*8192n);
    assert(jit.cpu.counters().tier2Retired-before>=4n*8192n-8n,order);
    assert.deepEqual([f[0],f[1],f[2],f[6]],[n+8192n,n+8192n,extension,extension]);
  }
});

test("a growing handoff chooses the same three-owner loop in either order",t=>{
  // The two requests have fixed worker costs. Control the caller's
  // synchronous analysis time too, including an overpriced prefix.
  let now=0,step=0.005;
  t.mock.method(performance,"now",()=>now+=step);
  for (const autoPasses of [false,true]) for (const longMode of [false,true]) for (const order of ["prefix","loop","reverse","invalidate","expensive"]) {
    const expensive=order==="expensive";
    if(expensive && !autoPasses) continue;
    const pending=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      autoPasses,promotionClock:false,
      // No direct calls. Each page owns one independent block.
      code:[[0,"ffc0 e9f90f0000"],[4096,"ff03 e9f90f0000"],[8192,"ffc1 e9f9dfffff"]],
      groups:[[0],[0],[0]], defer:deliver=>pending.push(deliver),
    });
    const frame=jit.cpu.frame, data=new DataView(jit.data.buffer);
    frame[3]=input.dataBase;
    let done=0n;
    function run(n) {
      assert.equal(jit.run(6n*n),6n*n);
      done+=n;
      assert.equal(frame[0],done);
      assert.equal(frame[1],done);
      assert.equal(data.getUint32(98304,true),Number(done));
      assert.equal(frame[PC],input.start);
    }
    // Publish the first observation in an earlier slice and keep
    // its reply pending while the remaining edges become stable.
    step=expensive?100:0.005;
    for(; done<131072n && !jobs.length;) run(1024n);
    step=0.005;
    assert.deepEqual(jobs.map(job=>job.entries.length),[2],order);
    for(; done<131072n && jobs.length<2;) run(1024n);
    assert.deepEqual(jobs.map(job=>job.entries.length),[2,3],order);
    assert.equal(jit.cpu.counters().tier2Retired,0n);
    if(order==="invalidate") {
      jit.space.unmap(input.start+8192n);
      pending[1]();
      pending[0]();
      assert.equal(jit.run(100n),4n);
      assert.equal(frame[PC],input.start+8192n);
      assert.equal(data.getUint32(98304,true),Number(done+1n));
      assert.equal(jit.cpu.transfers().pathInstalled,0);
      continue;
    }
    const first=order==="prefix" || expensive?0:1;
    pending[first]();
    if(order!=="reverse") run(2048n);
    if(first===0) assert.equal(jit.cpu.transfers().pathInstalled,expensive?0:1,order);
    pending[1-first]();
    run(0n);
    const before=jit.cpu.counters().tier2Retired;
    run(16384n);
    // A prefix also installs at the same head. Only the full loop
    // executes every block without dispatching to another baseline.
    assert(jit.cpu.counters().tier2Retired-before>=6n*16384n-12n,order);
    assert.equal(jit.cpu.transfers().pathInstalled,order==="prefix"?2:1);
    assert.equal(jobs.length,2);
  }
});

test("newly observed successors can displace a live prefix at a different loop entry",t=>{
  // Control the cost of analysis across V8 tiering and GC pauses.
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  for (const autoPasses of [false,true]) for (const longMode of [false,true]) for (const order of ["replace","cost","late","unmap"]) {
    const pending=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      autoPasses,promotionClock:false,depth:()=>order==="cost" && jobs.length ? 1 : 0,
      // No direct calls. Each page owns one independent block.
      code:[[0,"ffc0 e9f90f0000"],[4096,"ff03 e9f90f0000"],[8192,"ffc1 e9f9dfffff"]],
      groups:[[0],[0],[0]], defer:deliver=>pending.push(deliver),
    });
    const frame=jit.cpu.frame, data=new DataView(jit.data.buffer);
    frame[3]=input.dataBase;
    let done=0n;
    function run(n) {
      assert.equal(jit.run(6n*n),6n*n);
      done+=n;
      assert.equal(frame[0],done);
      assert.equal(frame[1],done);
      assert.equal(data.getUint32(98304,true),Number(done));
      assert.equal(frame[PC],input.start);
    }
    for(let i=0;i<512 && !jobs.length;i++) run(1024n);
    assert.deepEqual(jobs.map(job=>job.entries.length),[2]);
    pending.shift()();
    run(1024n);
    assert.equal(jit.cpu.transfers().pathInstalled,1);
    const early=jit.cpu.counters().tier2Retired;
    // The retained counts stop growing. Only the live owner gets
    // more than four times the visits seen before installation.
    run(98304n);
    assert(jit.cpu.counters().tier2Retired>early+2n*98304n);
    assert.deepEqual(jobs.map(job=>job.entries.length),[2,3]);
    // The second edge became stable after publication. Its head
    // differs from the short prefix. A rejected or late result must
    // leave the first one callable.
    if(order==="late") run(131072n);
    if(order==="unmap") jit.space.unmap(input.start+4096n);
    pending.shift()(order==="cost"?{compileMs:1000}:undefined);
    if(order==="unmap") {
      assert.equal(jit.run(40n),2n);
      assert.equal(frame[PC],input.start+4096n);
      assert.equal(jit.cpu.transfers().pathInstalled,1);
      assert.equal(data.getUint32(98304,true),Number(done));
      continue;
    }
    run(1024n);
    const before=jit.cpu.counters().tier2Retired;
    run(16384n);
    const retired=jit.cpu.counters().tier2Retired-before;
    if(order==="replace") assert(retired>=6n*16384n-12n,order);
    else assert(retired>=4n*16384n-12n && retired<=4n*16384n,order);
    assert.equal(jit.cpu.transfers().pathInstalled,order==="replace"?2:1);
    assert.equal(jit.cpu.counters().repairs,0n);
    assert.equal(jobs.length,2);
  }
});

test("two independent hot graphs keep a private entry below the joint label limit",()=>{
  for (const longMode of [false,true]) {
    const {jit,input,jobs}=profiledPair(longMode,{spares:12,promotionClock:false});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    assert.equal(jit.run(7n*131072n),7n*131072n);
    assert.equal(jobs.length,1);
    assert.equal(jobs[0].tier,"tier2");
    assert.equal(jobs[0].hotPath,true);
    assert.equal(jit.run(7n*4096n),7n*4096n);
    assert(jit.cpu.counters().tier2Retired>28000n);
    assert.equal(f[PC],input.start);
    assert.equal(f[1],131072n+4096n);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(f[1]));
  }
});

test("a third measured owner can close a private loop without a direct call",()=>{
  for (const longMode of [false,true]) for (const invalidate of [false,true]) {
    let pending;
    const {jit,input,jobs}=profiledPair(longMode,{
      returns:true, promotionClock:false,
      code:[[0,"56 c3"],[4096,"57 ff03 c3"],[8192,"55 c3"]],
      groups:[[0],[0],[0]],
      defer:handback=>{ pending=handback; },
    });
    const f=jit.cpu.frame;
    f[3]=input.dataBase;
    f[5]=input.start;
    f[6]=input.start+4096n;
    f[7]=input.start+8192n;
    const trips=131072n;
    const data=new DataView(jit.data.buffer);
    assert.equal(jit.run(trips*7n),trips*7n);
    assert.equal(jobs.length,1);
    const job=jobs[0];
    assert(job.hotPath && !job.callLoop);
    assert.equal(job.windows.length,3);
    assert.equal(job.pairCount,2);
    assert.equal(job.edges.length,6);
    assert.equal(jit.cpu.counters().tier2Retired,0n);
    if (invalidate) {
      // Unmap only the borrowed owner, leaving both seeds intact.
      const base=input.start-job.windows.reduce((n,w)=>w.delta<n?w.delta:n,0n);
      const other=job.entries[2]+base;
      jit.space.unmap(other);
      pending();
      assert.equal(jit.run(100n),other===input.start?0n:other===f[6]?2n:5n);
      assert.equal(f[PC],other);
      assert.equal(jit.cpu.transfers().pathInstalled,0);
      assert.equal(data.getUint32(98304,true),Number(trips)+(other===f[7]?1:0));
    } else {
      pending();
      assert.equal(jit.run(4096n*7n),4096n*7n);
      assert.equal(jit.cpu.transfers().pathInstalled,1);
      assert(jit.cpu.counters().tier2Retired>28000n);
      // The third RET went somewhere else. Do not repeat the increment.
      f[5]=input.start+32n;
      assert.equal(jit.run(100n),8n);
      assert.equal(f[PC],input.start+33n);
      assert.equal(data.getUint32(98304,true),Number(trips)+4097);
    }
    assert.equal(f[4],input.sp);
  }
});

test("another private path can borrow the baseline behind a promoted entry",()=>{
  for (const longMode of [false,true]) for (const invalidate of [false,true]) {
    const queue=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      returns:true,promotionClock:false,
      code:[[0,"56 ff03 c3"],[4096,"57 ffc1 c3"],[8192,"55 ffc2 c3"],[12288,"50 ff4304 c3"]],
      groups:[[0],[0],[0],[0]],defer:handback=>queue.push(handback),
    });
    const f=jit.cpu.frame, base=input.start, data=new DataView(jit.data.buffer);
    f[3]=input.dataBase;
    f[6]=base+4096n;
    f[7]=base;
    // Train two endpoints first. Only the public head changes.
    const n=131072n;
    assert.equal(jit.run(6n*(n-1n)),6n*(n-1n));
    assert.equal(jobs.length,1);
    queue.shift()();
    assert.equal(jit.run(6n),6n);
    assert.equal(jit.cpu.transfers().pathInstalled,1);
    const head=base+(jobs[0].entries[1]<0n?4096n:0n);
    // Redirect the return from the inlined peer. The old head's
    // target is still valid. Its peer's old target is now stale.
    const third=base+8192n;
    f[head===base?7:6]=third;
    f[5]=base+12288n;
    f[0]=head;
    f[PC]=third;
    const loops=49152n;
    assert.equal(jit.run(12n*loops),12n*loops);
    assert.equal(f[PC],third);
    assert.equal(jobs.length,2);
    assert.equal(jobs[1].pairCount,2);
    assert.equal(jobs[1].windows.length,4);
    assert.equal(jobs[1].edges.length,8);
    if (invalidate) jit.space.unmap(head);
    queue.shift()();
    const extra=invalidate?1n:4096n;
    const fuel=12n*extra;
    assert.equal(jit.run(fuel),invalidate?6n:fuel);
    assert.equal(f[PC],invalidate?head:third);
    assert.equal(jit.cpu.transfers().pathInstalled,invalidate?1:2);
    const done=n+loops+(invalidate?0n:extra);
    assert.equal(f[1],done);
    assert.equal(data.getUint32(98304,true),Number(done));
    assert.equal(f[2],loops+extra);
    assert.equal(data.getUint32(98308,true),Number(loops+extra));
    assert.equal(f[4],input.sp);
  }
});

test("a losing private pair can only try again for a different measured transfer",()=>{
  for (const longMode of [false,true]) {
    let now=0, dt=0.05;
    const actions=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      code:[
        [0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e928100000"],[64,"9090 ff03 e9b70f0000"],
        [4096,"85ff 750c"],[4100,"ffc1 e9f5efffff"],[4112,"ffc1 e929f0ffff"],[4160,"9090 ffc1 e9b7efffff"],
      ],
      groups:[[0,4,16,64],[0,4,16,64]],
      promotionClock(){ return now+=dt; },
      onTrial:t=>actions.push(t),
    });
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    f[6]=f[7]=0n;
    let done=0n;
    const run=n=>{
      assert.equal(jit.run(8n*n),8n*n);
      done+=n;
      assert.equal(f[1],done);
      assert.equal(f[PC],input.start+(f[7]?64n:0n));
      assert.equal(f[4],input.sp);
    };
    run(131072n);
    assert.equal(jobs.length,1);
    dt=1;
    for(let i=0;i<32;++i) run(1500n);
    assert.equal(actions.length,1);
    assert(actions[0].reverted);
    const lost=jit.cpu.counters().tier2Retired;
    dt=0.05;
    run(131072n);
    assert.equal(jobs.length,1);
    assert.equal(jit.cpu.counters().tier2Retired,lost);
    // The other arm now reaches an independent entry on the same
    // page. Allow the new direction to outweigh all previous votes.
    const fromSecond=jobs[0].entries[1]<0n;
    f[fromSecond?7:6]=1n;
    run(1200000n);
    assert.equal(jobs.length,2);
    assert(jobs[1].hotPath);
    assert(jobs[1].entries.slice(0,2).some(pc=>(pc&4095n)===64n));
    dt=1;
    for(let i=0;i<32;++i) run(1500n);
    assert.equal(actions.length,2);
    assert.equal(actions[1].pc,actions[0].pc);
    assert(actions[1].reverted);
    const twice=jit.cpu.counters().tier2Retired;
    assert(twice>lost+200000n);
    // Losing the second comparison exhausts the original entry.
    // Neither the new arm nor the previous one may trigger a third job.
    dt=0.05;
    run(131072n);
    f[6]=f[7]=0n;
    run(131072n);
    assert.equal(jobs.length,2);
    assert.equal(jit.cpu.counters().tier2Retired,twice);
    const data=new DataView(jit.data.buffer).getUint32(98304,true);
    assert.equal(data,Number(done)+(fromSecond?0:1200000+32*1500+131072));
  }
});

test("stable Tier 1 transfers promote one profiled integer loop across pages on both ISAs",()=>{
  for(const longMode of [false,true]) for(const side of [0,1]) {
    const {jit,input,jobs}=profiledPair(longMode);
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    f[6]=BigInt(side);
    const trips=131072n;
    assert.equal(jit.run(trips*7n),trips*7n);
    assert.equal(f[PC],input.start);
    assert.equal(f[1],trips);
    assert.equal(jobs.length,1);
    const [job]=jobs;
    assert(job.hotPath && !job.callLoop);
    assert(job.forecast.savedMs>job.forecast.costMs);
    const index=job.entries.findIndex(pc=>pc===(job.entries[1]<0n?-4096n:0n));
    const word=job.weights.find(w=>(w&4095n)===BigInt(index));
    assert(word>>49n);
    assert.equal(Number(word>>35n&16383n),side*Number(word>>49n));
    assert.equal(jit.run(7n*4096n),7n*4096n);
    assert.equal(jit.cpu.transfers().pathInstalled,1);
    assert(jit.cpu.counters().tier2Retired>28000n);
    const head=jit.cpu.profile().find(e=>e.cache==="path" && e.tier===2);
    assert.equal(head.pc,input.start+(job.entries[0]===0n && job.entries[1]<0n?4096n:0n));
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),(Number(trips)+4096)*(1+side));
  }
});

test("installing a private path rechecks the remaining Tier 1 crossings",()=>{
  for (const longMode of [false,true]) for (const spent of [0n,270000n]) {
    let pending;
    const {jit,input,jobs}=profiledPair(longMode,{
      promotionClock:false,
      defer:handback=>{ pending=handback; },
    });
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    const run=trips=>assert.equal(jit.run(trips*7n),trips*7n);
    run(131072n);
    assert.equal(jobs.length,1);
    if (spent) run(spent);
    assert.equal(jit.cpu.counters().tier2Retired,0n);
    pending();
    run(4096n);
    assert.equal(jobs.length,1);
    assert.equal(jit.cpu.transfers().pathInstalled,spent?0:1);
    assert.equal(jit.cpu.counters().tier2Retired>0n,!spent);
    assert.equal(f[1],131072n+spent+4096n);
    assert.equal(f[PC],input.start);
    assert.equal(BigInt(new DataView(jit.data.buffer).getUint32(98304,true)),f[1]);
  }
});

test("return candidates retain the common address across rare exits and reject a split vote",()=>{
  for (const longMode of [false,true]) {
    const {jit,input,jobs}=profiledPair(longMode,{returns:true,promotionClock:false});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    f[6]=input.start+4096n;
    const normal=n=>{
      f[7]=input.start+16n;
      assert.equal(jit.run(8n*n),8n*n);
    };
    const rare=()=>{
      f[7]=input.start+32n;
      assert.equal(jit.run(100n),6n);
      assert.equal(f[PC],input.start+33n);
      f[PC]=input.start;
    };
    const targets=()=>{
      const result=new Map();
      jit.cpu.profile({},result);
      return result;
    };
    const site=input.start+4096n;
    normal(3n);
    assert.equal(targets().size,0);
    rare();
    assert.equal(targets().get(input.start),site);
    assert.equal(targets().get(site),undefined);
    rare();
    rare();
    assert.equal(targets().get(site),undefined);
    normal(32n);
    rare();
    rare();
    assert.equal(targets().get(site),input.start+16n);
    normal(131072n);
    assert.equal(jobs.length,1);
    const job=jobs[0], origin=job.entries[1]<0n?4096n:0n;
    const hints=new Map();
    for (let i=0;i<job.edges.length;i+=2) hints.set(origin+job.edges[i],origin+job.edges[i+1]);
    assert.equal(hints.get(4096n),16n);
    normal(4096n);
    assert(jit.cpu.counters().tier2Retired>32000n);
    rare();
    assert.equal(f[4],input.sp);
    assert.equal(f[1],3n+32n+131072n+4096n);
    assert.equal(BigInt(new DataView(jit.data.buffer).getUint32(98304,true)),f[1]+6n);
  }
});

test("stable private return votes stay local until an eligible transfer is nominated",()=>{
  for (const longMode of [false,true]) {
    const {jit,input,jobs}=profiledPair(longMode,{returns:true,promotionClock:false});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    f[6]=input.start+4096n;
    f[7]=input.start+16n;
    const trips=131072n;
    assert.equal(jit.run(trips*8n),trips*8n);
    assert.equal(jobs.length,1);
    const job=jobs[0];
    const base=job.entries[1]<0n ? 4096n : 0n;
    const hints=new Map();
    for(let i=0;i<job.edges.length;i+=2) hints.set(base+job.edges[i],base+job.edges[i+1]);
    assert.deepEqual(hints,new Map([[0n,4096n],[4096n,16n]]));
    assert.equal(jit.run(8n*4096n),8n*4096n);
    assert(jit.cpu.counters().tier2Retired>32000n);
    const returns=new Map();
    jit.cpu.profile({},returns);
    assert.equal(returns.get(input.start),input.start+4096n);
    assert.equal(returns.get(input.start+4096n),input.start+16n);
    // Switch the second return after selection. Both pushes, both
    // pops and the increment must execute just once before the trap.
    f[7]=input.start+32n;
    assert.equal(jit.run(100n),6n);
    assert.equal(f[PC],input.start+33n);
    assert.equal(f[4],input.sp);
    assert.equal(f[1],trips+4096n);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(trips)+4097);
  }
});

test("an open path returns its first edge to the original Tier 1 body after a branch change",t=>{
  // Exercise the installed edge even if an unrelated worker or GC
  // pauses the test during the admission cost measurement.
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  for(const longMode of [false,true]) for(const autoPasses of [false,true]) {
    const reports=[];
    const {jit,input,jobs}=profiledPair(longMode,{report:data=>reports.push(data),
      code:[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e9e80f0000"],
        [4096,"ffc1 ffe7"]],
      groups:[[0,4,16],[0]],promotionClock:false,autoPasses,sampleClock:()=>1,
    });
    const f=jit.cpu.frame,trips=131072n;
    f[3]=input.dataBase;
    f[6]=0n;
    f[7]=input.start;
    f[PC]=input.start+4096n;
    let count=0n,stored=0n;
    function run(n) {
      assert.equal(jit.run(n*6n),n*6n);
      count+=n;
      stored+=n*(1n+f[6]);
      assert.equal(f[PC],input.start+4096n);
      assert.equal(f[1],count);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(stored));
    }
    run(trips);
    run(trips);
    const [path]=jit.cpu.profile().filter(e=>e.cache==="path");
    assert.equal(path?.pc,input.start);
    assert.equal(path.pathTiming.closed,false);
    assert(jit.cpu.counters().tier2Retired>0n);
    assert.equal(jit.cpu.transfers().prefixRestored,0);
    f[6]=1n;
    run(trips);
    const retired=jit.cpu.counters().tier2Retired;
    assert.equal(jit.cpu.transfers().prefixRestored,Number(autoPasses));
    run(trips);
    assert.equal(jit.cpu.counters().tier2Retired===retired,autoPasses);
    // Both policies can nominate the new entry. Only the adaptive
    // one undoes the lost edge in the original baseline.
    assert.deepEqual(jobs.map(j=>j.entries),[[0n,4096n,4n],[16n,4096n,0n,4n]]);
    assert.equal(jit.cpu.transfers().prefixRestored,Number(autoPasses));
    assert.deepEqual(reports.map(r=>r.reason),autoPasses?["prefix"]:[]);
  }
});

test("first-block exit votes require the same binding, retired length and destination",()=>{
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  for(const trace of [false,true]) {
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const env={memory,page:()=>-1n,version:()=>1n};
    const vm=bindEngine(Compiler.execution(mod),env,{trace,shared:2});
    const frame=new BigUint64Array(memory.buffer,0,128);
    const a=0x140001000n,b=a+4096n;
    const body=reg=>{
      const bytes=Buffer.alloc(4096,0xcc);
      bytes.set([0xff,0xe0+reg]);
      const out=optimize({bytes,entries:[0],maximum:2n,longMode:true,shared:2,tier:"tier1"});
      return new WebAssembly.Instance(out.module,{env}).exports.f;
    };
    const first=body(3),last=body(2);
    frame[2]=a;
    frame[3]=b;
    vm.linkPage(a,1n,first,false,false);
    vm.linkPage(b,1n,last,false,false);
    vm.markJit(b,b,last,0n,1,false,false,0);
    for(const steps of [0,2,1]) {
      vm.markRegion(a,a,first,a,0,false);
      if(steps) vm.watchPrefix(a,a,steps);
      frame[PC]=a;
      assert.equal(vm.runChain(0n,131072n,1n,a),131072n);
      assert.equal(frame[PC],a);
      assert.equal(vm.prefixExit(a,a,b),Number(steps===1));
      assert.equal(vm.prefixExit(a,a,b+1n),0);
      assert.equal(vm.pairCount(),Number(steps===1));
    }
    // The next run can revoke a queued vote before the driver
    // drains the pairs. Do not accept a once-stable destination.
    const c=b+4096n;
    vm.linkPage(c,1n,last,false,false);
    vm.markJit(c,c,last,0n,1,false,false,0);
    frame[3]=c;
    assert.equal(vm.runChain(0n,131072n,1n,a),131072n);
    assert.equal(frame[PC],a);
    assert.equal(vm.prefixExit(a,a,b),0);
    assert.equal(vm.prefixExit(a,a,c),1);
    assert.equal(vm.pairCount(),2);
    assert.equal(vm.takePair(),c);
    assert.equal(vm.takePair(),a);
    vm.markRegion(a,a,first,a,0,false);
    assert.equal(vm.prefixExit(a,a,c),0);
    assert.equal(vm.takePair(),b);
    assert.equal(vm.takePair(),a);
    assert.equal(vm.prefixExit(a,a,b),0);
    vm.dropPage(a);
    assert.equal(vm.prefixExit(a,a,b),0);
  }
});

test("a covered public pair needs new dispatcher samples in both live Tier 1 bindings",()=>{
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  for (const wide of [false,true]) for (const pricePaths of [false,true]) {
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const env={memory,page:()=>-1n,version:()=>1n};
    const vm=bindEngine(Compiler.execution(mod),env,{shared:2,paths:true,pricePaths});
    const frame=new BigUint64Array(memory.buffer,0,128);
    const a=wide?0x140001000n:0x401000n,b=a+4096n;
    function install(pc,reg,to) {
      const bytes=Buffer.alloc(4096,0x90);
      bytes.set([0xff,0xe0+reg]);
      const out=optimize({bytes,entries:[0],maximum:2n,longMode:wide,shared:2,tier:"tier1"});
      assert(out.module);
      const jump=new WebAssembly.Instance(out.module,{env}).exports.f;
      vm.linkPage(pc,1n,jump,false,false);
      vm.markJit(pc,pc,jump,0n,1,false,true,0);
      frame[reg]=to;
      return jump;
    }
    install(a,3,b);
    const last=install(b,2,a);
    frame[PC]=a;
    function run(windows=10n) {
      const budget=2n*4093n*windows;
      assert.equal(vm.runChain(0n,budget,1n,a),budget);
      assert.equal(frame[PC],a);
    }
    assert.equal(vm.publicCycle(a,b,true),0);
    run();
    assert.equal(vm.pairCount(),2);
    while(vm.pairCount()) { vm.takePair(); vm.takePair(); }
    assert.equal(vm.publicCycle(b,a+1n,false),0);
    assert.equal(vm.publicCycle(a,b,true),Number(pricePaths));
    assert.equal(vm.publicCycle(a,b,false),0);
    run(7n);
    assert.equal(vm.pairCount(),0);
    assert.equal(vm.publicCycle(a,b,false),0);
    run(3n);
    assert.equal(vm.pairCount(),Number(pricePaths));
    if (pricePaths) {
      assert.equal(vm.takePair(),b);
      assert.equal(vm.takePair(),a);
      assert.equal(vm.publicCycle(a,b,false),1);
    }
    vm.markRegion(b,b,last,b,0,false);
    assert.equal(vm.publicCycle(a,b,true),0);
  }
});

test("a short recurring head supplies a scoped Tier 1 price for an entire optimized cycle",()=>{
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const pricePaths of [false,true]) {
    let now=0;
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const env={memory,page:()=>-1n,version:()=>1n};
    const vm=bindEngine(Compiler.execution(mod),env,{shared:2,paths:true,pricePaths,clock:()=>now+=0.05});
    const frame=new BigUint64Array(memory.buffer,0,128);
    const a=0x140001000n,b=a+4096n;
    function jump(size,reg) {
      const bytes=Buffer.alloc(4096,0x90);
      bytes.set([0xff,0xe0+reg],size-1);
      const out=optimize({bytes,entries:[0],maximum:2n,longMode:true,shared:2,tier:"tier1"});
      assert(out.module);
      return new WebAssembly.Instance(out.module,{env}).exports.f;
    }
    const first=jump(1,3),last=jump(31,2),both=jump(32,2);
    frame[2]=a;
    frame[3]=b;
    vm.linkPage(a,1n,first,false,false);
    vm.linkPage(b,1n,last,false,false);
    vm.markJit(a,a,first,0n,1,false,true,0);
    vm.markJit(b,b,last,0n,1,false,false,0);
    frame[PC]=a;
    const budget=32n*131072n;
    assert.equal(vm.runChain(0n,budget,1n,a),budget);
    assert.equal(frame[PC],a);
    assert.equal(vm.transferTime(a,b)>0,pricePaths);
    assert.equal(vm.transferTime(a,b+1n),0);
    // Fold the identical 32-instruction interval at the public PC.
    // Retain no time estimate for a different peer or replaced entry.
    vm.markRegion(a,a,both,a,0,false);
    assert.equal(vm.transferTime(a,b),0);
    // The folded body can spend an entire quantum before returning.
    for(let i=0;i<32;i++) assert.equal(vm.runChain(0n,8192n,1n,a),8192n);
    assert.equal(frame[PC],a);
    assert.equal(vm.trialCount(),Number(pricePaths));
    if (pricePaths) {
      assert(vm.trialCost(1)>0 && vm.trialCost(0)>0);
      assert.equal(vm.trialWork(),81920n);
      assert.equal(vm.takeTrial(),a);
    }
  }
});

test("a private worker cannot install a profitable path after its remaining work has passed",()=>{
  for (const longMode of [false,true]) for (const spent of [0n,262144n]) {
    let finish;
    const {jit,input,jobs}=profiledPair(longMode,{autoPasses:true,promotionClock:false,
      sampleClock:()=>1,defer(done) { finish=done; }});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    const first=131072n,tail=4096n;
    assert.equal(jit.run(first*7n),first*7n);
    assert.equal(jobs.length,1);
    assert(jobs[0].forecast.savedMs>0);
    assert.equal(jobs[0].passPlan.budget,"path");
    if (spent) assert.equal(jit.run(spent*7n),spent*7n);
    finish({queueMs:1000});
    assert.equal(jit.run(tail*7n),tail*7n);
    assert.equal(jit.cpu.transfers().pathInstalled,Number(!spent));
    assert.equal(jit.cpu.counters().tier2Retired>0n,!spent);
    assert.equal(f[PC],input.start);
    assert.equal(f[1],first+spent+tail);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(first+spent+tail));
    const quote=jit.cpu.profile().find(e=>e.cache==="path")?.pathTiming.quote;
    if (!spent) {
      assert.equal(quote.extra,0);
      assert.equal(quote.queueMs,1000);
      assert.equal(quote.spent,0);
    } else assert.equal(quote,undefined);
  }
});

test("a new automatic CPU can reprice the previous executable without replaying its module",async t=>{
  let wall=0;
  t.mock.method(performance,"now",()=>wall+=0.005);
  for (const longMode of [false,true]) {
    const code=[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e9e80f0000"],
      [4096,"ffc1 39d1 0f82f6efffff"]];
    const image=pathInput(longMode,code),file=profileFixture(image);
    const disk=new Map();
    const cache={
      profiles:async scope=>structuredClone(disk.get(scope)??[]),
      learn:async rows=>{
        for(const [[scope],record] of rows) disk.set(scope,[structuredClone(record)]);
      },
    };
    async function start(slower,version="test",trace=false) {
      const owner={},registry=createPulmuPageRegistry({autoPasses:true,version,
        notify:(client,message)=>client.receive(structuredClone(message))});
      await registry.map(owner,{base:image.start-4096n,size:12288,handle:1},file,"cpu",cache);
      const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,msg,owner),"auto");
      let now=0,interval=0.05;
      const {jit,input,jobs}=profiledPair(longMode,{code,autoPasses:true,trace,
        promotionClock(){ return now+=interval; },subscribe:client.observe});
      const f=jit.cpu.frame;
      f[2]=0x7fffffffn;
      f[3]=input.dataBase;
      for(let i=0;i<32;++i) assert.equal(jit.run(4200n),4200n);
      assert.equal(jit.run(131072n*7n),131072n*7n);
      interval=slower?1:0.001;
      for(let i=0;i<32;++i) assert.equal(jit.run(10500n),10500n);
      assert.equal(f[1],32n*600n+131072n+32n*1500n);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(f[1]));
      if (trace) {
        const {passReused,passReusedLosses}=jit.cpu.transfers();
        assert(passReused>0);
        assert.equal(passReusedLosses,slower?0:passReused);
      }
      await registry.flush();
      registry.close(client);
      return jobs;
    }
    const first=await start(false);
    assert.equal(first.length,1);
    assert.equal(first[0].forecast.paid,undefined);
    assert.equal(disk.size,1);
    const warm=await start(true,"test",true);
    assert.equal(warm.length,1);
    assert.equal(warm[0].forecast.paid,true);
    assert.deepEqual(warm[0].passPlan,first[0].passPlan);
    assert.equal((await start(false,"test",true)).length,0);
    const changed=await start(false,"other");
    assert.equal(changed.length,1);
    assert.equal(changed[0].forecast.paid,undefined);
  }
});

test("private trials report completed work and a losing version cannot schedule the same entry again",t=>{
  let wall=0;
  t.mock.method(performance,"now",()=>wall+=0.005);
  for (const longMode of [false,true]) for(const steps of [7n,8n]) {
    const run=(prior,slow)=>{
      let now=0,elapsed=0.05;
      const reports=[];
      const {jit,input,jobs}=profiledPair(longMode,{trace:true,autoPasses:true,
        ...steps===8n && {code:[[0,"85f6 750c"],[4,"ff03 e9f50f0000"],[16,"830302 e9e80f0000"],
          [4096,"90 ffc1 39d1 0f82f5efffff"]],groups:[[0,4,16],[0,11]]},
        promotionClock(){ return now+=elapsed; },prior:()=>prior,report:value=>reports.push(value)});
      const f=jit.cpu.frame;
      f[2]=0x7fffffffn;
      f[3]=input.dataBase;
      for(let i=0;i<32;++i) assert.equal(jit.run(600n*steps),600n*steps);
      assert.equal(jit.run(131072n*steps),131072n*steps);
      elapsed=slow?1:0.001;
      for(let i=0;i<32;++i) assert.equal(jit.run(1500n*steps),1500n*steps);
      assert.equal(f[PC],input.start);
      assert.equal(f[1],32n*600n+131072n+32n*1500n);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(f[1]));
      return {reports,jobs,stats:jit.cpu.transfers()};
    };
    const lost=run([],true);
    assert.equal(lost.stats.pollRestarts>0,steps===7n);
    assert.equal(lost.stats.passLosses,1);
    assert.equal(lost.stats.passRequested,1);
    assert.equal(lost.stats.passLinked,1);
    assert.equal(lost.reports.length,1);
    assert.equal(lost.reports[0].reason,"slower");
    assert(lost.reports[0].netMs<0);
    assert.equal(run(lost.reports,false).jobs.length,0);
    const win=run([],false);
    assert.equal(win.reports.length,1);
    const [row]=win.reports;
    assert.equal(row.reason,"trial");
    assert(row.before>row.after && row.work>=8192);
    assert.equal(row.netMs,(row.before-row.after)*row.work*1e-6-row.setupMs);
    assert.equal(row.pages.length,2);
    assert.equal(row.applied,"path");
    assert(row.netMs>0);
    const paid=run([row],false);
    assert.equal(paid.jobs[0].forecast.paid,true);
    assert.equal(paid.stats.passPreferred,1);
    assert.equal(run([{...row,bias:16-row.bias}],false).stats.passPreferred,0);
  }
});

test("private poll restarts preserve real short budgets, both exits and precise fault PCs",t=>{
  let now=0;
  t.mock.method(performance,"now",()=>now+=0.005);
  for(const longMode of [true,false]) for(const trace of [false,true]) {
    const {jit,input,jobs}=profiledPair(longMode,{trace,autoPasses:true,promotionClock:false});
    const ref=paged(modules[1][1],input,{reference:true,longMode,lock:1024n,versionedLocks:true});
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    assert.equal(jit.run(131072n*7n),131072n*7n);
    assert.equal(jobs.length,1);
    assert.equal(jit.run(0n),0n);
    const saved=ref.cpu.frame.slice();
    const check=(n,limit,offset=0n)=>{
      for(const cpu of [jit,ref]) {
        cpu.cpu.frame.set(saved);
        cpu.cpu.frame[2]=limit;
        cpu.cpu.frame[3]=input.dataBase+offset;
        cpu.data.fill(0,98304,98308);
      }
      const label=[longMode,trace,n,limit,offset].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(f,ref.cpu.frame,label);
      assert.deepEqual(jit.data.slice(98304,98308),ref.data.slice(98304,98308),label);
    };
    for(let n=0n;n<=200n;++n) check(n,1000n);
    if(trace) assert(jit.cpu.transfers().pollRestarts>0);
    for(const trips of [1n,9n,10n,18n,21n]) check(7n*trips, trips);
    check(191n,1000n,8192n);
  }
});

test("a private poll tail checks the live epoch before reentering the same label",()=>{
  const mod=modules[1][1],compiler=new Compiler(mod);
  const a=0x140001000n;
  for(const auto of [false,true]) for(const stale of [false,true]) {
    // Two increments and a jump leave one instruction at the poll.
    compiler.load(Buffer.from("ffc1ffc2ebfa","hex"),a,true);
    const wasm=compiler.compile([a],2n,{tier:2,paged:true,shared:2,relocate:true,
      deopt:true,hints:Uint32Array.of(0)});
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const env={memory,version:()=>1n,page:()=>-1n,epochAddress:2048n};
    const vm=bindEngine(Compiler.execution(mod),env,{trace:true,shared:2,paths:true,pricePaths:auto});
    const run=new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}).exports.f;
    const frame=new BigUint64Array(memory.buffer,0,128);
    const epoch=new BigUint64Array(memory.buffer,2048,1);
    Atomics.store(epoch,0,1n);
    frame[PC]=a;
    vm.linkPage(a,1n,run,false,false);
    vm.markRegion(a,a,run,a,0,false);
    if(stale) Atomics.store(epoch,0,2n);
    const done=vm.runChain(0n,189n,1n,a);
    assert.equal(done,auto && !stale ? 189n : 63n);
    assert.equal(frame[1],done/3n);
    assert.equal(frame[2],frame[1]);
    assert.equal(frame[PC],a);
    assert.equal(vm.pollRestarts.value,!auto?0n:stale?1n:2n);
    if (stale || !auto) assert.equal(frame[STOP],auto?1n:24n);
    // Even an enabled policy must preserve an actual budget refusal.
    Atomics.store(epoch,0,1n);
    assert.equal(vm.runChain(0n,2n,1n,a),0n);
    assert.equal(frame[STOP],24n);
    assert.equal(frame[1],done/3n);
  }
});

test("private path admission can price complete linked Tier 1 intervals without extra clock reads",()=>{
  for(const longMode of [false,true]) {
    function drive(autoPasses,ms) {
      let now=0,reads=0;
      const {jit,input,jobs}=profiledPair(longMode,{trace:longMode,autoPasses,
        promotionClock(){ ++reads; return now+=ms; },defer(){}});
      const f=jit.cpu.frame;
      f[2]=0x7fffffffn;
      f[3]=input.dataBase;
      const trips=131072n;
      assert.equal(jit.run(trips*7n),trips*7n);
      assert.equal(f[PC],input.start);
      assert.equal(f[1],trips);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(trips));
      assert(reads>0 && reads<100);
      return {reads,quotes:jobs.map(job=>job.forecast.savedMs)};
    }
    const unpriced=drive(false,0.003);
    assert.equal(unpriced.quotes.length,1);
    const cheap=drive(true,0.003);
    assert.equal(cheap.reads,unpriced.reads);
    assert.deepEqual(cheap.quotes,[]);
    const costly=drive(true,1);
    assert.equal(costly.reads,unpriced.reads);
    assert.equal(costly.quotes.length,1);
    assert(costly.quotes[0]>unpriced.quotes[0]);
  }
});

test("short slice tails cannot exhaust private feedback before a complete window",()=>{
  for (const longMode of [false,true]) {
    let now=0, reads=0;
    const decisions=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      trace:longMode, promotionClock(){ ++reads; return now+=0.05; },
      onTrial:r=>decisions.push(r),
    });
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    const run=trips=>assert.equal(jit.run(trips*7n),trips*7n);
    // Four samples in each direction arm the trials close to the
    // slice end. Hundreds of short calls follow on both sides.
    for(let i=0;i<32;++i) run(600n);
    assert.equal(reads,0);
    assert.equal(jobs.length,0);
    run(131072n);
    assert.equal(jobs.length,1);
    assert(reads>=6 && reads<100);
    for(let i=0;i<32;++i) run(1500n);
    assert.equal(decisions.length,1);
    assert.equal(decisions[0].reverted,false);
    const done=reads;
    run(600n);
    assert.equal(reads,done);
    assert.equal(f[1],32n*600n+131072n+32n*1500n+600n);
    assert.equal(f[PC],input.start);
  }
});

test("private path trials require two slower windows before restoring one baseline",()=>{
  for(const longMode of [false,true]) for (const loses of [false,true]) {
    let now=0, dt=0.05, ticks=0;
    const decisions=[];
    const {jit,input,jobs}=profiledPair(longMode,{
      trace:longMode, promotionClock(){ ++ticks; return now+=dt; },
      onTrial:result=>decisions.push(result),
    });
    const f=jit.cpu.frame;
    f[2]=0x7fffffffn;
    f[3]=input.dataBase;
    const trips=131072n;
    assert.equal(jit.run(trips*7n),trips*7n);
    assert.equal(jobs.length,1);
    // The first trial is slow, the second either stays slow or recovers.
    assert(ticks>0 && ticks<100);
    dt=1;
    for(let i=0;i<32;++i) {
      if (!loses && i===12) dt=0.02;
      assert.equal(jit.run(7n*1500n),7n*1500n);
      if (i<20) assert.equal(decisions.length,0);
    }
    assert.equal(decisions.length,1);
    const [trial]=decisions;
    assert.equal(trial.reverted,loses);
    assert.equal(trial.after>trial.before,loses);
    if(longMode) assert.equal(jit.cpu.transfers().reverted,Number(loses));
    const reads=ticks;
    assert.equal(jit.run(7n*8192n),7n*8192n);
    assert.equal(ticks,reads);
    assert.equal(f[PC],input.start);
    assert.equal(f[1],trips+32n*1500n+8192n);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(f[1]));
    assert.equal(jobs.length,1);
  }
});

// Two independent Tier 1 bodies. Each also owns cold public entries
// so an ordinary join would exceed its label bound. The hot arm calls
// a leaf, pops the real guest return address, and tests the loop bound.
function callLoopFixture(mod, start=0x401000n, indirect=false, secondArm=false) {
  const input=snippet("");
  input.start=input.entry=start;
  input.bytes=Buffer.alloc(8192,0xcc);
  input.dataBase=0x300000n;
  input.sp=input.dataBase+4088n;
  const put=(at,s)=>Buffer.from(s.replaceAll(" ",""),"hex").copy(input.bytes,at);
  // call, inc ecx, cmp ecx,edx, jb
  if (indirect) {
    input.data.writeUInt32LE(Number(start+4096n),4);
    put(0,"ff9304000000 41 39d1 72f5");
  } else put(0,"e8fb0f0000 41 39d1 72f6");
  put(4096,"53 83ec10 e837000000 d9e8 ddd8 ff03 85f6 7505 83c410 5b c3");
  put(4096+64,"8b442418 0307 c3");
  const optimize=createPulmuOptimizer(mod);
  const setup={longMode:false,lock:1024n,versionedLocks:true};
  const main=indirect ? [0,6,11] : [0,5,10],callee=[0,9,19,24,64];
  if(secondArm) {
    // Two calls into the same nested helper, then the outer RET.
    put(4096+24,"e82b000000 e826000000 83c410 5b c3");
    put(4096+72,"ff03 897d00 c3");
    callee.push(29,34,72);
  }
  const origins=[start,start+4096n];
  const bodies=[main,callee].map((local,i)=>{
    const entries=local.concat(Array.from({length:20},(_,j)=>256+j));
    const result=optimize({tier:"tier1",bytes:input.bytes.slice(4096*i,4096*i+4096),
      entries,hints:Uint32Array.from(entries),longMode:false,maximum:2n,shared:2});
    assert(result.module);
    return result;
  });
  function bind(complete) {
    let requested=0;
    const pages={promotions:false,callLoops:true,observe(code,_mode,_limit,offer,_shared,base) {
      const i=origins.indexOf(base);
      if(input.bytes.subarray(i*4096,i*4096+4096).equals(code.subarray(0,4096))) offer(bodies[i]);
      return {close(){},publish(){}};
    }};
    const baseline=Object.assign((job,receive)=>{
      const result=optimize(job);
      if (job.callLoop) {
        assert(!indirect,"indirect transfers must not be offloaded as direct call loops");
        ++requested;
        assert.equal(job.tier,"tier2");
        assert.equal(job.windows.length,2);
        assert.equal(result.starts.length,1);
        complete(()=>receive(result));
      } else receive(result);
      return {cancel(){}};
    },{offload:true});
    const run=paged(mod,input,{...setup,tier:1,warmup:2,trace:true,follow:"observed",
      deopt:true,pages,baseline});
    const f=run.cpu.frame;
    f[FCW]=0x37fn;
    f[FTW]=0xffffn;
    f[2]=0x7fffffffn;
    f[3]=f[7]=input.dataBase;
    const initial=f.slice();
    const trips=131072n;
    assert.equal(run.run(trips*18n),trips*18n);
    assert.equal(f[PC],start);
    assert.equal(f[1],trips);
    assert.equal(requested,indirect ? 0 : 1);
    return {...run,initial};
  }
  return {bind,input,setup,main,callee,optimize};
}

test("an internal call can promote its public PE32 entry while the caller is a private label",()=>{
  const mod=modules[1][1];
  for(const mode of ["off","live","retire","stale"]) {
    const {input,callee,optimize}=callLoopFixture(mod);
    // Move the inner helper to another page. Its handoff supplies
    // an observation window for the enclosing, already joined call.
    input.bytes.copy(input.bytes,64,4096+64,4096+71);
    input.bytes.writeInt32LE(64-4096-9,4096+5);
    const spare=Array.from({length:34},(_,i)=>256+i);
    const entries=[0,64,...spare];
    const outer=optimize({tier:"tier1",bytes:input.bytes.slice(0,4096),entries,
      hints:Uint32Array.from(entries),longMode:false,maximum:2n,shared:2,advice:"returns"});
    const roots=[...callee.filter(x=>x!==64),-4096,-4091,-4086,...spare.slice(0,8)];
    const edges=[19,-4091];
    const joined=optimize({tier:"tier1",bytes:Buffer.concat([input.bytes.slice(4096),input.bytes.slice(0,4096)]),
      entries:roots,windows:[{delta:0,length:4096},{delta:-4096,length:4096}],
      edges,longMode:false,maximum:2n,shared:2,advice:"returns"});
    assert(joined.module && outer.module);
    const head=input.start+4096n;
    const observed={...joined,starts:roots.filter(x=>x>=0),
      pcs:roots.map(x=>head+BigInt(x)),edges:edges.map(x=>head+BigInt(x))};
    const pages={promotions:false,callLoops:true,hotPaths:true,observe(_code,_mode,_limit,offer,_shared,base) {
      offer(base===head?observed:outer);
      return {close(){},publish(){}};
    }};
    let pending,requests=0;
    const baseline=Object.assign((job,receive)=>{
      if (job.callLoop && job.entries[0]===0n && job.entries[1]===-4091n) {
        ++requests;
        assert.equal(job.tier,"tier2");
        const result=optimize(job);
        if(result.module)pending=()=>receive(result);
        else receive(result);
      } else receive({unsupported:true});
      return {cancel(){}};
    },{offload:true});
    const jit=paged(mod,input,{tier:1,warmup:2,trace:true,follow:"observed",deopt:true,pages,baseline,
      longMode:false,lock:1024n,versionedLocks:true,promotionClock:false,fpFunctions:"resident",internalCalls:mode!=="off"});
    const f=jit.cpu.frame;
    f[FCW]=0x37fn;
    f[FTW]=0xffffn;
    f[2]=0x7fffffffn;
    f[3]=f[7]=input.dataBase;
    const run=n=>{
      const count=f[1];
      assert.equal(jit.run(n*18n),n*18n);
      assert.equal(f[PC],input.start);
      assert.equal(f[1],count+n);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(f[1]));
    };
    run(131072n);
    if(mode==="off") {
      assert.equal(requests,0);
      continue;
    }
    for(let i=0;i<3 && !pending;i++)run(4096n);
    assert(pending);
    if(mode==="stale")jit.space.unmap(input.start);
    if(mode==="retire")run(262144n);
    pending();
    if(mode==="stale") {
      assert.equal(jit.run(100n),0n);
      assert.equal(jit.stop(),10);
    } else {
      run(4096n);
    }
    if(mode==="live") {
      assert(jit.cpu.counters().tier2Retired>0n);
      assert.deepEqual(jit.cpu.profile().filter(e=>e.cache==="path").map(e=>e.pc),[head]);
    } else assert.equal(jit.cpu.counters().tier2Retired,0n);
  }
});

test("a repeated indirect transfer skips the direct call loop worker",()=>{
  const {bind}=callLoopFixture(modules[1][1],0x401000n,true);
  const jit=bind(()=>assert.fail("unexpected call loop"));
  assert.equal(jit.cpu.counters().tier2Retired,0n);
  assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),131072);
});

test("a sampled Tier 2 call loop preserves the exact prefix on short budgets, faults and side exits",()=>{
  const mod=modules[1][1];
  for (const base of [0x401000n,0xea007000n]) {
    const {bind,input,setup}=callLoopFixture(mod,base);
    const jit=bind(receive=>receive());
    const ref=paged(mod,input,{...setup,reference:true});
    const f=jit.cpu.frame;
    assert.equal(jit.run(18n*2048n),18n*2048n);
    const installed=jit.cpu.profile().find(e=>e.cache==="path" && e.tier===2);
    assert.equal(installed?.pc,base+4096n);
    assert(installed.retired>36000n);
    assert(installed.calls<=2n);
    for(const kind of ["repeat","loop exit","cold arm","bad data","bad store","bad return","guard"]) {
      for(let n=0n;n<=57n;++n) {
        f.set(jit.initial);
        f[PC]=base+4096n;
        f[4]-=4n; // the outer call has committed
        if(kind==="loop exit") f[2]=1n;
        if(kind==="cold arm") f[6]=1n;
        if(kind==="bad data") f[7]=0n;
        if(kind==="bad store") f[3]=0n;
        if(kind==="guard") f[122]=0x4000n; // non-flat SS must fail before the first push
        ref.cpu.frame.set(f);
        for(const w of [jit,ref]){
          w.data.fill(0,98304,102400);
          const to=base+(kind==="bad return"?10n:5n);
          new DataView(w.data.buffer).setUint32(98304+4084,Number(to),true);
        }
        const label=[base,kind,n].join("/");
        assert.equal(jit.run(n),ref.run(n),label);
        assert.deepEqual(f,ref.cpu.frame,label);
        assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
      }
    }
  }
});

test("a private stack span commits once or retries the exact scalar prefix",()=>{
  const mod=modules[1][1];
  const {input,request,result,compare}=profiledRegion(mod,false,[
    [0,6,3000],[4096,2,3000],[32,2,3000],[4112,2,3000],
  ],[
    // The first save is read locally before a second save covers it.
    // With a split stack the intervening store may instead fault.
    [0,"83c701 897c24f4 89542404 8b4424f4 894c24f4 e9e80f0000"],
    [4096,"8b2b e919f0ffff"],
    [32,"8b4c2404 e9e70f0000"],
    [4112,"89f2 e9e9efffff"],
  ]);
  assert.equal(result.metrics.traceLoops,1);
  assert(result.metrics.mixedStack>0);
  assert(result.metrics.profiledChecksSaved>0);
  assert(result.metrics.deadStores>0);
  for(const fault of [false,true])
    compare({di:0x7fffffffn,flags:0xad7n,fuel:37,fault});

  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n,lock=24576n,regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const base=input.dataBase, other=base+8192n;
  const ref=paged(mod,input,{reference:true,longMode:false,lock,versionedLocks:true});
  ref.space.map(other,65536n,3);
  ref.data.fill(0,65536,69632);
  let slow=0,release=false;
  env.m2=(_frame,at)=>{
    if (at===other) {
      if (release) env.leaseTags.value=0;
      return [0n,0n];
    }
    if (at<base || at>base+4092n) return [at,7n];
    slow++;
    return [BigInt(data.getUint32(8192+Number(at-base),true)),0n];
  };
  env.m6=(_frame,at,value)=>{
    if (at<base || at>base+4092n) return [at,8n];
    slow++;
    data.setUint32(8192+Number(at-base),Number(value),true);
    return [0n,0n];
  };
  const out=createPulmuOptimizer(mod)({...request,maximum:66n});
  const {f}=new WebAssembly.Instance(out.module,{env}).exports;
  index[Number(base>>12n)]=2;
  const stack=new Uint8Array(memory.buffer,8192,4096);
  for (const mode of ["private","release","shared","split","fault","high"]) {
    slow=0;
    release=mode==="release";
    env.leaseTags.value=mode==="shared"?0:2048;
    regs.fill(0n);
    regs[PC]=input.start;
    regs[LOCK]=lock;
    regs[1]=0x9abcdef0n;
    regs[2]=0x76543210n;
    regs[3]=mode==="fault"?0n:other;
    regs[4]=base+(mode==="split"?4092n:mode==="high"?0x100000100n:256n);
    regs[6]=0x13572468n;
    regs[7]=0x7fffffffn;
    writeFlags(regs,0xad7n);
    ref.cpu.frame.set(regs);
    stack.fill(0x55);
    ref.data.fill(0x55,98304,102400);
    assert.equal(f(frame,input.start,1n,0n,36n),ref.run(36n),mode);
    assert.deepEqual(regs,ref.cpu.frame,mode);
    assert.deepEqual(stack,ref.data.subarray(98304,102400),mode);
    if(mode==="release" || mode==="shared")assert(slow>0,mode);
    if(mode==="private")assert.equal(slow,0);
  }
});

function repeatedFieldFixture(mod, change=false, reverse=false) {
  function jump(pc,body,to) {
    const text=body.replaceAll(" ","");
    const offset=Buffer.alloc(4);
    offset.writeInt32LE(to-pc-text.length/2-5);
    return [pc,text+"e9"+offset.toString("hex")];
  }
  // The first and third blocks read [ESI], [ESI+4] and [ESI+8].
  // FSTP and the integer store between them both target the stack.
  const {input,request,result:ordinary}=profiledRegion(mod,false,[
    [0,10,1000],[4096,3,1000],[64,10,1000],[4160,2,1000],
  ],[
    jump(0,reverse
      ? "d94704 d84e04 d907 d80e dec1 d94708 d84e08 dec1 d95c2408"
      : "d94604 d84f04 d906 d80f dec1 d94608 d84f08 dec1 d95c2408",4096),
    jump(4096,change?"89fe 894c240c":"8b4500 894c240c",64),
    jump(64,"d94304 d84e04 d903 d80e dec1 d94308 d84e08 dec1 d95c2410",4160),
    jump(4160,"42",0),
  ]);
  const result=createPulmuOptimizer(mod)({...request,maximum:66n});
  assert.equal(result.metrics.traceLoops,1);
  return {input,result,ordinary};
}

for (const reverse of [false,true]) test(
  "region value numbers preserve the base, fuel and fault order for input "+(reverse?2:1),()=>{
  const mod=modules[1][1];
  const {input,result}=repeatedFieldFixture(mod,false,reverse);
  assert.equal(result.metrics.regionAddresses,3);
  assert.equal(result.metrics.regionLoads,3);
  assert.equal(result.metrics.regionAliasGuards,1);
  assert.equal(repeatedFieldFixture(mod,true,reverse).result.metrics.regionAddresses??0,0);
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20), data=new DataView(memory.buffer);
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const sp=0x28100n, gate=0x70000n, base=0x30000n, right=0x40000n, other=0x50000n;
  const physical=va=>pages.get(va&-4096n)+Number(va&4095n);
  const pages=new Map([[sp-256n,11*4096],[right,10*4096],[other,9*4096],[gate,7*4096]]);
  const ref=paged(mod,input,{longMode:false,reference:true,lock:24576n,versionedLocks:true});
  const mirror=new DataView(ref.data.buffer);
  const view=new Uint8Array(memory.buffer);
  let left,mode;
  const reads=[],writes=[];
  env.m2=(_frame,addr)=>{
    reads.push(addr);
    if(addr===gate) {
      if(mode==="fault") return [addr,7n];
      if(mode==="revoke" || mode==="shared") {
        env.leaseTags.value=0;
        data.setFloat32(physical(left+4n),11,true);
      }
    }
    return [BigInt(data.getUint32(physical(addr),true)),0n];
  };
  env.m6=(_frame,addr,value)=>{
    writes.push(addr);
    data.setUint32(physical(addr),Number(value),true);
    return [0n,0n];
  };
  const {f}=new WebAssembly.Instance(result.module,{env}).exports;
  // The two intervening writes cover [264,272). Alias one physical
  // page at different VAs, including both adjacent non-overlaps.
  const aliases=[
    ["disjoint",512,6],["before",252,6],["after",272,6],
    ["same",264,30],["partial",254,3],["both",260,28],["last",268,12],
  ];
  pages.set(base+4096n,12*4096);
  for(const [kind,loc,expected] of [["private",128],["split",4088],...aliases,
      ["shared",128],["revoke",128],["fault",128]]) {
    mode=kind;
    left=base+BigInt(loc);
    pages.set(base,(expected===undefined?8:11)*4096);
    for(const [va,pa] of pages) {
      index[Number(va>>12n)]=va===gate || va===base+4096n?0:pa/4096;
      ref.space.map(va,BigInt(pa),3);
    }
    for(let budget=0n;budget<=25n;++budget) {
      regs.fill(0n);
      regs[PC]=input.start;
      regs[LOCK]=24576n;
      regs[FCW]=0x7fn;
      regs[FSW]=32n;
      regs[FTW]=0xffffn;
      regs[1]=0x40e00000n;
      regs[3]=other;
      regs[4]=sp;
      regs[5]=gate;
      regs[6]=left;
      regs[7]=right;
      writeFlags(regs,0x202n);
      view.fill(0,7*4096,13*4096);
      for(const [va,vals] of [[left,[1,2,3]],[right,[2,3,4]],[other,[1,1,1]]])
        vals.forEach((x,i)=>data.setFloat32(physical(va+BigInt(i*4)),x,true));
      ref.data.set(view.subarray(7*4096,13*4096),7*4096);
      ref.cpu.frame.set(regs);
      env.leaseTags.value=kind==="shared"?0:2048;
      reads.length=writes.length=0;
      const ran=f(frame,input.start,1n,0n,budget);
      const label=[kind,budget,ran].join("/");
      assert(ran<=budget,label);
      if(budget===25n) assert.equal(ran,kind==="fault"?10n:25n,label);
      if(ran>10n && (kind==="revoke" || kind==="shared")) {
        assert.equal(ref.run(10n),10n,label);
        mirror.setFloat32(physical(left+4n),11,true);
        assert.equal(ref.run(ran-10n),ran-10n,label);
      } else if(ran) assert.equal(ref.run(ran),ran,label);
      // The raw JIT also reports a precise deopt reason and fault VA.
      const actual=regs.slice();
      actual[STOP]=ref.cpu.frame[STOP];
      actual[FAULT]=ref.cpu.frame[FAULT];
      assert.deepEqual(actual,ref.cpu.frame,label);
      assert.deepEqual(view.subarray(7*4096,13*4096),ref.data.subarray(7*4096,13*4096),label);
      if(budget===25n) {
        assert.equal(reads.filter(va=>va===gate).length,1,label);
        if(kind==="fault") {
          assert.equal(regs[PC],input.start+4096n);
          assert.equal(regs[STOP],7n);
          assert.equal(regs[FAULT],gate);
          assert.equal(data.getFloat32(physical(sp+8n),true),20);
        } else if(kind==="shared" || kind==="revoke") {
          assert.equal(data.getFloat32(physical(sp+16n),true),15);
          assert(reads.includes(left+4n));
          assert.equal(writes.filter(va=>va===sp+12n).length,1);
        } else {
          assert.deepEqual(reads,kind==="split"?[left+8n,gate,left+8n]:[gate],label);
          assert.equal(data.getFloat32(physical(sp+16n),true),expected??6,label);
        }
      }
    }
  }
});

test("region value numbers preserve the exact prefix when either later stack write faults",()=>{
  const mod=modules[1][1];
  const {input,ordinary}=repeatedFieldFixture(mod);
  const setup={longMode:false,lock:1024n,versionedLocks:true};
  const pages={promotions:false,observe(_bytes,_mode,_limit,offer,_shared,at) {
    if(at===input.start) offer({...ordinary,starts:[0]});
    return {close(){},publish(){}};
  }};
  const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
  const ref=paged(mod,input,{...setup,reference:true});
  const init=jit.cpu.frame.slice();
  jit.cpu.frame[PC]=input.start+8191n;
  assert.equal(jit.run(1n),1n);
  for(const vm of [jit,ref]) vm.space.unmap(input.dataBase+4096n);
  init[FCW]=0x7fn;
  init[FSW]=32n;
  init[FTW]=0xffffn;
  init[1]=0x40e00000n;
  init[3]=input.dataBase+0x300n;
  init[5]=input.dataBase+0x400n;
  init[6]=input.dataBase+0x100n;
  init[7]=input.dataBase+0x200n;
  for(const [offset,done] of [[128,25],[4084,11],[4080,21]]) {
    init[4]=input.dataBase+BigInt(offset);
    for(let fuel=0n;fuel<=25n;++fuel) {
      for(const vm of [jit,ref]) {
        vm.data.fill(0,98304,102400);
        const data=new DataView(vm.data.buffer,98304,4096);
        for(const [i,vals] of [[1,[1,2,3]],[2,[2,3,4]],[3,[1,1,1]]])
          vals.forEach((x,j)=>data.setFloat32(256*i+4*j,x,true));
        vm.cpu.frame.set(init);
      }
      const label=[offset,fuel].join("/");
      const retired=jit.run(fuel);
      assert.equal(retired,ref.run(fuel),label);
      assert.equal(retired,BigInt(Math.min(Number(fuel),done)),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
      if(fuel>=9n)assert.equal(new DataView(jit.data.buffer,98304).getFloat32(offset+8,true),20,label);
      if(fuel>done)assert.equal(jit.get(FAULT),input.dataBase+4096n,label);
    }
  }
  assert(jit.cpu.counters().tier2Retired>0n);
});

function branchWalk(mod,wide,down,crossing,cc="85") {
  const rex=wide?"48":"";
  function transfer(pc,body,to,jump) {
    const code=Buffer.from(body+"0f"+jump+"00000000","hex");
    code.writeInt32LE(to-pc-code.length,code.length-4);
    return [pc,code.toString("hex")+"f4"];
  }
  const target=crossing?4096:64;
  return profiledRegion(mod,wide,[[0,4,1000,977],[target,3,977,961]],[
    transfer(0,rex+"8b470c"+rex+"8d4f08"+rex+"3bc3",target,"84"),
    transfer(target,rex+(down?"83ef18":"83c718")+rex+"3bfe",0,cc),
  ]);
}

test("region induction projects only complete trips before the first failing predicate",()=>{
  const mod=modules[1][1];
  for(const wide of [false,true]) for(const down of [false,true]) {
    const cc=down?"8f":"82";
    const {input,result}=branchWalk(mod,wide,down,false,cc);
    assert.equal(result.metrics.regionScans,1);
    const setup={longMode:wide,lock:1024n,versionedLocks:true};
    const pages={promotions:false,observe(_bytes,_mode,_limit,offer,_shared,at) {
      if(at===input.start) offer({...result,starts:[0]});
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
    const ref=paged(mod,input,{...setup,reference:true});
    const init=jit.cpu.frame.slice();
    jit.cpu.frame[PC]=input.start+8191n;
    assert.equal(jit.run(1n),1n);
    for(const vm of [jit,ref]) vm.space.unmap(input.dataBase+4096n);
    init[3]=wide?0x8000000080000000n:0x80000000n;
    init[0]=init[1]=0xfeedface00000000n;
    writeFlags(init,0xad7n);
    const step=down?-24n:24n;
    for(const stop of [0,1,4,12]) for(const start of [512,down?48:4040]) {
      init[7]=input.dataBase+BigInt(start)-12n;
      init[6]=init[7]+step*9n;
      for(const vm of [jit,ref]) {
        vm.data.fill(0,98304,102400);
        const data=new DataView(vm.data.buffer,vm.data.byteOffset+98304,4096);
        for(let j=0;j<stop;j++) {
          const at=start+j*Number(step);
          if(at<0 || at>4088) break;
          data.setBigUint64(at,init[3],true);
        }
      }
      for(let fuel=0n;fuel<=67n;fuel++) {
        for(const vm of [jit,ref]) vm.cpu.frame.set(init);
        const label=[wide,down,stop,start,fuel].join("/");
        assert.equal(jit.run(fuel),ref.run(fuel),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      }
    }
    assert(jit.cpu.counters().tier2Retired>0n);
  }
});

test("region induction samples every shared read and changes pages at the original load",()=>{
  const mod=modules[1][1];
  for(const wide of [false,true]) for(const down of [false,true]) {
    const {input,request}=branchWalk(mod,wide,down,true);
    const result=createPulmuOptimizer(mod)({...request,maximum:2n,atomicEpoch:true});
    assert.equal(result.metrics.regionScans,1);
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const regs=new BigUint64Array(memory.buffer,0,128),data=new DataView(memory.buffer);
    const base=wide?0x120000000n:0x30000n;
    const next=base+(down?-4096n:4096n);
    const host=32768n,other=61440n;
    const step=down?-24n:24n;
    const first=base+(down?48n:4040n);
    let denied,stopAt;
    const calls=[];
    const env={memory,epochAddress:2048n,tagOffset:2560,version:()=>7n,
      page:(address,access)=>{
        assert.equal(access,1);
        const va=address&~4095n;
        calls.push(va);
        assert(va===base || va===next);
        if(va===base) return host;
        if(denied) return -1n;
        // Only after this mapping is requested can the next page change.
        const at=Number(other+first+step*BigInt(stopAt)-next);
        data.setBigUint64(at,4n,true);
        return other;
      }};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    env.leaseTags.value=0;
    const {f}=new WebAssembly.Instance(result.module,{env}).exports;
    for(const saturated of [true,false]) for(denied of [true,false])
      for(stopAt of [3,4,7]) {
        const label=[wide,down,saturated,denied,stopAt].join("/");
        const version=saturated?0xfffffffffffffffen:42n;
        data.setBigUint64(2048,7n,true);
        data.setBigUint64(8192,version,true);
        regs.fill(0n);
        regs[3]=7n;
        regs[7]=first-12n;
        regs[6]=regs[7]+8n*step;
        regs[LOCK]=8192n;
        regs[PC]=input.start;
        calls.length=0;
        for(let j=0n;j<8n;++j){
          const at=first+step*j;
          data.setBigUint64(Number(j<3n?host+at-base:other+at-next),7n,true);
        }
        const count=f(0n,input.start,7n,0n,56n);
        assert.deepEqual(calls,[base,next],label);
        assert.equal(data.getBigUint64(8192,true),version,label);
        if(denied) {
          assert.equal(count,21n,label);
          assert.equal(regs[PC],input.start,label);
          assert.equal(regs[STOP],7n,label);
          assert.equal(regs[STOP+1],first+step*3n,label);
          assert.equal(regs[1],first+step*2n-4n,label);
        } else {
          assert.equal(count,BigInt(7*stopAt+4),label);
          assert.equal(regs[STOP],1n,label);
          assert.equal(regs[0],4n,label);
          assert.equal(regs[1],first+BigInt(stopAt)*step-4n,label);
        }
      }
  }
});

test("region induction stops on the original crossing and commits only its prefix",()=>{
  const mod=modules[1][1];
  for(const wide of [false,true]) for(const down of [false,true]) {
    const {input,request}=branchWalk(mod,wide,down,true);
    const compile=atomicEpoch=>createPulmuOptimizer(mod)({...request,atomicEpoch,maximum:66n});
    const ordinary=compile(false),atomic=compile(true);
    assert.equal(ordinary.metrics.regionScans,0);
    assert.equal(atomic.metrics.regionScans,1);
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n,regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
    const env={memory,version:()=>data.getBigUint64(2048,true),lowPages:65536n,tagOffset:2048,
      epochAddress:2048n,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    const base=wide?0x110030000n:0x30000n;
    const host=32768n;
    cacheTranslation(new BigUint64Array(memory.buffer),768,base,host,3,24576n,0n);
    index[Number(base>>12n)]=Number(host>>12n);
    env.leaseTags.value=2048;
    const plain=new WebAssembly.Instance(ordinary.module,{env}).exports.f;
    const scan=new WebAssembly.Instance(atomic.module,{env}).exports.f;
    const offset=down?512:128,step=down?-24:24;
    for(const mismatch of [0,3,8]) for(const stale of [false,true]) {
      data.setBigUint64(2048,stale?2n:1n,true);
      for(let j=0;j<9;++j)
        data.setBigUint64(Number(host)+offset+j*step,j===mismatch?88n:7n,true);
      for(const fuel of [0n,6n,7n,13n,14n,15n,21n,43n,56n]) {
        function invoke(f) {
          regs.fill(0n);
          regs[PC]=input.start;
          regs[LOCK]=24576n;
          regs[3]=7n;
          regs[7]=base+BigInt(offset)-12n;
          regs[6]=regs[7]+BigInt(8*step);
          writeFlags(regs,0xad7n);
          return [f(frame,input.start,1n,0n,fuel),regs.slice()];
        }
        const expected=invoke(plain),result=invoke(scan);
        const label=[wide,down,mismatch,stale,fuel].join("/");
        assert.deepEqual(result,expected,label);
        if(stale && mismatch && fuel>=7n) {
          assert.equal(result[0],4n,label);
          assert.equal(regs[STOP],9n,label);
          assert.equal(regs[PC],input.start+4096n,label);
        }
      }
    }
  }
});

function scaledWalk(mod,wide,down,after,branch=undefined) {
  const rex=wide?"48":"";
  const update=rex+(down?"83ef01":"83c701"),field="8b44bb0c";
  function transfer(pc,body,to,cc=undefined) {
    const code=Buffer.from(body+(cc?"0f"+cc:"e9")+"00000000","hex");
    code.writeInt32LE(to-pc-code.length,code.length-4);
    return [pc,code.toString("hex")+(cc?"f4":"")];
  }
  return profiledRegion(mod,wide,[
    [0,2,1000],[4096,2,1000],[64,2,1000],[4160,2,1000,branch?980:undefined],
  ],[
    transfer(0,after?update:field,4096),transfer(4096,after?field:update,64),
    transfer(64,"01c1",4160),transfer(4160,rex+"3bfa",0,branch),
  ]);
}

test("region induction keeps exact signed and unsigned exits, short budgets and last-page faults",()=>{
  const mod=modules[1][1];
  for(const wide of [false,true]) for(const down of [false,true]) for(const after of [false,true]) {
    const cc=after?(down?"8f":"8c"):(down?"87":"82");
    const {input,result}=scaledWalk(mod,wide,down,after,cc);
    const mode=[wide,down,after,cc].join("/");
    assert.equal(result.metrics.traceLoops,1,mode);
    assert.equal(result.metrics.regionRanges,1,mode);
    const setup={longMode:wide,lock:1024n,versionedLocks:true};
    const pages={promotions:false,observe(_bytes,_mode,_limit,offer,_shared,at) {
      if(at===input.start) offer({...result,starts:[0]});
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
    const ref=paged(mod,input,{...setup,reference:true});
    const init=jit.cpu.frame.slice();
    jit.cpu.frame[PC]=input.start+8191n;
    assert.equal(jit.run(1n),1n);
    for(const vm of [jit,ref]) {
      vm.space.unmap(input.dataBase+4096n);
      for(let j=0;j<4096;++j) vm.data[98304+j]=j*7+13;
    }
    const delta=down?-1n:1n;
    for(const turns of [1n,3n,6n]) for(const offset of [256,4084,4085,4092,4093,4,3]) {
      const index=after?(down?2n:-2n):8n;
      init[3]=input.dataBase+BigInt(offset)-12n-(index+(after?delta:0n))*4n;
      init[7]=BigInt.asUintN(wide?64:32,index);
      init[2]=BigInt.asUintN(wide?64:32,index+delta*turns);
      for(let fuel=0n;fuel<=8n*turns;++fuel) {
        for(const vm of [jit,ref]) vm.cpu.frame.set(init);
        const label=[mode,offset,turns,fuel].join("/");
        const ran=jit.run(fuel);
        assert.equal(ran,ref.run(fuel),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      }
    }
    assert(jit.cpu.counters().tier2Retired>0n,mode);
  }
});

test("region induction only consumes consecutive bytes of the certified translation",()=>{
  const mod=modules[1][1];
  for(const wide of [false,true]) for(const down of [false,true]) {
    const {input,request}=scaledWalk(mod,wide,down,false);
    const result=createPulmuOptimizer(mod)({...request,maximum:66n});
    assert.equal(result.metrics.regionRanges,1);
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n,regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
    const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    const reads=[];
    const base=wide?0x110030000n:0x30000n;
    const mark=Number(frame+2048n+(((base>>9n)^(base>>15n))&504n));
    data.setBigUint64(mark+512,8n*4096n,true);
    env.m2=(_frame,addr)=>{
      reads.push(addr);
      return [99n,0n];
    };
    let action;
    env.version=()=>{
      // The first transition is after the first load. Evicting a tag
      // doesn't change the private mapping, losing the lease does.
      if(action==="revoke") env.leaseTags.value=0;
      if(action==="evict") {
        if(!wide) index[Number(base>>12n)]=0;
        data.setBigUint64(mark,0n,true);
        data.setUint32(8*4096+(down?124:132),72,true);
      }
      action=undefined;
      return 1n;
    };
    const {f}=new WebAssembly.Instance(result.module,{env}).exports;
    for(const kind of ["hit","no-lease","rights","cross","split","revoke","evict"]) {
      action=kind;
      const step=down?-4n:4n;
      const start=base+(kind==="cross"?(down?4n:4088n):kind==="split"?4093n:128n);
      const label=[wide,down,kind].join("/");
      reads.length=0;
      regs.fill(0n);
      regs[PC]=input.start;
      regs[LOCK]=24576n;
      regs[3]=start-12n-8n*4n;
      regs[7]=8n;
      writeFlags(regs,0x202n);
      env.leaseTags.value=kind==="no-lease"?0:2048;
      if(!wide)index[Number(base>>12n)]=kind==="rights"?0:8;
      data.setBigUint64(mark,base|(kind==="rights"?2n:1n),true);
      const addresses=[];
      let expected=0n;
      for(let j=0n;j<4n;j++) {
        const addr=start+step*j;
        if(kind==="no-lease" || kind==="rights" || (kind==="revoke" && j>0n) ||
           addr<base || addr>base+4092n) {
          addresses.push(addr);
          expected+=99n;
        } else {
          data.setUint32(8*4096+Number(addr-base),Number(j+1n),true);
          expected+=kind==="evict" && j===1n?72n:j+1n;
        }
      }
      assert.equal(f(frame,input.start,1n,0n,32n),32n,label);
      assert.equal(action,undefined,label);
      assert.equal(regs[1],expected,label);
      assert.deepEqual(reads,addresses,label);
    }
  }
});

test("region SSA reuses a GPR expression and folds only the proven branch after a checked load",()=>{
  function jump(pc,body,target) {
    const input=Buffer.from(body.replaceAll(" ","")+"e900000000","hex");
    input.writeInt32LE(target-pc-input.length,input.length-4);
    return [pc,input.toString("hex")];
  }
  for(const wide of [false,true]) for(const constant of [false,true]) {
    // EAX=ESI+EDX, EDI=constant or input, EBP=EDX+ESI. The
    // intervening ECX load must fault before the final comparison.
    const path=profiledRegion(modules[1][1],wide,[
      [0,3,1000],[4096,2,1000],[64,2,1000],[4160,2,1000,999],
    ],[
      jump(0,"8d0416 "+(constant?"bf01000000":"89f7"),4096),
      jump(4096,"8d2c32",64),jump(64,"8b0b",4160),
      [4160,"83ff01 0f84b7efffff cc"],
    ],[],0,{foldRegion:true});
    assert.equal(path.result.metrics.traceLoops,1);
    const live=createPulmuOptimizer(modules[1][1])(path.request);
    assert.equal(live.metrics.regionDeadNodes,undefined);
    assert.equal(live.metrics.regionBranches,undefined);
    assert(path.result.metrics.regionExpressions>0);
    assert(path.result.metrics.regionDeadNodes>0);
    assert.equal(path.result.metrics.regionBranches??0,Number(constant));
    for(const side of [0,1,0xffffffffn]) {
      path.compare({side,fuel:29,flags:0xad7n});
      path.compare({side,fuel:13,flags:0x202n,fault:true});
    }
  }
  for (const wide of [false,true]) {
    // INC changes every arithmetic flag except carry. ADC must
    // still see that carry after a checked load, including a fault
    // on the first iteration and short exits just before the ADC.
    const path=profiledRegion(modules[1][1],wide,[
      [0,3,1000],[4096,3,1000],[64,3,1000],[4160,2,1000,999],
    ],[
      jump(0,"8d0416 bf01000000",4096),
      jump(4096,"8d2c32 ffc7",64),jump(64,"8b0b 83d100",4160),
      [4160,"83ff02 0f84b7efffff cc"],
    ],[],0,{foldRegion:true});
    assert.equal(path.result.metrics.traceLoops,1);
    assert(path.result.metrics.regionExpressions>0);
    for (const flags of [0x202n,0xad7n]) {
      path.compare({side:0xffffffffn,flags,fuel:37});
      path.compare({side:1,flags,fuel:13,fault:true});
    }
  }
});

function wordPairRegion(mod,read="d9442408",middle="d9e0",store="d95c2408") {
  function jump(pc,body,to) {
    const bits=Buffer.from(body+"e900000000","hex");
    bits.writeInt32LE(to-pc-bits.length,bits.length-4);
    return [pc,bits.toString("hex")];
  }
  // FSTP m32, reload the rounded word, change its sign and overwrite it.
  const {input,request,result:ordinary}=profiledRegion(mod,false,[
    [0,6,1000],[4096,2,1000],[64,2,1000],[4160,2,1000],
  ],[
    jump(0,"d906d95c2408"+read+middle+store,4096),
    jump(4096,"42",64),jump(64,"42",4160),jump(4160,"42",0),
  ],[],0,{pruneStores:true});
  const result=createPulmuOptimizer(mod,{pruneStores:true})({...request,maximum:66n});
  assert.equal(createPulmuOptimizer(mod)({...request,maximum:66n}).metrics.deadStores??0,0);
  assert.equal(result.metrics.traceLoops,1);
  return {input,result,ordinary};
}

test("a private x87 overwrite retains ordered stores without a lease, on faults and on a code alias",()=>{
  const mod=modules[1][1],{input,result}=wordPairRegion(mod);
  assert.equal(result.metrics.deadStores,1);
  // Partial cover, another input and a new arithmetic guard each
  // make the first value visible before the second store.
  for(const args of [[undefined,undefined,"d95c240a"],["d944240a"],[undefined,"d8c0"]])
    assert.equal(wordPairRegion(mod,...args).result.metrics.deadStores??0,0);
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20), data=new DataView(memory.buffer);
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const sp=0x28100n,source=0x30000n,slot=sp+8n;
  const ref=paged(mod,input,{longMode:false,reference:true,lock:24576n,versionedLocks:true});
  ref.space.map(source,8n*4096n,3);
  ref.space.map(sp-256n,9n*4096n,3);
  const physical=a=>(a===source?8:9)*4096+Number(a&4095n);
  const view=new Uint8Array(memory.buffer);
  let mode;
  const reads=[],writes=[];
  env.m2=(_frame,addr)=>{
    reads.push(addr);
    if(addr===source && mode==="revoke") env.leaseTags.value=0;
    return [BigInt(data.getUint32(physical(addr),true)),0n];
  };
  env.m6=(_frame,addr,value)=>{
    assert.equal(addr,slot);
    writes.push(value);
    if(mode==="first" || (mode==="second" && writes.length===2))return [addr,7n];
    data.setUint32(physical(addr),Number(value),true);
    return [mode==="alias"?1n:0n,0n];
  };
  const {f}=new WebAssembly.Instance(result.module,{env}).exports;
  for(const kind of ["private","revoke","shared","first","second","alias","subnormal"]) {
    mode=kind;
    index[Number(source>>12n)]=kind==="revoke"?0:8;
    index[Number(sp>>12n)]=9;
    for(const word of [0,0x80000000,0x3fa00000,0x80800000]) {
      regs.fill(0n);
      regs[PC]=input.start;
      regs[LOCK]=24576n;
      regs[FCW]=0x7fn;
      regs[FSW]=32n;
      regs[FTW]=0xffffn;
      regs[4]=sp;
      regs[6]=source;
      writeFlags(regs,0x202n);
      data.setUint32(physical(source),kind==="subnormal"?1:word,true);
      data.setUint32(physical(slot),0xcccccccc,true);
      ref.data.set(view.subarray(8*4096,10*4096),8*4096);
      ref.cpu.frame.set(regs);
      env.leaseTags.value=["private","revoke","subnormal"].includes(kind)?2048:0;
      reads.length=writes.length=0;
      const ran=f(frame,input.start,1n,0n,12n);
      const label=[kind,word,ran].join("/");
      assert.equal(ran,({first:0n,second:2n,alias:2n,subnormal:0n})[kind]??12n,label);
      if(ran) assert.equal(ref.run(ran),ran,label);
      const actual=regs.slice();
      actual[STOP]=ref.cpu.frame[STOP];
      actual[FAULT]=ref.cpu.frame[FAULT];
      assert.deepEqual(actual,ref.cpu.frame,label);
      assert.deepEqual(view.subarray(8*4096,10*4096),ref.data.subarray(8*4096,10*4096),label);
      if(kind==="private" || kind==="subnormal") {
        assert.deepEqual(writes,[],label);
        assert.deepEqual(reads,[],label);
      } else if(kind==="first" || kind==="alias") {
        assert.deepEqual(writes,[BigInt(word)],label);
        assert.equal(regs[STOP],kind==="alias"?9n:26n,label);
      } else {
        assert.deepEqual(writes,[BigInt(word),BigInt((word^0x80000000)>>>0)],label);
        assert(reads.includes(slot),label);
        if(kind==="second") assert.equal(regs[STOP],26n,label);
      }
    }
  }
});

test("a private x87 overwrite exposes the first value at every short budget and later store fault",()=>{
  const mod=modules[1][1];
  for (const dst of [8,10,12]) {
    const {input,ordinary}=wordPairRegion(mod,undefined,undefined,"d95c24"+dst.toString(16).padStart(2,"0"));
    const setup={longMode:false,lock:1024n,versionedLocks:true};
    const pages={promotions:false,observe(_bytes,_mode,_limit,offer,_shared,at) {
      if(at===input.start) offer({...ordinary,starts:[0]});
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
    const ref=paged(mod,input,{...setup,reference:true});
    const init=jit.cpu.frame.slice();
    jit.cpu.frame[PC]=input.start+8191n;
    assert.equal(jit.run(1n),1n);
    for(const vm of [jit,ref]) vm.space.unmap(input.dataBase+4096n);
    init[FCW]=0x7fn;
    init[FSW]=32n;
    init[FTW]=0xffffn;
    init[6]=input.dataBase+256n;
    for(const offset of [128,4084,4085]) {
      const done=offset>4084?1:offset+dst>4092?4:12;
      init[4]=input.dataBase+BigInt(offset);
      for(let fuel=0n;fuel<=12n;++fuel) {
        for(const vm of [jit,ref]) {
          vm.data.fill(0,98304,102400);
          const data=new DataView(vm.data.buffer,98304,4096);
          data.setFloat32(256,1.25,true);
          vm.cpu.frame.set(init);
        }
        const label=[offset,dst,fuel].join("/");
        const retired=jit.run(fuel);
        assert.equal(retired,ref.run(fuel),label);
        assert.equal(retired,BigInt(Math.min(Number(fuel),done)),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
        if(retired>=2n && retired<5n)
          assert.equal(new DataView(jit.data.buffer,98304).getFloat32(offset+8,true),1.25,label);
        if(fuel>done)assert.equal(jit.get(FAULT),input.dataBase+4096n,label);
      }
    }
    assert(jit.cpu.counters().tier2Retired>0n);
  }
});

test("a region forwards a saved stack dword only while its private lease is live",()=>{
  // First overwrite EDI to force a copy. Then write EDX so the
  // callee can consume the same EDI version as the caller's store.
  for(const move of ["89f7","89f2"]) {
    const mod=modules[1][1];
    const {input,request}=profiledRegion(mod,false,[
      [0,3,1000],[4096,2,1000],[16,2,1000],[4112,3,1000],
    ],[
      [0,"897c24fc "+move+" e9f50f0000"],
      [4096,"8b03 e909f0ffff"],       // possible lease revocation
      [16,"8b7c24fc e9f70f0000"],     // reload the saved dword
      [4112,"894c24f8 83c701 e9e4efffff"],
    ]);
    const result=createPulmuOptimizer(mod)({...request,maximum:66n});
    assert.equal(result.metrics.traceLoops,1);
    assert.equal(result.metrics.forwardedLoads,1);
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
    const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    const sp=0x28100n;
    let revoke=false,reads=0;
    env.m2=(_frame,addr)=>{
      if (addr===0x70000n) {
        if (revoke) {
          env.leaseTags.value=0;
          data.setUint32(8192+0xfc,0x13579bdf,true);
        }
        return [77n,0n];
      }
      assert.equal(addr,sp-4n);
      reads++;
      return [BigInt(data.getUint32(8192+0xfc,true)),0n];
    };
    env.m6=(_frame,addr,value)=>{
      assert.equal(addr,sp-8n);
      data.setUint32(8192+0xf8,Number(value),true);
      return [0n,0n];
    };
    const {f}=new WebAssembly.Instance(result.module,{env}).exports;
    index[0x28]=2;
    for(revoke of [false,true]) {
      reads=0;
      regs.fill(0n);
      regs[PC]=input.start;
      regs[LOCK]=12288n;
      regs[1]=48n;
      regs[3]=0x70000n;
      regs[4]=sp;
      regs[6]=2n;
      regs[7]=0xfedcba9887654321n;
      env.leaseTags.value=2048;
      assert.equal(f(frame,input.start,1n,0n,10n),10n);
      assert.equal(regs[PC],input.start);
      assert.equal(regs[7],revoke?0x13579be0n:0x87654322n);
      assert.equal(reads,Number(revoke));
      assert.equal(data.getUint32(8192+0xf8,true),48);
      assert.equal(data.getUint32(8192+0xfc,true),revoke?0x13579bdf:0x87654321);
    }
  }
});

test("a PE32 call loop rebases one private stack span and rechecks the lease",()=>{
  const mod=modules[1][1];
  const {input,main,callee,optimize}=callLoopFixture(mod);
  const entries=[...new Set([5,4096,...main,...callee.map(at=>at+4096)])];
  // A scalar MOV keeps this test independent of the RMW lock service.
  input.bytes.write("8903",4096+13,"hex");
  const {module}=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:input.bytes,edges:[],callLoop:true,longMode:false,maximum:66n,shared:2});
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
  let revokeAtPoll=false,remap=false;
  const env={memory,version:()=>{
    if (revokeAtPoll) env.leaseTags.value=0;
    return 1n;
  },lowPages:65536n,tagOffset:2048,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const calls=[];
  env.m2=(_frame,addr)=>{
    calls.push(["read",addr]);
    if(addr===0x70000n){
      env.leaseTags.value=0;
      return [3n,0n];
    }
    if(remap && addr===va+4080n)return [0x87654321n,0n];
    if(remap && addr===va+4084n)return [base+32n,0n];
    return [addr,7n];
  };
  env.m6=(_frame,addr)=>{
    calls.push(["write",addr]);
    if (addr===0x70004n) {
      env.leaseTags.value=0;
      return [0n,0n];
    }
    return [addr,8n];
  };
  const {f}=new WebAssembly.Instance(module,{env}).exports;
  const base=input.start,head=base+4096n,va=0x28000n;
  const run=n=>f(frame,base,1n,0n,BigInt(n));
  const wrap=x=>BigInt.asUintN(32,x);
  function start(sp) {
    calls.length=0;
    regs.fill(0n);
    regs[PC]=head;
    regs[4]=sp;
    regs[LOCK]=12288n;
    regs[FCW]=0x37fn;
    regs[FTW]=0xffffn;
    regs[2]=0x7fffffffn;
    regs[3]=regs[7]=va+256n;
    env.leaseTags.value=2048;
    index[0x28]=index[0xfffff]=2;
    index[0x29]=index[0]=5;
    for(const p of [8192,20480]) new Uint8Array(memory.buffer,p,4096).fill(0);
    const at=Number(wrap(sp));
    data.setUint32(4096*index[at>>>12]+(at&4095),Number(base+5n),true);
  }
  for(const sp of [va+4084n,0x100000000n+va+4084n,va+4100n,4n]) {
    start(sp);
    assert.equal(run(18*31),18n*31n);
    assert.equal(regs[PC],head);
    assert.equal(regs[4],wrap(sp));
    assert.equal(regs[3],va+256n);
    assert.equal(regs[1],31n);
    assert.equal(regs[0],(base+5n)*31n);
    assert.equal(data.getUint32(8192+256,true),Number((base+5n)*31n));
    const saved=Number(wrap(sp-24n));
    assert.equal(data.getUint32(4096*index[saved>>>12]+(saved&4095),true),Number(head+9n));
    assert.deepEqual(calls,[]);
  }
  // The second arm returns to the latch with a different ESP.
  // Neither its first caller nor any later trip may use the entry's
  // fixed stack displacement after this join.
  const shifted=Buffer.from(input.bytes);
  shifted.write("83c4105bc20400",4096+24,"hex");
  const variant=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:shifted,edges:[],callLoop:true,longMode:false,maximum:66n,shared:2});
  start(va+2800n);
  regs[6]=1n;
  const side=new WebAssembly.Instance(variant.module,{env}).exports.f;
  assert.equal(side(frame,base,1n,0n,180n),180n);
  assert.equal(regs[PC],head);
  assert.equal(regs[4],va+2840n);
  assert.equal(regs[1],10n);
  assert.equal(data.getUint32(8192+2840,true),Number(base+5n));
  assert.deepEqual(calls,[]);

  // The leaf loses the lease between loading [esp+24] and RET.
  // The cached stack pointer can no longer authorize the return.
  start(va+4084n);
  regs[7]=0x70000n;
  assert.equal(run(18),5n);
  assert.equal(regs[PC],head+70n);
  assert.equal(regs[4],va+4060n);
  assert.equal(regs[STOP],7n);
  assert.deepEqual(calls,[["read",0x70000n],["read",va+4060n]]);

  // A late store may complete and release the lease before POP EBX.
  // The original stack translation remains populated and must be ignored.
  start(va+4084n);
  regs[3]=0x70004n;
  assert.equal(run(18),12n);
  assert.equal(regs[PC],head+22n);
  assert.equal(regs[4],va+4080n);
  assert.equal(regs[STOP],7n);
  assert.deepEqual(calls,[["write",0x70004n],["read",va+4080n]]);

  // Successful scalar reads can observe a different physical stack.
  // Neither the prior EBX nor the predicted return may survive.
  start(va+4084n);
  regs[3]=0x70004n;
  remap=true;
  assert.equal(run(18),14n);
  assert.equal(regs[PC],base+32n);
  assert.equal(regs[4],va+4088n);
  assert.equal(regs[3],0x87654321n);
  assert.deepEqual(calls,[["write",0x70004n],["read",va+4080n],["read",va+4084n]]);
  remap=false;

  // The page service can materialize a mapping, taking the same
  // revocation path as a scalar adapter even if the epoch is unchanged.
  const update=Buffer.from(input.bytes);
  update.write("ff03",4096+13,"hex");
  const rmw=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:update,edges:[],callLoop:true,longMode:false,maximum:66n,shared:2});
  const page=(addr,access)=>{
    calls.push(["page",addr,access]);
    env.leaseTags.value=0;
    return addr===0x70004n ? 16384n : -1n;
  };
  const mapped=new WebAssembly.Instance(rmw.module,{env:{...env,page}}).exports.f;
  start(va+4084n);
  regs[3]=0x70004n;
  data.setUint32(16388,8,true);
  assert.equal(mapped(frame,base,1n,0n,18n),12n);
  assert.equal(regs[PC],head+22n);
  assert.equal(regs[4],va+4080n);
  assert.equal(regs[STOP],7n);
  assert.equal(data.getUint32(16388,true),9);
  assert.deepEqual(calls,[["page",0x70004n,2],["read",va+4080n]]);

  // A version callback can also release the lease while preserving
  // the epoch. The next CALL has not yet pushed its return address.
  start(va+4084n);
  revokeAtPoll=true;
  assert.equal(run(18),17n);
  assert.equal(regs[PC],base);
  assert.equal(regs[4],va+4088n);
  assert.equal(regs[STOP],8n);
  assert.deepEqual(calls,[["write",va+4084n]]);
  revokeAtPoll=false;

  // Only the PUSH fits. The stack adjustment retires before the
  // unmapped CALL destination faults, without writing the next page.
  start(va+4100n);
  index[0x28]=0;
  assert.equal(run(18),2n);
  assert.equal(regs[PC],head+4n);
  assert.equal(regs[4],va+4080n);
  assert.equal(regs[STOP],8n);
  assert.deepEqual(calls,[["write",va+4076n]]);
  assert.equal(data.getUint32(20480,true),Number(va+256n));

  // ADD ECX,1 / CMP ECX,[ESP+12] / JB. Separate the add and
  // comparison at a baseline label. A private span covers the first
  // stack, but the second comparison faults on the following page.
  input.bytes.write("83c1013b4c240c72f2",5,"hex");
  const compared=optimize({tier:"tier2",entries:[5,4096,0,8,14,...callee.map(at=>at+4096).slice(1)],
    windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:input.bytes,edges:[],callLoop:true,longMode:false,maximum:66n,shared:2});
  const cmp=new WebAssembly.Instance(compared.module,{env}).exports.f;
  start(va+3000n);
  data.setUint32(8192+3016,5,true);
  assert.equal(cmp(frame,base,1n,0n,36n),36n);
  assert.equal(regs[PC],head);
  assert.equal(regs[1],2n);
  assert.equal(readFlags(regs)&0x8d5n,0x91n);
  assert.deepEqual(calls,[]);
  for(const [value,flags] of [[0xffffffffn,0x55n],[0x7fffffffn,0x894n]]) {
    start(va+4080n);
    index[0x29]=0;
    regs[1]=value;
    assert.equal(cmp(frame,base,1n,0n,18n),15n);
    assert.equal(regs[PC],base+8n);
    assert.equal(regs[STOP],7n);
    assert.equal(regs[1],wrap(value+1n));
    assert.equal(readFlags(regs)&0x8d5n,flags);
    assert.deepEqual(calls,[["read",va+4096n]]);
  }
});

test("a private x87 overwrite can be isolated on an unweighted call loop",()=>{
  const mod=modules[1][1];
  const sequence="d907d95c240cd944240cd9e0";
  const run=options=>callLoopExpression(mod,sequence,66n,options).result;
  const ordinary=run();
  assert.equal(ordinary.metrics.deadStores,0);
  for(const foldRegion of [false,true]) {
    const chosen=run({pruneStores:true,foldRegion});
    assert.equal(chosen.metrics.deadStores,1);
    assert.deepEqual(chosen.starts,ordinary.starts);
    assert.equal(run().metrics.deadStores,0);
  }
});

function callLoopExpression(mod,expression,maximum,options) {
  const {input,setup}=callLoopFixture(mod);
  const optimize=createPulmuOptimizer(mod,options);
  const base=input.start,head=base+4096n;
  const body=expression+"d95c240c d9ee d944240c d8d1 dfe0 ddd9 f6c405 7a07".replaceAll(" ","");
  const hot=9+body.length/2;
  input.bytes.fill(0xcc,4096+9,4096+64);
  input.bytes.write(body+"ddd883c4105bc3",4096+9,"hex");
  const entries=[0,5-4096,-4096,9,hot,64];
  const result=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:-4096,length:4096}],
    bytes:Buffer.concat([input.bytes.subarray(4096),input.bytes.subarray(0,4096)]),
    edges:[],callLoop:true,longMode:false,maximum,shared:2,measure:true});
  assert.deepEqual(result.starts,[0n]);
  return {head,input,result,setup};
}

test("a PE32 call loop restores x87 images at full-width stores, faults and mixed joins",()=>{
  const mod=modules[1][1];
  const {input,setup,optimize}=callLoopFixture(mod);
  const base=input.start,head=base+4096n;
  input.bytes.fill(0xcc,4096+9,4096+64);
  const put=(at,code)=>input.bytes.write(code.replaceAll(" ",""),4096+at,"hex");
  // Both arms begin with two exact words in a permuted stack.
  put(9,"d907 d94704 d9c9 85f6 7510");
  put(20,"db7f10 d95f20 83c410 5b c3"); // FSTP m80, FSTP m32
  // On the first visit FRNDINT requires the original extended image.
  // Subsequent visits bring binary32 locals to the very same FADDP.
  put(36,"85c9 7406");
  put(40,"d9c0 ddd9 eb02");
  put(46,"d9fc");
  put(48,"dec1 d9e0 d95f18 83c410 5b c3");
  const entries=[0,5-4096,-4096,9,20,36,40,46,48,64];
  const result=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:-4096,length:4096}],
    bytes:Buffer.concat([input.bytes.subarray(4096),input.bytes.subarray(0,4096)]),
    edges:[],callLoop:true,longMode:false,maximum:2n,shared:2,measure:true});
  assert.deepEqual(result.starts,[0n]);
  assert.equal(result.metrics.blocks,10);
  const pages={promotions:false,observe(_code,_mode,_limit,offer,_shared,at){
    if(at===head) offer({...result,starts:[0]});
    return {close(){},publish(){}};
  }};
  for (const side of [0,1]) for (const top of [0,3,7]) for (const fault of [false,true]) {
    const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
    const ref=paged(mod,input,{...setup,reference:true});
    const initial=jit.cpu.frame.slice(),offset=fault?4080:0;
    const before=jit.cpu.counters().tier2Retired;
    for (let fuel=0n;fuel<=90n;++fuel) {
      for (const w of [jit,ref]) {
        w.data.fill(0,98304,102400);
        const mem=new DataView(w.data.buffer);
        mem.setFloat32(98304+offset,top===3?-0:2.75,true);
        mem.setFloat32(98308+offset,-1.5,true);
        const f=w.cpu.frame;
        f.set(initial);
        f[4]=input.dataBase+2048n;
        f[FCW]=0x7fn;
        f[FSW]=BigInt((top<<11)|32);
        f[FTW]=0xffffn;
        f[2]=1000n;
        f[6]=BigInt(side);
        f[7]=input.dataBase+BigInt(offset);
      }
      const label=[side,top,fault,fuel].join("/");
      assert.equal(jit.run(fuel),ref.run(fuel),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
    }
    assert(jit.cpu.counters().tier2Retired>before);
  }
});

test("a PE32 call loop carries exact x87 words and tags down each returning branch",()=>{
  const mod=modules[1][1];
  const {input,setup,optimize}=callLoopFixture(mod);
  const base=input.start,head=base+4096n;
  input.bytes.fill(0xcc,4096+9,4096+64);
  // FLD / FLD / FADDP / FLD ST0, then select between FADD and
  // FXCH / FCHS. Both arms compare and pop both words before RET.
  input.bytes.write("d907d94704dec1d9c085f6750ad8c1ded983c4105bc3",4096+9,"hex");
  input.bytes.write("d9c9d9e0ded983c4105bc3",4096+32,"hex");
  const entries=[0,5-4096,-4096,9,22,32,64];
  const result=optimize({tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:-4096,length:4096}],
    bytes:Buffer.concat([input.bytes.subarray(4096),input.bytes.subarray(0,4096)]),
    edges:[],callLoop:true,longMode:false,maximum:2n,shared:2,measure:true});
  assert.deepEqual(result.starts,[0n]);
  const pages={promotions:false,observe(_code,_mode,_limit,offer,_shared,at){
    if(at===head) offer({...result,starts:[0]});
    return {close(){},publish(){}};
  }};
  for (const side of [0,1]) for (let top=0;top<8;top++) {
    const trip=BigInt(21+side);
    for (const [left,right,control,sticky] of [
      [1.5,-2.25,0x7f,32],[-0,-0,0x7f,32],[2**127,1,0x7f,32],
      [1,NaN,0x7f,32],[3,0.125,0x37f,32],[1,0.125,0x7f,0],
    ]) {
      const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
      const ref=paged(mod,input,{...setup,reference:true});
      const initial=jit.cpu.frame.slice();
      for (const w of [jit,ref]) {
        w.data.fill(0,98304,102400);
        const mem=new DataView(w.data.buffer);
        mem.setFloat32(98304,left,true);
        mem.setFloat32(98308,right,true);
        const f=w.cpu.frame;
        f.set(initial);
        f[FCW]=BigInt(control);
        f[FSW]=BigInt((top<<11)|sticky);
        f[FTW]=0xffffn;
        f[2]=1000n;
        f[6]=BigInt(side);
        f[7]=input.dataBase;
      }
      const label=[side,top,left,right,control,sticky].join("/");
      const before=jit.cpu.counters().tier2Retired;
      assert.equal(jit.run(trip*7n+1n),ref.run(trip*7n+1n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
      if (left===1.5 || Object.is(left,-0)) {
        assert.equal(jit.cpu.frame[PC],head,label);
        assert.equal(jit.cpu.counters().tier2Retired-before,trip*7n,label);
      }
    }
  }
});

test("a Tier 2 call loop reads the x87 status before FSTP and restores every physical image",()=>{
  const mod=modules[1][1];
  const {head,input,result,setup}=callLoopExpression(mod,"d9e8"+"d803".repeat(8),2n);
  const pages={promotions:false,observe(_code,_mode,_limit,offer,_shared,at){
    if(at===head) offer({...result,starts:[0]});
    return {close(){},publish(){}};
  }};
  for(const top of [0,3,7]) {
    for(const [value,control,precision] of [
      [-1,0x7f,32],[1,0x7f,32],[-0.125,0x7f,32],[-Infinity,0x7f,32],[NaN,0x7f,32],
      [-1,0x37f,32],[-1,0x7f,0],[-1,0x7e,32],[2**-147,0x7f,32],
    ]){
      const jit=paged(mod,input,{...setup,tier:1,pages,trace:true,warmup:2,deopt:true});
      const ref=paged(mod,input,{...setup,reference:true});
      const initial=jit.cpu.frame.slice();
      for(const w of [jit,ref]){
        w.data.fill(0,98304,102400);
        new DataView(w.data.buffer).setFloat32(98304,value,true);
        const f=w.cpu.frame;
        f.set(initial);
        f[FCW]=BigInt(control);
        f[FSW]=BigInt((top<<11)|precision|0x4700);
        f[FTW]=0xffffn;
        f[2]=200n;
        f[3]=f[7]=input.dataBase;
      }
      const label=[top,value,control,precision].join("/");
      assert.equal(jit.run(31n*8n+1n),ref.run(31n*8n+1n),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
      assert(jit.cpu.counters().tier2Retired>0n,label);
      if(value===-1&&control===0x7f&&precision===32) {
        assert.equal(jit.cpu.frame[PC],head);
        assert.equal(jit.cpu.frame[1],8n);
        assert(jit.cpu.counters().tier2Retired===31n*8n,label);
      }
    }
  }
});

test("a PE32 call loop validates both interleaved x87 inputs and keeps the first failing address",()=>{
  const mod=modules[1][1];
  // [esi+4] * [edi+4] + [esi] * [edi] + [esi+8] * [edi+8] + [esi+12]
  const expression="d94604d84f04d906d80fdec1d94608d84f08dec1d8460c";
  const {head,result}=callLoopExpression(mod,expression,66n);
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n,regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const stack=0x28000n,base=0x30000n,right=0x40000n;
  let fault;
  const reads=[];
  let replaceOnRead=false;
  const page=va=>Number(BigInt.asUintN(32,va)>>12n);
  const backing=new Map();
  const physical=va=>4096*backing.get(page(va))+Number(va&4095n);
  env.m2=(_frame,va)=>{
    reads.push(va);
    if(replaceOnRead && va===stack+4076n) data.setFloat32(physical(va),8,true);
    return va===fault ? [va,7n] : [BigInt(data.getUint32(physical(va),true)),0n];
  };
  env.m6=(_frame,va,value)=>{
    data.setUint32(physical(va),Number(value),true);
    return [0n,0n];
  };
  const {f}=new WebAssembly.Instance(result.module,{env}).exports;
  for(const left of [base+128n,base+4092n,0xfffffffcn]) {
    index.fill(0);
    backing.clear();
    backing.set(page(stack),11);
    backing.set(page(right),10);
    backing.set(page(left),6);
    if(page(left)!==page(left+12n)) backing.set(page(left+12n),8);
    for(const [key,value] of backing) index[key]=value;
    for(const [reg,items] of [[left,[1.5,2,0.5,-16]],[right,[2,1,6]]])
      items.forEach((v,i)=>data.setFloat32(physical(reg+BigInt(4*i)),v,true));
    function run(n) {
      regs.fill(0n);
      regs[PC]=head;
      regs[2]=1000n;
      regs[4]=stack+4084n;
      regs[6]=left;
      regs[7]=right;
      regs[LOCK]=12288n;
      regs[FCW]=0x7fn;
      regs[FSW]=32n;
      regs[FTW]=0xffffn;
      data.setUint32(11*4096+4084,Number(head-4096n+5n),true);
      data.setUint32(11*4096+4076,0,true);
      reads.length=0;
      env.leaseTags.value=2048;
      return f(frame,head,1n,0n,n);
    }
    fault=undefined;
    assert.equal(run(31n*8n),31n*8n);
    assert.equal(regs[PC],head);
    assert.equal(regs[0]&0xffffn,0x3120n);
    assert.equal(data.getFloat32(11*4096+4076,true),-8);
    if(left===base+128n) assert.deepEqual(reads,[]);
    // No private stack entry. A different writer can change the
    // rounded word between FSTP and FLD, reversing the comparison.
    replaceOnRead=true;
    index[page(stack)]=0;
    assert.equal(run(31n),23n);
    assert.equal(regs[0]&0xffffn,0x3020n);
    assert.equal(data.getFloat32(11*4096+4076,true),8);
    assert.equal(reads.at(-1),stack+4076n);
    replaceOnRead=false;
    index[page(stack)]=11;
    // The first page is fine. Lose the second range and fail the
    // multiply. The following loads and store must not take place.
    fault=right+4n;
    index[page(right)]=0;
    assert.equal(run(31n),6n);
    assert.equal(regs[PC],head+9n);
    assert.equal(regs[STOP],26n);
    assert.equal(reads.at(-1),fault);
    assert.equal(data.getUint32(11*4096+4076,true),0);
  }
});

test("a PE32 call loop keeps a second returning arm with a shared leaf in one activation",()=>{
  const mod=modules[1][1],base=0xeb005000n,head=base+4096n;
  const {bind,input,setup}=callLoopFixture(mod,base,false,true);
  const jit=bind(accept=>accept());
  const ref=paged(mod,input,{...setup,reference:true});
  const f=jit.cpu.frame;
  function reset(kind) {
    f.set(jit.initial);
    f[PC]=head;
    f[4]-=4n;
    f[5]=input.dataBase+16n;
    f[6]=1n;
    if(kind==="store fault") f[5]=0n;
    if(kind==="early exit") f[2]=1n;
    if(kind==="other label"||kind==="other site") {
      // Overwrite the first nested RET with either the short arm or
      // the continuation of the second call to this very same leaf.
      f[5]=f[4]-24n;
      f[7]=head+(kind==="other label"?19n:34n);
    }
    ref.cpu.frame.set(f);
    for(const w of [jit,ref]) {
      w.data.fill(0,98304,102400);
      new DataView(w.data.buffer).setUint32(98304+4084,Number(base+5n),true);
    }
  }
  // The warm-up schedules the join. Enter it once before taking
  // the counter snapshot, since an unused binding has no profile row.
  assert.equal(jit.run(18n*8n),18n*8n);
  reset("steady");
  const path=()=>jit.cpu.profile().find(e=>e.tier===2 && e.pc===head);
  const first=path();
  const limit=26n*1024n;
  assert.equal(jit.run(limit),limit);
  assert.equal(f[PC],head);
  assert.equal(f[1],1024n);
  assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),3072);
  assert.equal(path().calls-first.calls,1n);
  assert.equal(path().retired-first.retired,limit);
  for(const kind of ["steady","store fault","other label","other site","early exit"]) {
    for(let n=0n;n<=79n;n++) {
      reset(kind);
      const label=kind+"/"+n;
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(f,ref.cpu.frame,label);
      assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),label);
    }
  }
});

test("a published call loop cannot run a stale callee or resume through a stale caller",()=>{
  const mod=modules[1][1];
  for (const page of [0n,4096n]) {
    const {bind,input}=callLoopFixture(mod);
    const jit=bind(accept=>accept());
    assert.equal(jit.run(18n*512n),18n*512n);
    const before=jit.cpu.counters().tier2Retired;
    assert(before>0n);
    // Change through an alias, while retaining both original mappings.
    const alias=0x200000n;
    jit.space.map(alias,page ? 12288n : 4096n,3);
    jit.space.write(alias+(page ? 64n : 5n),Buffer.of(0xcc));
    assert.equal(jit.run(128n),page ? 5n : 16n);
    assert.equal(jit.cpu.counters().tier2Retired,before);
    assert.equal(jit.cpu.frame[PC],input.start+page+(page ? 65n : 6n));
  }
});

test("a pending call loop cannot outlive either input page or replace independent entry points",()=>{
  const mod=modules[1][1];
  for (const page of [0n,4096n]) {
    const {bind,input}=callLoopFixture(mod);
    let accept;
    const jit=bind(done=>{accept=done});
    jit.space.unmap(input.start+page);
    accept();
    assert.equal(jit.run(100n),page ? 1n : 0n);
    assert.equal(jit.stop(),10);
    assert.equal(jit.cpu.counters().tier2Retired,0n);
    assert(!jit.cpu.profile().some(e=>e.cache==="path"));
  }
});

test("a complete jump cycle needs one private job on either ISA",()=>{
  for(const longMode of [false,true]) for(const count of [3,5]) for(const invalidate of [false,true]) {
    const trip=2n*BigInt(count);
    const pending=[];
    const code=Array.from({length:count},(_,i)=>{
      const pc=i*4096, to=(i+1)%count*4096;
      const bytes=Buffer.from("ff03e900000000","hex");
      bytes.writeInt32LE(to-pc-bytes.length,3);
      return [pc,bytes.toString("hex")];
    });
    const {jit,input,jobs}=profiledPair(longMode,{
      code,groups:code.map(()=>[0]),promotionClock:false,sampleClock:()=>1,
      defer:finish=>pending.push(finish),
    });
    const f=jit.cpu.frame;
    f[3]=input.dataBase;
    const n=131072n;
    const data=new DataView(jit.data.buffer);
    assert.equal(jit.run(trip*n),trip*n);
    assert.equal(jobs.length,1);
    assert.equal(jobs[0].windows.length,count);
    assert(!jobs[0].callLoop && jobs[0].hotPath);
    if(invalidate) jit.space.unmap(input.start+8192n);
    pending.shift()();
    assert.equal(jit.run(0n),0n);
    if(invalidate) {
      assert.equal(jit.run(100n),4n);
      assert.equal(f[PC],input.start+8192n);
      assert.equal(jit.stop(),10);
      assert.equal(jit.cpu.transfers().pathInstalled,0);
      assert.equal(data.getUint32(98304,true),Number(n)*count+2);
      continue;
    }
    const before=jit.cpu.counters().tier2Retired;
    assert.equal(jit.run(4096n*trip),4096n*trip);
    assert.equal(f[PC],input.start);
    assert.equal(data.getUint32(98304,true),Number(n+4096n)*count);
    const done=jit.cpu.counters().tier2Retired-before;
    // Entry and a short final slice can account for at most one
    // full guest trip. Check actual transfers, not just the head.
    assert(done>=4095n*trip);
    assert.equal(jobs.length,1);
    const paths=jit.cpu.profile({}).filter(e=>e.cache==="path"&&e.pathTiming);
    assert.equal(paths.length,1);
    const [body]=paths;
    assert(body.pathTiming.closed);
    assert.equal(body.retired,done);
    assert.equal(body.pathTiming.blocks.length,count);
    for(const [pc,size,next] of body.pathTiming.blocks) {
      assert.equal(size,2);
      assert.equal(BigInt(next),input.start+(BigInt(pc)-input.start+4096n)%BigInt(count*4096));
    }
  }
});

test("decoded dependencies with three private owners survive late replies and a code change",()=>{
  for(const reverse of [false,true]) for(const invalid of [false,true]) {
    const pending=[];
    const {jit,input,jobs}=profiledPair(false,{
      returns:true,promotionClock:false,sampleClock:()=>1,
      code:[
        [0,"e8fb0f0000 41 39d1 72f6"],
        [4096,"53 83ec10 e837000000 d9e8 ddd8 ff03 85f6 7505 83c410 5b c3"],
        [4096+64,"8b442418 0307 c3"],
        // Three callees, each with a separately owned public entry.
        [4096+24,"e8e30f0000 e8de1f0000 e8d92f0000 83c410 5b c3"],
        [8192,"ff03 897d00 c3"],[12288,"ff03 897d00 c3"],[16384,"ff03 897d00 c3"],
      ],
      groups:[[0,5,10],[0,9,19,24,29,34,39,64],[0],[0],[0]],
      defer:finish=>pending.push({finish}),
    });
    const f=jit.cpu.frame;
    f[FCW]=0x37fn;
    f[FTW]=0xffffn;
    f[2]=0x7fffffffn;
    f[3]=f[7]=input.dataBase;
    f[5]=input.dataBase+4n;
    function drive(arm,n) {
      f[6]=BigInt(arm);
      const budget=n*(arm?30n:18n);
      assert.equal(jit.run(budget),budget);
      assert.equal(f[PC],input.start);
      assert.equal(f[4],input.sp);
    }
    drive(0,131072n);
    assert.equal(jobs.length,1);
    pending.shift().finish();
    assert.equal(jit.run(0n),0n);
    drive(1,8192n);
    const entry=j=>j.callLoop && j.entries[0]===0n && j.entries[1]===-4091n;
    let completed=1,changed=false;
    while(pending.length) {
      assert(jobs.length<32);
      for(const item of pending) item.job??=jobs[completed++];
      const {job,finish}=reverse?pending.pop():pending.shift();
      if(invalid && !changed && entry(job) && job.windows.length===5) {
        jit.space.unmap(input.start+16384n);
        changed=true;
      }
      finish();
      assert.equal(jit.run(0n),0n);
    }
    assert(jobs.some(j=>entry(j)&&j.windows.length===5));
    assert(jobs.every(j=>j.windows.length<=8 && j.entries.length<=128));
    const body=jit.cpu.profile({}).find(e=>e.cache==="path" && e.pc===input.start+4096n);
    if(invalid) {
      assert(changed);
      assert.equal(body,undefined);
      assert.equal(jit.run(128n),21n);
      assert.equal(jit.stop(),10);
      assert.equal(f[PC],input.start+16384n);
      continue;
    }
    assert(body?.pathTiming?.closed);
    for(const displacement of [8192n,12288n,16384n])
      assert(body.pathTiming.blocks.some(b=>BigInt(b[0])===input.start+displacement));
    const retired=jit.cpu.counters().tier2Retired;
    drive(1,4096n);
    drive(0,4096n);
    assert(jit.cpu.counters().tier2Retired-retired>=48n*4096n-100n);
    assert.equal(f[1],131072n+16384n);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),131072+4*8192+5*4096);
  }
});

test("a sampled callee can finish a loop across three independent baseline owners",()=>{
  for (const [invalidate,rare] of [[false,false],[true,false],[false,true]]) {
    const pending=[];
    const {jit,input,jobs}=profiledPair(false,{
      returns:true,promotionClock:false,sampleClock:()=>1,
      code:[
        [0,"e8fb0f0000 41 39d1 72f6"],
        [4096,"53 83ec10 e837000000 d9e8 ddd8 ff03 85f6 7505 83c410 5b c3"],
        [4096+64,"8b442418 0307 c3"],
        // The alternate arm calls the same outside leaf from two sites.
        [4096+24,"e8e30f0000 e8de0f0000 83c410 5b c3"],
        [8192,"ff03 897d00 c3"],
      ],
      groups:[[0,5,10],[0,9,19,24,29,34,64],[0]],
      defer:finish=>pending.push(finish),
    });
    const f=jit.cpu.frame;
    f[FCW]=0x37fn;
    f[FTW]=0xffffn;
    f[2]=0x7fffffffn;
    f[3]=f[7]=input.dataBase;
    f[5]=input.dataBase+4n;
    const count=131072n;
    function drive(arm,n) {
      f[6]=BigInt(arm);
      const budget=n*(arm?26n:18n);
      assert.equal(jit.run(budget),budget);
      assert.equal(f[PC],input.start);
      assert.equal(f[4],input.sp);
    }
    drive(0,count);
    assert.equal(jobs.length,1);
    assert.equal(jobs[0].windows.length,2);
    pending.shift()();
    assert.equal(jit.run(0n),0n);
    assert.equal(jit.cpu.transfers().pathInstalled,0);
    // Even when both calls together get fewer than a quarter of
    // the primary visits, the compiler can ask for the missing label.
    const side=rare ? count/16n : count;
    drive(1,side);
    while(pending.length) {
      assert(jobs.length<24);
      const next=jobs[jobs.length-pending.length];
      if (invalidate && next.callLoop && next.windows.length===3 &&
          next.entries[0]===0n && next.entries[1]===-4091n) {
        jit.space.unmap(input.start+8192n);
      }
      pending.shift()();
      assert.equal(jit.run(0n),0n);
    }
    const main=input.start+4096n;
    const body=jit.cpu.profile({}).find(e=>e.cache==="path" && e.pc===main);
    assert(jobs.some(j=>j.callLoop && j.windows.length===3 && j.entries[0]===0n && j.entries[1]===-4091n));
    assert(jobs.every(j=>j.tier==="tier2"));
    if (invalidate) {
      assert.equal(body,undefined);
      assert.equal(jit.run(128n),13n);
      assert.equal(jit.stop(),10);
      assert.equal(f[PC],input.start+8192n);
      assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),4*Number(count)+1);
      continue;
    }
    assert(body?.pathTiming?.closed);
    assert(body.pathTiming.blocks.some(b=>BigInt(b[0])===input.start+8192n));
    const retired=jit.cpu.counters().tier2Retired;
    drive(1,8192n);
    drive(0,8192n);
    assert(jit.cpu.counters().tier2Retired-retired>=44n*8192n-100n);
    assert.equal(f[1],count+side+16384n);
    assert.equal(new DataView(jit.data.buffer).getUint32(98304,true),Number(count+3n*side+4n*8192n));
  }
});

test("failed path discovery reports only the missing branch in request coordinates",()=>{
  for (const longMode of [false,true]) {
    const mod=modules[1][1];
    const code=[[0,"e90b000000"],[16,"e9eb0f0000"],[4096,"e9fbefffff"]];
    const rows=[[0,1,1000],[4096,1,1000]];
    const {result}=profiledRegion(mod,longMode,rows,code);
    assert(result.unsupported);
    assert.deepEqual(result.missing,[16n]);
    assert.equal(result.waitingForLabels,false);
    const complete=profiledRegion(mod,longMode,[...rows,[16,1,1000]],code);
    assert.deepEqual(complete.result.starts,[0n]);
    assert.equal(complete.result.missing,undefined);
    complete.compare({fuel:73});
  }
});

test("a call loop waits for missing nested callees and their continuations before replacing the head",()=>{
  const {input,main,callee,optimize}=callLoopFixture(modules[1][1],0x411000n,false,true);
  const entries=[...new Set([5,4096,...main,...callee.map(at=>at+4096)])];
  const job={tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:input.bytes,edges:[],callLoop:true,longMode:false,maximum:2n,shared:2};
  // A hot prefix can already close on the short return. Its votes
  // must not override an explicit wait for the other arm to join.
  const sizes=new Map([[0,1],[5,3],[4096,3],[4105,5],[4115,3],[4120,1],
    [4125,1],[4130,3],[4160,3],[4168,3]]);
  function observed(labels) {
    const weights=BigUint64Array.from(labels,(pc,i)=>{
      const taken=pc===5?995:pc===4105?50:undefined;
      return BigInt(i+1000*4096+(sizes.get(pc)??1)*2**26) |
        (taken===undefined?0n:BigInt(taken)<<35n | 1000n<<49n);
    });
    return {...job,entries:labels,hotPath:true,weights,
      advice:Uint32Array.from(labels,(pc,i)=>i+(sizes.get(pc)??1)*4096)};
  }
  // Only the graph changes. All code bytes are already available.
  for (const missing of [72,29,34]) {
    const partial=entries.filter(pc=>pc!==4096+missing);
    assert.equal(optimize({...job,entries:partial}).unsupported,true,String(missing));
    assert.deepEqual(optimize({...observed(partial),callLoop:false}).starts,[5n]);
    const failed=optimize(observed(partial));
    assert.equal(failed.unsupported,true,String(missing));
    assert.deepEqual(failed.missing,[4096n+BigInt(missing)]);
    assert.equal(failed.waitingForLabels,true);
  }
  assert.deepEqual(optimize(observed(entries)).starts,[4096n]);
  assert.deepEqual(optimize(job).starts,[4096n]);
});

test("a Tier 2 call loop requires a closed observed path and rejects unmodelled effects",()=>{
  const mod=modules[1][1];
  const {input,main,callee,optimize}=callLoopFixture(mod);
  const entries=[...new Set([5,4096,...main,...callee.map(at=>at+4096)])];
  const job={tier:"tier2",entries,windows:[{delta:0,length:4096},{delta:4096,length:4096}],
    bytes:input.bytes,edges:[],callLoop:true,longMode:false,maximum:2n,shared:2};
  assert.deepEqual(optimize(job).starts,[4096n]);
  for(const change of [
    {entries:entries.filter(pc=>pc!==4096+64)}, {entries:[5,4096]},
    {longMode:true}, {shared:false},
  ]) assert(optimize({...job,...change}).unsupported);
  for(const [at,patch] of [
    [4096+9,"0f34"], // SYSENTER
    [4096+13,"f0ff03"], // LOCK INC
    [4096+64,"ffe3"], // JMP EBX
    [4096+17,"75f6"], // cold arm enters a prior label on this path
    [0,"e8faffffff"],
  ]) {
    const bytes=Buffer.from(input.bytes);
    Buffer.from(patch,"hex").copy(bytes,at);
    assert(optimize({...job,bytes}).unsupported);
  }
  assert.deepEqual(optimize(job).starts,[4096n]);
});

function linkedPair(pages, direct=false, promoteAfter=1, baseline, tier=1, sampleClock) {
  // Warm the two indirect jumps as separate self loops. Only after
  // installation do they begin handing control to one another.
  const input=snippet("ffc0 ffe3");
  const a=input.start, b=a+4096n+96n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-4),Buffer.from("ffc1ffe2","hex")]);
  const {cpu,space}=paged(modules[1][1],input,{
    tier,warmup:2,follow:"observed",trace:!direct,deopt:true,pages,promoteAfter,baseline,sampleClock,
    lock:1024n,versionedLocks:true,
  });
  const f=cpu.frame;
  f[3]=a;
  f[2]=b;
  for (const pc of [a,b]) {
    f[PC]=pc;
    assert.equal(cpu.run(64n),64n);
    assert.equal(f[PC],pc);
  }
  f[0]=f[1]=0n;
  f[3]=b;
  f[2]=a;
  f[PC]=a;
  const ran=direct ? cpu.warmChain(0n,1048576n,space.epoch(),a) : cpu.run(1048576n);
  assert.equal(ran,1048576n);
  assert.equal(f[PC],a);
  assert.equal(f[0],262144n);
  assert.equal(f[1],262144n);
  return {a,b,cpu,space,f};
}

test("sampled linked body and transfer clocks exclude time parked in the host", () => {
  let ticks=0;
  const clock=()=>++ticks;
  const {cpu}=linkedPair(undefined,false,1,undefined,1,clock);
  ticks+=500000;
  assert.equal(cpu.run(8192n),8192n);
  const times=cpu.timings(), baseline=times[1], sameTier=times[4+4+1];
  assert(baseline.samples>500 && baseline.samples<2200);
  assert(sameTier.samples>500);
  assert.equal(baseline.calls,Number(cpu.counters().calls));
  const rows=cpu.profile().filter(row=>row.timing);
  assert(rows.length>=2);
  for (const key of ["samples","ns","retired"])
    assert.equal(rows.reduce((n,row)=>n+row.timing[key],0),baseline[key]);
  for (const row of times) assert.equal(row.ns,row.samples*1000000);
  assert.equal(times[20].samples,times.slice(0,4).reduce((n,t)=>n+t.samples,0));
  assert.equal(linkedPair().cpu.timings(),undefined);
});

test("frequent Tier 1 links share a private function and retain every entry and budget", () => {
  const published=[];
  const {a,b,cpu,f}=linkedPair({observe:()=>({publish:artifact=>published.push(artifact),close(){}})});
  const edges=[];
  cpu.drainEdges((from,to,tier,retired)=>edges.push([from,to,tier,retired]));
  assert(edges.some(([from,to,tier,n])=>from===a && to===b && tier===1 && n===2));
  assert(edges.some(([from,to,tier,n])=>from===b && to===a && tier===1 && n===2));
  assert.equal(cpu.transfers().samples,edges.length);
  cpu.drainEdges(()=>assert.fail("sample consumed twice"));
  assert.equal(published.length,2,"the combined code must stay private");
  assert(cpu.counters().calls>400000n);
  cpu.park();
  for (const start of [a,b]) {
    const before=cpu.counters();
    f[PC]=start;
    assert.equal(cpu.run(2048n),2048n);
    assert.equal(f[PC],start);
    assert.equal(cpu.counters().calls,before.calls+1n);
    assert.equal(cpu.counters().retired,before.retired+2048n);
    assert(cpu.profile().some(e=>e.pc===start && e.tier===1 && e.cache==="joined"));
  }
  f[PC]=a;
  assert.equal(cpu.run(3n),3n);
  assert.equal(f[PC],b+2n);
  assert.equal(f[0],f[1]);
  f[2]=a+128n;
  assert.equal(cpu.run(1n),1n);
  assert.equal(f[PC],a+128n);
  assert.equal(cpu.counters().tier2Retired,0n);
});

test("standalone INT3 links share a checked entry without compiling a breakpoint", () => {
  const mod=modules[1][1];
  for (const longMode of [false,true]) for (const warmup of [0,3]) {
    const input=snippet("cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    input.bytes=Buffer.alloc(4096,0xcc);
    const pc=input.entry+4095n, installs=[];
    const config={longMode,tier:1,trace:true,warmup,follow:"observed",deopt:true};
    const ref=paged(mod,input,{longMode,reference:true});
    const jit=paged(mod,input,{...config,onInstall:info=>installs.push(info)});
    function compare(target,budget) {
      for (const vm of [ref,jit]) vm.cpu.frame[PC]=target;
      const retired=jit.run(budget);
      assert.equal(retired,ref.run(budget));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      return retired;
    }
    assert.equal(compare(pc,0n),0n);
    for (let i=0; i<8; ++i) {
      for (const at of [input.entry,pc]) {
        assert.equal(compare(at,i%2 ? 1n : 1000n),1n);
        assert.equal(jit.stop(),11);
        assert.equal(jit.cpu.frame[PC],at+1n);
      }
    }
    assert.equal(jit.cpu.residency().entries,2);
    assert.equal(installs.length,0);
    // Lose execute permission on the original mapping, then replace
    // CC through a writable alias without changing the entry address.
    for (const vm of [ref,jit]) vm.space.map(input.entry,4096n,1);
    assert.equal(compare(pc,1n),0n);
    assert.equal(jit.stop(),10);
    for (const vm of [ref,jit]) {
      vm.space.map(input.entry,4096n,5);
      vm.space.map(input.entry+8192n,4096n,3);
    }
    assert.equal(compare(pc,1n),1n);
    assert.equal(jit.stop(),11);
    for (const vm of [ref,jit]) vm.space.write(pc+8192n,Buffer.of(0x90));
    assert.equal(compare(pc,1n),1n);
    assert.equal(jit.stop(),0);
    // CD 03 uses a different stop value, even at the same PC.
    for (const vm of [ref,jit]) vm.space.write(input.entry+8192n,Buffer.of(0xcd,3));
    assert.equal(compare(input.entry,4n),1n);
    assert.equal(jit.stop(),13);
    assert.equal(jit.cpu.frame[PC],input.entry+2n);
  }
});

test("PE32 CALL and RET imm16 validate the target before committing ESP", () => {
  // CALL +3, INT3 padding, RET 65535, RET, CALL EAX, PUSH ESP, POP ESP.
  const input = snippet("e803000000 cccccc c2ffff c3 ffd0 54 5c");
  input.start = input.entry = 0x401000n;
  input.dataBase = 0x8000n;
  const origin = input.start;
  for (const tier of [-1, 0, 1, 2]) {
    const vm = paged(modules[1][1], input, {reference:tier < 0, tier:Math.max(tier, 0),
      longMode:false, trace:true, deopt:false, versionedLocks:true, lock:1024n});
    const f = vm.cpu.frame, stack = Buffer.from(vm.data.buffer, 98304, 4096);
    // The high word pair encodes the complement of the last valid offset.
    const selectors = limit => (0xffffffffn - limit) << 32n | 0x00330023n;
    f[122] = 0x6000n;
    f[71] = selectors(origin + 8n);
    f[4] = 0x2104n;
    assert.equal(vm.run(1n), 1n);
    assert.equal(f[PC], origin + 8n);
    assert.equal(f[4], 0x2100n);
    assert.equal(stack.readUInt32LE(256), Number(origin) + 5);
    assert.equal(vm.run(1n), 1n);
    assert.equal(f[PC], origin + 5n);
    assert.equal(f[4], 0x12103n);
    assert.equal(vm.flags(), 0x202n);
    if (tier > 0) assert.equal(vm.cpu.counters().retired, 2n);
    if (tier === 0) {
      assert.equal(vm.cpu.transfers().directRetired, 2);
      assert.equal(vm.cpu.transfers().handlerAttempts, 0);
    }
    // Reject the target even when the stack write would also fault.
    for (const off of [0n, 12n]) for (const sp of [0x2000n, 0x2104n]) {
      f[PC] = origin + off;
      f[0] = origin + 8n;
      f[71] = selectors(origin + 7n);
      f[4] = sp;
      stack.fill(0x55);
      assert.equal(vm.run(1n), 0n);
      assert.equal(vm.stop(), 18);
      assert.equal(f[PC], origin + off);
      assert.equal(f[4], sp);
      assert.equal(stack.readUInt32LE(256), 0x55555555);
    }
    for (const off of [8n, 11n]) {
      f[PC] = origin + off;
      f[71] = selectors(origin + 31n);
      f[4] = 0x2fffn;
      assert.equal(vm.run(1n), 0n);
      assert.equal(vm.stop(), 7);
      assert.equal(f[PC], origin + off);
      assert.equal(f[4], 0x2fffn);
      f[4] = 0x2100n;
      stack.writeUInt32LE(Number(origin) + 32, 256);
      assert.equal(vm.run(1n), 0n);
      assert.equal(vm.stop(), 18);
      assert.equal(f[PC], origin + off);
      assert.equal(f[4], 0x2100n);
      // A valid offset need not have an executable mapping until fetch.
      f[71] = selectors(0xffffffffn);
      stack.writeUInt32LE(0xffff0001, 256);
      assert.equal(vm.run(1n), 1n);
      assert.equal(f[PC], 0xffff0001n);
      assert.equal(f[4], 0x2104n + (off === 8n ? 65535n : 0n));
    }
    f[PC] = origin + 12n;
    f[0] = origin + 11n;
    f[4] = 0x2104n;
    assert.equal(vm.run(2n), 2n);
    assert.equal(f[PC], origin + 14n);
    assert.equal(vm.run(1n), 1n);
    assert.equal(stack.readUInt32LE(256), 0x2104);
    stack.writeUInt32LE(0x2112, 256);
    assert.equal(vm.run(1n), 1n);
    assert.equal(f[4], 0x2112n);
  }
});

test("PE32 near stack transfers wrap ESP before adding the SS base", () => {
  const input = snippet("e800000000 c2ffff");
  input.start = input.entry = 0x400000n;
  input.dataBase = 0x100008000n;
  for (const tier of [-1, 0, 1, 2]) {
    const vm = paged(modules[1][1], input, {reference:tier < 0, tier:Math.max(tier, 0),
      longMode:false, trace:true, deopt:false});
    const f = vm.cpu.frame;
    f[122] = 0x8004n;
    f[4] = 0n;
    assert.equal(vm.run(1n), 1n);
    assert.equal(f[4], 0xfffffffcn);
    assert.equal(f[PC], input.entry + 5n);
    assert.equal(Buffer.from(vm.data.buffer, 98304, 4).readUInt32LE(), Number(input.entry) + 5);
    assert.equal(vm.run(1n), 1n);
    assert.equal(f[4], 65535n);
    assert.equal(f[PC], input.entry + 5n);
  }
});

test("PE32 entry guards cover just the data bases the compiled region uses", () => {
  // MOV eax,[ebx], MOV [es:edi],eax, MOV ecx,[fs:esi], loop.
  const input=snippet("8b03 268907 648b0e ebf6");
  const pc=input.start=input.entry=0x400000n;
  input.dataBase=0x5000n;
  const mod=modules[1][1], compiler=new Compiler(mod);
  compiler.load(input.bytes,pc,false);
  for (const tier of [1,2,3]) {
    const bytes=compiler.compile([pc,pc+5n],2n,{tier,paged:true,deopt:true,
      relocate:true,shared:2,hints:Uint32Array.of(0,5)});
    const {cpu,space,data}=paged(mod,input,{longMode:false,tier:0,lock:1024n,versionedLocks:true});
    const env={memory:space.memory,page:space.page,version:()=>1n};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const run=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
    const f=cpu.frame, mem=Buffer.from(data.buffer,98304,4096);
    f[3]=0x5004n;
    f[6]=12n;
    f[7]=0x5008n;
    f[24]=0x5000n;
    mem.writeUInt32LE(0xf2345678,4);
    mem.writeUInt32LE(0,8);
    mem.writeUInt32LE(0x1234abcd,12);
    for (const entry of [pc,pc+5n]) for (const index of [120,123]) {
      f[PC]=entry;
      f[index]=0x100000000n;
      const before=f.slice();
      assert.equal(run(0n,pc,1n,0n,0n),0n);
      assert.deepEqual(f,before);
      assert.equal(run(0n,pc,1n,0n,4n),0n);
      assert.equal(f[STOP],25n);
      f[STOP]=0n;
      assert.deepEqual(f,before);
      assert.equal(mem.readUInt32LE(8),0);
      f[index]=0n;
    }
    f[PC]=pc;
    f[121]=1n;
    f[122]=2n;
    assert.equal(run(0n,pc,1n,0n,4n),4n);
    assert.equal(mem.readUInt32LE(8),0xf2345678);
    assert.equal(f[1],0x1234abcdn);
    assert.equal(f[PC],pc);
  }
});

test("a linked PE32 region rechecks the live CS limit on entry and preserves the original instruction", () => {
  const input = snippet("e802000000 ebf9 c20400");
  input.start = input.entry = 0x400000n;
  input.dataBase = 0x5000n;
  const mod = modules[1][1], origin = input.entry;
  const compiler = new Compiler(mod);
  compiler.load(input.bytes, origin, false);
  for (const tier of [1, 2, 3]) {
    const bytes = compiler.compile([origin, origin + 7n], 2n, {tier, paged:true, deopt:true,
      relocate:true, shared:2, hints:Uint32Array.of(0, 7)});
    const {cpu, space, data} = paged(mod, input, {longMode:false, tier:0, lock:1024n, versionedLocks:true});
    const env = {memory:space.memory, page:space.page, version:() => 1n};
    bindEngine(Compiler.execution(mod), env, {shared:2});
    const run = new WebAssembly.Instance(new WebAssembly.Module(bytes), {env}).exports.f;
    const f = cpu.frame;
    f[4] = 0x5100n;
    const stack = Buffer.from(data.buffer, 98304, 4096);
    for (const pc of [origin, origin + 7n]) {
      f[PC] = pc;
      f[71] = 0x100330023n;
      f[STOP] = 0n;
      stack.fill(0x55);
      const state = f.slice();
      assert.equal(run(0n, origin, 1n, 0n, 0n), 0n);
      assert.deepEqual(f, state);
      assert.equal(run(0n, origin, 1n, 0n, 5n), 0n);
      assert.equal(f[STOP], 25n);
      f[STOP] = 0n;
      assert.deepEqual(f, state);
      assert.equal(stack.readUInt32LE(252), 0x55555555);
    }
    f[71] = 0x00330023n;
    f[PC] = origin;
    assert.equal(run(0n, origin, 1n, 0n, 2n), 2n);
    assert.equal(f[PC], origin + 5n);
    assert.equal(f[4], 0x5104n);
    assert.equal(stack.readUInt32LE(252), Number(origin + 5n));
  }
});

test("i386 linked labels use modular displacements across relocated code pages", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const windows=[{delta:0n,length:4096},{delta:-0x67bba000n,length:4096}];
  const bytes=Buffer.alloc(8192,0xcc), entries=[];
  for (const [i,{delta}] of windows.entries()) for (const at of [0x10,0x20,0x190,0x400]) {
    entries.push(delta+BigInt(at));
    // ADD EAX,imm8 / JMP next / DEC ECX / JNZ back / JMP EBX
    bytes.set([0x83,0xc0,entries.length,0xeb,0,0xff,0xc9,0x75,0xf7,0xff,0xe3],i*4096+at);
  }
  const roots=entries.flatMap(at=>[at,at+5n,at+9n]);
  for (const tier of ["tier1","tier2"]) {
    const result=optimize({tier,bytes,windows,entries:roots,edges:[],longMode:false,maximum:1n,
      shared:2,atomicEpoch:false,measure:true});
    const layout=new DataView(WebAssembly.Module.customSections(result.module,"pulmu:layout")[0]);
    const labels=new Map();
    for (let i=4;i<layout.byteLength;i+=4) labels.set(layout.getInt32(i,true),BigInt(i/4));
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,shared:true,address:"i64"});
    const frame=new BigUint64Array(memory.buffer,0,128);
    const env={memory,version:()=>1n,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const {f,j}=new WebAssembly.Instance(result.module,{env}).exports;
    assert.equal(typeof j,"function",tier);
    for (const origin of [0x68001000n,0x10000000n,0xfffff000n]) {
      for (const [i,delta] of entries.entries()) {
        const pc=BigInt.asUintN(32,origin+delta);
        const label=labels.get(Number(pc-origin)|0);
        assert(label>0n);
        for (const [run,arg] of [[f,0n],[j,label],[j,0n]]) {
          frame[PC]=pc;
          frame[STOP]=0n;
          frame[0]=0n;
          frame[1]=2n;
          frame[3]=0x12345678n;
          assert.equal(run(0n,origin,1n,arg,9n),9n);
          assert.equal(frame[0],2n*BigInt(i+1));
          assert.equal(frame[1],0n);
          assert.equal(frame[PC],frame[3]);
        }
      }
    }
  }
});

test("PE32 Tier 1 validates predicted nested returns against a rewritten outer stack slot", () => {
  // CALL 16, conditional continuations at 7 and 10. The inner
  // callee at 32 rewrites the outer return before RET 4.
  const code=Buffer.alloc(48,0xcc);
  code.write("e80b000000750340ffe741ffe7",0,"hex");
  code.write("53e80a000000c3",16,"hex");
  code.write("89542408c20400",32,"hex");
  for (const [,mod] of modules) for (const start of [0x401000n,0xffffe000n]) {
    const input=snippet(code.toString("hex"));
    input.start=input.entry=start;
    input.dataBase=0x300000n;
    input.sp=input.dataBase+4088n;
    const config={longMode:false,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...config,tier:0,reference:true});
    const builds=[];
    const jit=paged(mod,input,{...config,tier:1,follow:true,trace:true,
      onCompile:info=>builds.push(info)});
    const pristine=jit.cpu.frame.slice();
    for (const to of [5n,7n,10n,13n,4096n]) for (const space of [4088n,8n,1n]) {
      for (let n=10n;n>=0n;--n) {
        for (const vm of [ref,jit]) {
          const f=vm.cpu.frame;
          f.set(pristine);
          f[2]=start+to;
          f[3]=0x11223344n;
          f[4]=input.dataBase+space;
          f[7]=start+13n;
          vm.data.fill(0,98304,102400);
        }
        const tag=[start,to,space,n].join(" ");
        assert.equal(jit.run(n),ref.run(n),tag);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,tag);
        assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),tag);
      }
    }
    assert(builds.some(b=>b.entries>=7));
    assert(jit.cpu.counters().retired>0n);
  }
});

test("i386 joined dispatch keeps every RET imm16 entry across a 32-bit relocation wrap", () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  // The worker starts at 0x10000000. The negative delta wraps the
  // executable above the DLL there, but below it in the process.
  const dll = 0x68001000n, exe = 0x447000n;
  const input = snippet("cc");
  input.start = input.entry = dll;
  input.dataBase = input.sp = 0x8000n;
  input.data.writeUInt32LE(0x12345678);
  const {cpu, space} = paged(mod, input, {longMode:false, tier:0, lock:1024n, versionedLocks:true});
  const env = {memory:space.memory, page:space.page, version:() => 1n};
  bindEngine(Compiler.execution(mod), env, {shared:2});
  const bytes = Buffer.alloc(8192, 0xcc);
  const windows = [{delta:0n, length:4096}, {delta:exe-dll, length:4096}];
  const entries = [];
  for (const [i, {delta}] of windows.entries()) {
    for (const offset of [0x110, 0x1f4, 0x620, 0x9ad]) {
      bytes.set([0xc2, 4 * (entries.length + 1), 0], i * 4096 + offset);
      entries.push(delta + BigInt(offset));
    }
  }
  for (const tier of ["tier1", "tier2"]) {
    const result = optimize({tier, bytes, windows, edges:[], entries,
      longMode:false, maximum:2n, shared:2, atomicEpoch:false});
    assert.deepEqual(new Set(result.starts), new Set(entries));
    const run = new WebAssembly.Instance(result.module, {env}).exports.f;
    for (const origin of [dll, 0x10000000n, 0xfffff000n]) {
      for (const [i, delta] of entries.entries()) {
        const pc = BigInt.asUintN(32, origin + delta);
        cpu.frame[PC] = pc;
        cpu.frame[4] = input.sp;
        cpu.frame[STOP] = 0n;
        assert.equal(run(0n, origin, 1n, 0n, 1n), 1n, tier + " at " + pc.toString(16));
        assert.equal(cpu.frame[PC], 0x12345678n);
        assert.equal(cpu.frame[4], input.sp + 4n + 4n * BigInt(i + 1));
      }
    }
  }
});

test("Tier 1 merges preserve large entry sets and short budgets across PE32 pages", () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  for (const [longMode,gap] of [[false,2048],[true,2048],[false,4096]]) for (const outcome of ["install","wide","partial","stale","rebound","pending"]) {
    const input = snippet("");
    if (!longMode) {
      input.start = input.entry = 0x401000n;
      input.dataBase = 0x20000000n;
      input.sp = input.dataBase + 4088n;
    }
    const a = input.start, b = a + BigInt(gap), jobs = [];
    const across = gap===4096;
    input.bytes = Buffer.alloc(across?8192:4096, 0xcc);
    const groups = [25, outcome === "wide" ? 16 : 13].map((size, i) => {
      const start = gap*i;
      input.bytes.set(Buffer.from(i ? "ffc1ffe2" : "ffc0ffe3", "hex"), start);
      const offsets = Array.from({length:size}, (_,j) => start+16*j);
      for (const offset of offsets.slice(1)) input.bytes.set([0xeb,0xfe], offset);
      return offsets;
    });
    const baseline = Object.assign((request, receive) => {
      if (request.windows) {
        jobs.push({request, receive});
        return;
      }
      const index = across ? Number(request.bytes[1]===0xc1) : request.entries[0]/gap;
      const entries = groups[index].map(at=>at&4095);
      receive(optimize({...request, entries, hints:Uint32Array.from(entries)}));
    }, {offload:true});
    const config = {longMode, lock:1024n, versionedLocks:true};
    let rebind;
    const pages = {promotions:false, observe(bytes,longMode,maximum,offer,shared,base) {
      // A third module claims a cold label while the endpoints stay live.
      if (!across || base===a) rebind = () => offer(optimize({tier:"tier2", bytes, longMode, maximum, shared,
        entries:[16], hints:Uint32Array.of(16)}));
      return {publish(){}, close(){}};
    }};
    const {cpu, space} = paged(mod, input, {...config, tier:1, warmup:2, follow:"observed",
      trace:true, deopt:true, pages, baseline});
    const f = cpu.frame;
    // Warm the two bodies independently, then alternate between them.
    f[3] = a;
    f[2] = b;
    for (const pc of [a,b]) {
      f[PC] = pc;
      for (let i=0; i<3; ++i) assert.equal(cpu.run(64n),64n);
      assert.equal(f[PC],pc);
      assert(cpu.profile().some(e => e.pc === pc && e.tier === 1 && e.retired > 0n));
    }
    f[PC] = a;
    f[3] = b;
    f[2] = a;
    f[0] = f[1] = 0n;
    if (outcome === "rebound") rebind();
    assert.equal(cpu.run(1048576n),1048576n);
    assert.deepEqual([f[PC],f[0],f[1]], [a,262144n,262144n]);
    if (outcome === "wide" || outcome === "rebound") {
      assert.equal(jobs.length,0);
      continue;
    }
    assert.equal(jobs.length,1);
    const {request, receive} = jobs[0];
    assert.equal(request.tier,"tier1");
    assert.equal(request.windows.length,across?2:1);
    const first=request.windows.reduce((lo,{delta})=>lo<delta?lo:delta,0n);
    assert.deepEqual(new Set(request.entries),new Set(groups.flat().map(pc=>first+BigInt(pc))));
    const result = optimize(request);
    if (outcome === "partial") result.starts.pop();
    if (outcome === "stale") space.unmap(a);
    if (outcome === "pending") rebind();
    receive(result);
    cpu.park();
    const before = cpu.counters().calls;
    if (outcome === "stale") {
      assert.equal(cpu.run(64n),0n);
      assert.equal(f[STOP],10n);
    } else {
      assert.equal(cpu.run(4096n),4096n);
      assert.equal(f[PC],a);
    }
    const merged = cpu.profile().filter(e => e.cache === "joined");
    assert.equal(merged.length > 0, outcome === "install", outcome);
    if (outcome === "pending") {
      f[PC] = a + 16n;
      assert.equal(cpu.run(1n),1n);
      assert(cpu.profile().some(e => e.pc === a+16n && e.tier === 2));
    }
    if (outcome !== "install") continue;
    assert(cpu.counters().calls - before < 16n);
    const ref = paged(mod, input, {...config, tier:0, reference:true});
    for (const offset of groups.flat()) for (const n of [1n,2n,3n,11n]) {
      f[PC] = a + BigInt(offset);
      ref.cpu.frame.set(f);
      assert.equal(cpu.run(n),ref.run(n));
      assert.deepEqual(f,ref.cpu.frame);
    }
    assert.equal(cpu.profile().filter(e => e.cache === "joined").length,38);
    if (across) {
      space.unmap(b);
      f[PC]=a;
      assert.equal(cpu.run(64n),2n);
      assert.equal(f[PC],b);
      assert.equal(f[STOP],10n);
    }
  }
});

test("large Tier 1 graphs promote only their measured shared path and keep cold entries callable", () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  for (const outcome of ["install","missing","off","cancel","partial","stale","rebound","pending"]) {
    const input = snippet("ffc0 85ff 751a ffe3"), a = input.start, b = a + 4096n;
    input.bytes = Buffer.alloc(8192, 0xcc);
    // The two pages have the same offsets and opposite destination
    // registers. Only their first two blocks execute on the hot path.
    const cold = Array.from({length:12}, (_, i) => 32 + 16*i);
    for (const offset of [0,4096]) {
      input.bytes.set(Buffer.from(offset ? "ffc185ff751affe2" : "ffc085ff751affe3", "hex"), offset);
      for (const pc of cold) input.bytes.set(Buffer.from("ffceebfc", "hex"), offset+pc);
    }
    const jobs = [];
    const baseline = Object.assign((request, receive) => {
      if (!request.windows) {
        const entries = [0, 6, ...cold];
        return receive(optimize({...request, entries, advice:outcome !== "missing",
          hints:Uint32Array.from([...request.hints, ...entries])}));
      }
      const job = {request, receive, cancelled:false};
      jobs.push(job);
      return {cancel() { job.cancelled = true; }};
    }, {offload:true});
    const rivals = new Map();
    const pages = {promotions:outcome !== "off",
      observe(bytes,longMode,maximum,offer,shared,base) {
        rivals.set(base, () => {
          // Keep both endpoints. Only a middle label moves to a
          // separate optimized body, before or after submission.
          const result = optimize({tier:"tier2",bytes,longMode,maximum,shared,
            entries:[6],hints:Uint32Array.of(6)});
          assert.deepEqual(Array.from(result.starts),[6]);
          offer(result);
        });
        return {publish(){}, close(){}, promote(){ assert.fail("unexpected page promotion"); }};
      }};
    const config = {longMode:true, lock:1024n, versionedLocks:true};
    const {cpu, space} = paged(mod, input, {...config, tier:1, warmup:2, follow:"observed", trace:true,
      deopt:true, pages, promoteAfter:1<<29, baseline});
    const f = cpu.frame;
    f[7] = 0n;
    f[3] = a;
    f[2] = b;
    for (const pc of [a,b]) {
      f[PC] = pc;
      for (let i=0; i<3; ++i) assert.equal(cpu.run(64n),64n);
      assert.equal(f[PC],pc);
      assert(cpu.profile().some(e => e.pc === pc && e.tier === 1 && e.retired > 0n));
    }
    if (outcome === "install") {
      // Make one graph twice as busy as the other. Both exceed the
      // 14-bit visit field before promotion.
      f[PC] = a;
      assert.equal(cpu.run(524288n),524288n);
      assert.equal(f[PC],a);
    }
    f[PC] = a;
    f[3] = b;
    f[2] = a;
    f[0] = f[1] = 0n;
    if (outcome === "rebound") rivals.get(a)();
    assert.equal(cpu.run(1048576n),1048576n);
    assert.deepEqual([f[PC],f[0],f[1]], [a,131072n,131072n]);
    if (outcome === "off" || outcome === "missing" || outcome === "rebound") {
      assert.equal(jobs.length,0,outcome);
      continue;
    }
    assert.equal(jobs.length,1,outcome);
    const {request, receive} = jobs[0];
    assert.equal(request.tier,"tier2");
    assert(request.forecast.savedMs > request.forecast.costMs);
    assert.equal(request.entries.length,4);
    assert.equal(request.installed.length,cold.length * 2);
    assert.deepEqual(new Set(request.entries.map(pc=>Number(pc&4095n))), new Set([0,6]));
    assert.deepEqual(new Set(Array.from(request.advice,w=>w&4095)),new Set([0,1,2,3]));
    const visits = [];
    for (const [i,row] of request.weights.entries()) {
      assert.equal(Number(row&4095n),i);
      visits.push(Number(row>>12n&16383n));
      if (!(request.entries[i]&4095n)) {
        assert.equal(row>>49n,row>>12n&16383n);
        assert.equal(row>>35n&16383n,0n);
      }
    }
    visits.sort((a,b)=>a-b);
    assert.deepEqual(visits.slice(2),[16383,16383]);
    if (outcome === "install") assert(visits.slice(0,2).every(n=>n>=8190 && n<=8200));
    else assert.deepEqual(visits.slice(0,2),[16383,16383]);
    const result = optimize({...request, measure:true});
    assert.equal(result.metrics.regionWeighted,4);
    assert.equal(result.metrics.regionAdvised,4);
    if (outcome === "partial") result.starts.pop();
    if (outcome === "cancel") {
      cpu.invalidate();
      assert(jobs[0].cancelled);
    }
    if (outcome === "stale") space.unmap(b);
    if (outcome === "pending") {
      rivals.get(b)();
      assert.equal(cpu.run(0n),0n);
    }
    receive(result);
    if (outcome === "stale") {
      assert.equal(cpu.run(256n),4n);
      assert.equal(f[PC],b);
      assert.equal(f[STOP],10n);
    } else {
      cpu.park();
      const before = cpu.counters().calls;
      assert.equal(cpu.run(4096n),4096n);
      assert.equal(f[PC],a);
      if (outcome === "install") assert(cpu.counters().calls - before < 16n);
    }
    const optimized = cpu.profile().filter(e => e.cache === "path");
    assert.equal(optimized.length > 0, outcome === "install", outcome);
    if (outcome === "pending") {
      f[PC] = b + 6n;
      assert.equal(cpu.run(1n),1n);
      assert.equal(f[PC],a);
      assert(cpu.profile().some(e=>e.pc===b+6n && e.tier===2 && e.cache!=="path"));
    }
    if (outcome !== "install") continue;
    assert(optimized.every(e=>e.tier===2 && e.links===4));
    const ref = paged(mod, input, {...config, tier:0, reference:true});
    for (let n=1n; n<=20n; ++n) for (const pc of [a,b,a+6n,b+6n,a+32n,b+32n]) {
      f[PC] = pc;
      f[7] = n % 2n;
      ref.cpu.frame.set(f);
      assert.equal(cpu.run(n),ref.run(n));
      assert.deepEqual(f,ref.cpu.frame);
    }
    assert.equal(cpu.profile().filter(e => e.cache === "path").length,4);
    assert(cpu.profile().some(e => e.pc === a+32n && e.tier === 1 && e.retired > 0n));
    f[PC] = a;
    f[7] = 0n;
    space.unmap(b);
    assert.equal(cpu.run(64n),4n);
    assert.equal(f[PC],b);
    assert.equal(f[STOP],10n);
  }
});

test("a Tier 2 join reindexes each promoted page's own Tier 1 observations", () => {
  const optimize=createPulmuOptimizer(modules[1][1]), jobs=[];
  const baseline=Object.assign((request,finish)=>{
    const result=optimize({...request,measure:true});
    if (request.windows) jobs.push({request,result});
    finish(result);
  },{offload:true});
  const pages={observe(bytes,longMode,maximum,offer) {
    return {close(){},publish(){},promote(offset,hints) {
      offer(optimize({tier:"tier2",bytes,longMode,maximum,shared:2,hints,entries:[offset]}));
    }};
  }};
  const input=snippet("ffc0 ffe3"),a=input.start,b=a+4096n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4092),Buffer.from("ffc1ffe2","hex")]);
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:2,follow:"observed",trace:true,deopt:true,pages,promoteAfter:1,
    baseline,lock:1024n,versionedLocks:true,
  });
  const f=cpu.frame;
  f[3]=a;
  f[2]=b;
  // Install and promote each self-loop before introducing an edge
  // between the two equal page offsets.
  for (const pc of [a,b]) {
    f[PC]=pc;
    const budget=pc===a ? 64n : 192n;
    for (let i=0;i<4;++i) assert.equal(cpu.run(budget),budget);
    assert.equal(f[PC],pc);
    assert(cpu.profile().some(e=>e.pc===pc && e.tier===2 && e.retired>0n));
  }
  f[3]=b;
  f[2]=a;
  f[PC]=a;
  assert.equal(cpu.run(1048576n),1048576n);
  assert.equal(jobs.length,1);
  const {request,result}=jobs[0];
  assert.equal(request.tier,"tier2");
  assert.equal(request.entries.length,2);
  assert.deepEqual(new Set(Array.from(request.advice,x=>x&4095)),new Set([0,1]));
  assert.equal(result.metrics.regionWeighted,2);
  assert.equal(result.metrics.regionAdvised,2);
  for (let i=0;i<2;++i) {
    assert.equal(Number(request.weights[i]&4095n),request.advice[i]&4095);
    assert.equal((request.weights[i]>>26n)&255n,2n);
    assert(request.weights[i]>>12n&16383n);
  }
  const visits=Array(2);
  for (const row of request.weights) visits[Number(row&4095n)]=row>>12n&16383n;
  const high=Number(request.entries[1]>request.entries[0]);
  assert.equal(visits[high]-visits[1-high],64n);
  cpu.park();
  f[PC]=a;
  const first=cpu.counters().tier2Retired;
  assert.equal(cpu.run(1024n),1024n);
  assert.equal(cpu.counters().tier2Retired-first,1024n);
  assert.equal(f[PC],a);
  space.unmap(b&~4095n);
  assert.equal(cpu.run(64n),2n);
  assert.equal(f[PC],b);
  assert.equal(f[STOP],10n);
});

test("forced Tier 2 joins preserve both origins, accounting and page dependencies", () => {
  const {a,b,cpu,space,f}=linkedPair(undefined,false,1,undefined,2);
  cpu.park();
  for (const pc of [a,b]) {
    f[PC]=pc;
    const before=cpu.counters();
    assert.equal(cpu.run(2048n),2048n);
    assert.equal(f[PC],pc);
    assert.equal(cpu.counters().calls,before.calls+1n);
    assert.equal(cpu.counters().tier2Retired,before.tier2Retired+2048n);
    assert(cpu.profile().some(e=>e.pc===pc && e.tier===2 && e.cache==="joined"));
  }
  space.unmap(a);
  assert.equal(cpu.run(16n),2n);
  assert.equal(f[PC],a);
  assert.equal(f[STOP],10n);
});

test("a recompiled Tier 1 pair rechecks both snapshots through aliases and permission changes", () => {
  for (const reverse of [false,true]) {
    const {a,b,cpu,space,f}=linkedPair();
    const [first,other,old]=reverse ? [b,a,0] : [a,b,1];
    f[PC]=first;
    assert.equal(cpu.run(4n),4n);
    assert(cpu.profile().some(e=>e.pc===first && e.cache==="joined"));
    const alias=0x500000000n;
    space.map(alias,reverse?4096n:12288n,3);
    space.write(alias+(other&4095n),Buffer.from("ffc6","hex")); // inc esi
    const prior=f[old];
    assert.equal(cpu.run(128n),128n);
    assert.equal(f[old],prior);
    assert.equal(f[6],32n);
    assert.equal(f[PC],first);
    space.unmap(other&~4095n);
    assert.equal(cpu.run(4n),2n);
    assert.equal(f[PC],other);
    assert.equal(f[STOP],10n);
    assert.equal(f[FAULT],other);
  }
});

test("a directly chained sample uses the dispatcher before joining and cannot revive a stale target", () => {
  const {a,b,cpu,space,f}=linkedPair(undefined,true);
  assert.equal(cpu.warmChain(0n,4n,space.epoch(),a),0n);
  space.unmap(b&~4095n);
  assert.equal(cpu.run(16n),2n);
  assert.equal(f[PC],b);
  assert.equal(f[STOP],10n);
  assert.equal(f[FAULT],b);
});

test("a join while promotion is pending keeps the combined baseline and sends no duplicates", () => {
  const hot=[];
  const {cpu}=linkedPair({observe:()=>({publish(){},promote:pc=>hot.push(pc),close(){}})});
  assert.deepEqual(hot,[0,96]);
  const before=cpu.counters().calls;
  assert.equal(cpu.run(2048n),2048n);
  assert.equal(cpu.counters().calls-before,1n);
  assert(cpu.profile().some(e=>e.cache==="joined"));
  assert.deepEqual(hot,[0,96]);
});

test("short promotions keep exact credit across collisions, joins, table growth and slot reuse", () => {
  const mod = modules[1][1], optimize = createPulmuOptimizer(mod);
  for (const trace of [false,true]) {
    const memory = new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const env = {memory,page:()=>-1n,version:()=>1n};
    let ticks = 0;
    const vm = bindEngine(Compiler.execution(mod),env,{trace,shared:2,clock:()=>++ticks});
    const frame = new BigUint64Array(memory.buffer,0,128);
    function body(hex) {
      const bytes = Buffer.alloc(4096,0xcc);
      bytes.set(Buffer.from(hex,"hex"));
      const out = optimize({bytes,entries:[0],maximum:2n,longMode:true,shared:2,tier:"tier1"});
      return new WebAssembly.Instance(out.module,{env}).exports.f;
    }
    const step = body("ffc0ffe3"), loop = body("ffc0ebfc");
    const a = 0x140001000n, b = a ^ (1n<<45n) ^ (1n<<31n);
    function install(pc, threshold, run=step) {
      vm.linkPage(pc,1n,run,false,false);
      vm.markJit(pc,pc,run,threshold,1,false,true,0);
    }
    function execute(pc,n=2n) {
      frame[PC] = pc;
      frame[3] = pc===a ? b : a;
      return vm.runChain(0n,n,1n,pc);
    }
    function due(pc) {
      assert.equal(vm.hotCount(),1);
      assert.equal(vm.takeHot(),pc);
    }
    install(a,13n);
    install(b,10n);
    assert.equal(execute(a,1n),0n);
    for (let i=0;i<3;++i) for (const pc of [a,b]) assert.equal(execute(pc),2n);
    assert.equal(vm.jitCounter(1),trace ? 12n : 0n);
    for (let i=1n;i<=520n;++i) install(a+i*4096n,20000n);
    vm.markJoined(a,a,step,a,0);
    assert.equal(execute(b),2n);
    assert.equal(vm.hotCount(),0);
    assert.equal(execute(b),2n);
    due(b);
    for (let i=0;i<3;++i) assert.equal(execute(a),2n);
    assert.equal(vm.hotCount(),0);
    assert.equal(execute(a),2n);
    due(a);
    assert.equal(execute(a),2n);
    assert.equal(vm.hotCount(),0);
    vm.dropPage(a);
    install(a,4n);
    assert.equal(execute(a),2n);
    assert.equal(vm.hotCount(),0);
    assert.equal(execute(a),2n);
    due(a);
    // Replace a hot link with a colliding PC, then join before
    // the exact promotion crossing.
    // No individual call is large enough to begin a timed trial.
    vm.clearPages();
    install(a,32770n,loop);
    install(b,2n);
    for (const count of [8190n,2n,4096n,4096n]) {
      assert.equal(execute(a,count),count);
      assert.equal(vm.hotCount(),0);
    }
    assert.equal(execute(b),2n);
    due(b);
    assert.equal(execute(a,6144n),6144n);
    vm.markJoined(a,a,loop,a,0);
    for (const count of [4096n,6144n]) assert.equal(execute(a,count),count);
    assert.equal(vm.hotCount(),0);
    assert.equal(execute(a),2n);
    due(a);
    assert.equal(ticks,0);

    vm.clearPages();
    install(a,16386n,loop);
    assert.equal(execute(a,8192n),8192n);
    assert.equal(ticks,0);
    assert.equal(execute(a,8192n),8192n);
    assert.equal(ticks,2);
    assert.equal(vm.hotCount(),0);
    assert.equal(execute(a),2n);
    assert.equal(ticks,2);
    due(a);
  }
});

test("joining two hot functions preserves both partially consumed promotion budgets", () => {
  const hot=[];
  const {a,b,cpu,f}=linkedPair({observe:()=>({
    publish(){},promote:(pc,hints)=>hot.push([pc,...hints]),close(){},
  })},false,525000);
  assert.equal(hot.length,0);
  for (const pc of [a,b]) {
    f[PC]=pc;
    assert.equal(cpu.run(256n),256n);
  }
  assert.equal(cpu.profile().filter(e=>e.cache==="joined").length,2);
  assert.equal(hot.length,0);
  for (const pc of [a,b]) {
    f[PC]=pc;
    assert.equal(cpu.run(512n),512n);
  }
  assert.deepEqual(hot.map(([pc,root])=>[pc,root]),[[0,0],[96,96]]);
  assert.equal(cpu.run(8192n),8192n);
  assert.equal(hot.length,2);
});

test("an async region carries a caller, observed callee and return through a park and retarget", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  for (const longMode of [true,false]) {
    const input=snippet("ffd3 ebfc");
    if (!longMode) {
      input.start=input.entry=0x400000n;
      input.dataBase=0x500000n;
      input.sp=input.dataBase+0xff8n;
    }
    input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-4),Buffer.from("ffc0c3ffc1c3","hex")]);
    const jobs=[];
    const baseline=Object.assign((request,receive)=>{
      if (request.windows && request.tier!=="tier1") jobs.push({request,receive});
      else if (request.wasm) receive({module:new WebAssembly.Module(request.wasm)});
      else receive(optimize(request));
    },{offload:true});
    const pages={observe:()=>({publish(){},close(){},promote(){}})};
    const options={longMode,lock:1024n,versionedLocks:true};
    const jit=paged(mod,input,{...options,tier:1,warmup:4,follow:"observed",trace:true,deopt:true,
      promoteAfter:512,baseline,pages});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    function run(n,callee=96n) {
      jit.cpu.frame[3]=ref.cpu.frame[3]=input.start+4096n+callee;
      assert.equal(jit.run(n),ref.run(n));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304));
    }
    run(128n);
    run(1024n);
    assert.equal(jobs.length,1);
    const {request,receive}=jobs[0];
    assert(request.edges.includes(4192n));
    assert(request.entries.includes(2n));
    jit.cpu.park();
    receive(optimize(request));
    run(1024n);
    assert.equal(jit.cpu.counters().tier2Retired,1024n);
    for (let n=1n;n<=32n;++n) run(n,n%2n ? 96n : 99n);
    // The next job must not retain this region's extra page or targets.
    const single=optimize({tier:"tier2",bytes:request.bytes.subarray(0,4110),
      entries:[0],maximum:2n,shared:2,longMode,hints:new Uint32Array([0,2])});
    assert.deepEqual(single.starts.sort(),[0,2]);
  }
});

test("a later stable successor can replace a failed nomination without retrying transient changes", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const input=snippet("ffc0 ffe3"),a=input.start,b=a+4128n,c=a+8288n;
  input.bytes=Buffer.alloc(12288,0xcc);
  for(const [pc,code] of [[a,"ffc0ffe3"],[b,"ffc0ffe6"],[c,"ffc0ffe7"]])
    input.bytes.set(Buffer.from(code,"hex"),Number(pc-a));
  const jobs=[];
  const baseline=Object.assign((request,deliver)=>{
    if (!request.windows) return deliver(optimize(request));
    jobs.push(request.entries);
    deliver({});
  },{offload:true});
  const {cpu}=paged(mod,input,{tier:1,warmup:2,follow:"observed",trace:true,deopt:true,baseline,
    lock:1024n,versionedLocks:true});
  const f=cpu.frame;
  f[3]=a; f[6]=b; f[7]=c;
  for(const pc of [a,b,c]) {
    f[PC]=pc;
    assert.equal(cpu.run(64n),64n);
  }
  function visit(n,reverse) {
    f[PC]=a;
    f[3]=reverse ? c : b;
    f[6]=reverse ? a : c;
    f[7]=reverse ? b : a;
    const before=f[0];
    assert.equal(cpu.run(n),n);
    assert.equal(f[0]-before,n/2n);
    assert.equal(f[PC],a);
  }
  visit(600000n,false);
  assert.equal(jobs.length,3);
  visit(24000n,true);
  visit(600000n,false);
  assert.equal(jobs.length,3);
  visit(600000n,true);
  assert.equal(jobs.length,6);
  visit(600000n,true);
  assert.equal(jobs.length,6);
});

test("deferred same-tier joins keep both bodies callable and validate the second page before linking", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  for(const outcome of ["install","stale","cancel","late","failed","partial","throw"]) {
    const jobs=[];
    const baseline=Object.assign((request,deliver)=>{
      if (!request.windows) return deliver(optimize(request));
      const job={request,deliver,cancelled:false};
      jobs.push(job);
      if (outcome==="throw") throw Error("unavailable worker");
      return {cancel(){job.cancelled=true;}};
    },{offload:true});
    const {a,b,cpu,space,f}=linkedPair(undefined,false,1,baseline);
    const joins=()=>cpu.profile().filter(e=>e.cache==="joined");
    assert.equal(jobs.length,1,outcome);
    assert.equal(cpu.transfers().joinsRequested,1);
    assert.equal(cpu.transfers().joinsInstalled,0);
    const {request,deliver}=jobs[0];
    assert.equal(request.tier,"tier1");
    assert.equal(request.windows.length,2);
    const first=request.entries[0]===0n ? a : b;
    const peer=first===a ? b : a;
    f[PC]=first;
    const before=cpu.counters().calls;
    assert.equal(cpu.run(4096n),4096n);
    assert.equal(f[PC],first);
    assert.equal(cpu.counters().calls-before,2048n);
    assert.equal(joins().length,0);
    if (outcome==="throw") continue;
    const built=optimize(request);
    if (outcome==="partial") built.starts.pop();
    if (outcome==="cancel") {
      cpu.invalidate();
      assert(jobs[0].cancelled);
    }
    deliver(outcome==="failed" ? {} : built);
    deliver(built);
    if (outcome==="late") cpu.invalidate();
    if (outcome==="late" || outcome==="cancel") {
      assert.equal(cpu.residency().entries,0);
      continue;
    }
    assert.equal(joins().length,0,"wait for a CPU boundary");
    cpu.park();
    if (outcome==="stale") {
      // Remap only the peer. The owner may still be valid, but the
      // worker compiled the peer's original instruction bytes.
      space.unmap(peer&~4095n);
    }
    for(const from of [first,peer]) {
      f[PC]=from;
      const calls=cpu.counters().calls;
      if (outcome==="stale") {
        assert.equal(cpu.run(16n),2n);
        assert.equal(f[PC],peer);
        assert.equal(f[STOP],10n);
        assert.equal(joins().length,0);
        break;
      }
      assert.equal(cpu.run(1024n),1024n);
      assert.equal(f[PC],from);
      assert.equal(cpu.counters().calls-calls,outcome==="install"?1n:512n,outcome);
      // A profile row becomes visible on first direct entry.
      assert.equal(cpu.transfers().joinsInstalled,Number(outcome==="install"));
      assert.equal(joins().length,outcome==="install" ? from===first ? 1 : 2 : 0);
    }
  }
});

test("promoted paths validate the next code page after committing the last local instruction", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const base=0x140001000n, data=0x40000000n, lock=1024n, host=16384n;
  for (const atomicEpoch of [false,true]) for (const [proof,body,entries] of [
    ["integerPaths","ffc0 eb00 ffc2",[0,4]],
    ["recordPaths","488903 eb00 488913 488b4b08",[0,5]],
    ["mixedBlocks","488903 488b13",[0]],
  ]) {
    const bytes=Buffer.alloc(8192,0xcc);
    const end=bytes.write(body.replaceAll(" ",""),0,"hex");
    bytes[end]=0xe9;
    bytes.writeInt32LE(4096-end-5,end+1);
    bytes.write("ffc7eb00",4096,"hex");
    const input={bytes,windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
      edges:[],entries:[...entries,4096].map(BigInt),atomicEpoch,longMode:true,shared:2,maximum:2n,measure:true};
    const source=optimize({...input,tier:"tier1",advice:true});
    const view=new DataView(WebAssembly.Module.customSections(source.module,"pulmu:advice")[0]);
    const advice=Uint32Array.from(input.entries,(_,i)=>view.getUint32(1+4*i,true));
    const weights=BigUint64Array.from(advice,w=>BigInt(w&4095)|64n<<12n|BigInt(w>>>12&255)<<26n);
    const {module,metrics}=optimize({...input,advice,weights,tier:"tier2"});
    assert.equal(metrics[proof],1,proof);
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const words=new BigUint64Array(memory.buffer), f=words.subarray(0,128);
    const env={memory,tagOffset:1536,epochAddress:atomicEpoch?1216n:0n,version:()=>2n,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2});
    const run=new WebAssembly.Instance(module,{env}).exports.f;
    words[152]=2n;
    cacheTranslation(words,192,data,host,3,lock,0n);
    const local=BigInt(body.split(" ").length+1);
    for (const epoch of [1n,2n]) for (const extra of [0n,2n]) {
      f.fill(0n);
      f[LOCK]=lock;
      f[PC]=base;
      f[0]=7n;
      f[2]=15n;
      f[3]=data;
      words[128]=0n;
      words[2048]=0n;
      words[2049]=31n;
      const stale=epoch===1n && extra>0n;
      const label=[proof,atomicEpoch,epoch,extra].join("/");
      assert.equal(run(0n,base,epoch,0n,local+extra),local+(stale?0n:extra),label);
      assert.equal(f[STOP],stale?9n:0n,label);
      assert.equal(f[PC],base+4096n+(stale?0n:2n*extra),label);
      assert.equal(f[7],!stale && extra>0n ? 1n : 0n,label);
      if (proof==="integerPaths") {
        assert.equal(f[0],8n,label);
        assert.equal(f[2],16n,label);
      } else {
        assert.equal(words[128],2n,label);
        assert.equal(words[2048],proof==="recordPaths"?15n:7n,label);
        if (proof==="recordPaths") assert.equal(f[1],31n,label);
        else assert.equal(f[2],7n,label);
      }
    }
  }
});

test("private promotions distinguish roots at equal page offsets and reject mismatched profile rows", () => {
  const bytes = Buffer.alloc(8192, 0xcc);
  // Low page decrements ECX and repeats. Its exit reaches the high
  // page, which increments EBX and jumps back to the same low offset.
  bytes.write("ffc90f85f8ffffff", 0, "hex");
  bytes[8] = 0xe9;
  bytes.writeInt32LE(4096 - 13, 9);
  bytes.write("ffc3e9", 4096, "hex");
  bytes.writeInt32LE(-4096 - 7, 4099);
  const src = { bytes, windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
    entries:[4096n,8n,0n], edges:[], longMode:true, shared:2, maximum:2n, measure:true };
  for (const [target,mod] of modules) {
    const compile = createPulmuOptimizer(mod);
    const plain = compile({...src,tier:"tier1"}).module;
    assert(!WebAssembly.Module.exports(plain).some(e => e.name === "p"));
    assert.equal(WebAssembly.Module.customSections(plain, "pulmu:advice").length, 0);
    const profiled = compile({...src,tier:"tier1",advice:true}).module;
    assert(WebAssembly.Module.exports(profiled).some(e => e.name === "p"));
    const data = new DataView(WebAssembly.Module.customSections(profiled, "pulmu:advice")[0]);
    assert.equal(data.getUint8(0), 2);
    assert.equal(data.byteLength, 13);
    const advice = Uint32Array.from([1,5,9], at => data.getUint32(at,true));
    advice.sort((a,b) => (a&4095) - (b&4095));
    assert.deepEqual(Array.from(advice, w => [w&4095,(w>>12)&255]), [[0,2],[1,1],[2,2]]);
    const weights = BigUint64Array.of(2n<<26n|5n<<12n, 1n<<26n|5n<<12n|1n,
      48n<<49n|47n<<35n|2n<<26n|48n<<12n|2n);
    const promote = (words, counts) => compile({...src,tier:"tier2",advice:words,weights:counts});
    const hot = promote(advice, weights);
    assert.deepEqual(new Set(hot.starts), new Set(src.entries));
    if (target === "wasm-gc") {
      assert.equal(hot.metrics.advisedBlocks, 3);
      assert.equal(hot.metrics.weightedBlocks, 3);
      assert.equal(hot.metrics.preferredPaths, 1);
      assert.equal(hot.metrics.sampledLoops, 1);
      assert.equal(hot.metrics.regionBlocks, 3);
      assert.equal(hot.metrics.regionWeighted, 3);
      assert.equal(hot.metrics.regionAdvised, 3);
      assert.equal(hot.metrics.regionPaths, 1);
      assert.equal(promote().metrics.advisedBlocks, 0);
      assert.equal(promote(advice, weights.slice(1)).metrics.weightedBlocks ?? 0, 0);
      const wrong = promote(advice, BigUint64Array.of(weights[2], weights[1]+4096n, weights[0]));
      assert.equal(wrong.metrics.weightedBlocks, 1);
      assert.equal(wrong.metrics.preferredPaths, 0);
      const invalid = Uint32Array.of(advice[0]|0x80000000, advice[1]|31, advice[2]|15<<24);
      assert.equal(promote(invalid, weights).metrics.advisedBlocks, 0);
    }
  }
});

test("one worker promotion relocates a joined loop for both entry pages and discards stale jobs", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  for (const outcome of ["install","remap","cancel","failed","partial"]) {
    const jobs=[];
    const broker=createPulmuBaselineBroker((request,finish)=>{
      if (!request.windows || request.tier==="tier1") return finish(optimize(request));
      const job={request,finish,cancelled:false};
      jobs.push(job);
      return {cancel(){job.cancelled=true;}};
    });
    const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage:data=>baseline.receive(data)};
    const baseline=createPulmuBaselineClient((data,transfer)=>broker.handle(worker,structuredClone(data,{transfer})));
    const pages={observe:()=>({publish(){},close(){},promote(){assert.fail("published a partial region");}})};
    const {a,b,cpu,space,f}=linkedPair(pages,false,525000,baseline);
    // Spend an extra 64 transfers at the higher PC before promotion
    // reorders the roots and gives the worker a negative page delta.
    f[PC]=f[2]=b;
    assert.equal(cpu.run(128n),128n);
    f[2]=a;
    assert.equal(cpu.run(2048n),2048n);
    f[PC]=a;
    assert.equal(cpu.run(2048n),2048n);
    assert.equal(jobs.length,1);
    const {request,finish}=jobs[0];
    assert.equal(request.tier,"tier2");
    assert.deepEqual(request.windows,[{delta:0n,length:4096},{delta:-4096n,length:4110}]);
    assert.deepEqual(request.entries,[96n,-4096n]);
    assert.equal(request.bytes.length,8206);
    assert(request.advice instanceof Uint32Array);
    assert(request.weights instanceof BigUint64Array);
    assert.equal(request.advice.length,2);
    assert.equal(request.weights.length,2);
    const order=Array.from(request.advice,word=>word&4095);
    assert.deepEqual(new Set(order),new Set([0,1]));
    for (let i=0;i<order.length;++i) {
      assert.equal(Number(request.weights[i]&4095n),order[i]);
      assert.equal(Number(request.weights[i]>>26n&255n),2);
      assert(request.weights[i]>>12n&16383n);
    }
    const visits=i=>request.weights[order.indexOf(i)]>>12n&16383n;
    assert.equal(visits(0)-visits(1),64n);
    // The original region order is independent of the promoted order.
    const rows=cpu.profile({}).filter(row=>row.blockCounts);
    const pair=rows.slice(-2).sort((x,y)=>Number(x.pc-y.pc));
    assert.equal(pair.length,2);
    assert.equal(pair[0].bodyId,pair[1].bodyId);
    assert.deepEqual(pair.map(row=>Number(row.pc&4095n)),[0,96]);
    const counts=pair.flatMap(row=>row.blockCounts);
    assert.deepEqual(counts.map(([pc,size,,taken])=>[pc,size,taken]),[[0,2,-1],[96,2,-1]]);
    assert.equal(counts[1][2]-counts[0][2],64);
    assert.equal(baseline.pending(),true);
    cpu.park();
    const result=optimize({...request,measure:true});
    assert.equal(result.tier,2);
    assert.equal(result.metrics.advisedBlocks,2);
    assert.equal(result.metrics.weightedBlocks,2);
    if (outcome==="cancel") {
      cpu.invalidate();
      assert(jobs[0].cancelled);
      assert(!baseline.pending());
      finish(result);
      assert.equal(cpu.residency().entries,0);
      continue;
    }
    if (outcome==="remap") {
      space.map(0x500000000n,4096n,3);
      space.write(0x500000000n,Buffer.from("ffc6","hex"));
    }
    if (outcome==="partial") result.starts.pop();
    finish(outcome==="failed" ? {} : result);
    assert(!baseline.pending());
    f[PC]=b;
    const before=cpu.counters();
    assert.equal(cpu.run(512n),512n);
    if (outcome==="remap") {
      assert.equal(f[6],128n);
      assert.equal(cpu.counters().tier2Retired,0n);
      continue;
    }
    assert.equal(cpu.counters().calls,before.calls+1n);
    assert.equal(f[PC],b);
    f[PC]=a;
    assert.equal(cpu.run(512n),512n);
    assert.equal(f[PC],a);
    assert.equal(cpu.counters().tier2Retired,outcome==="install" ? 1024n : 0n);
    assert.equal(cpu.profile().filter(e=>e.cache==="region").length,outcome==="install" ? 2 : 0);
    f[3]=b+32n;
    assert.equal(cpu.run(2n),2n);
    assert.equal(f[PC],b+32n);
    space.unmap(b&~4095n);
    f[PC]=a;
    f[3]=b;
    assert.equal(cpu.run(4n),2n);
    assert.equal(f[STOP],10n);
    assert.equal(f[FAULT],b);
  }
});

for (const tier of [1,2]) test("private Tier "+tier+" spans observed pages and revalidates every borrowed fetch window", () => {
  // An indirect call from the first page to the second. Place the
  // callee past the 14-byte suffix in the caller's own cache key.
  const input=snippet("ffd3 ebfc");
  const main=input.start, target=main+4096n+96n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096+96-4),Buffer.from("ffc0c3","hex")]);
  const published=[],starts=[];
  const pages={observe:()=>({publish:a=>published.push(a),close(){}})};
  const {cpu,space}=paged(modules[1][1],input,{
    tier,warmup:4,follow:"observed",trace:true,deopt:true,pages,
    lock:1024n,versionedLocks:true,onInstall:entry=>starts.push(entry.starts),
  });
  cpu.frame[3]=target;
  assert.equal(cpu.run(2048n),2048n);
  assert.equal(cpu.frame[0],512n);
  assert.equal(cpu.frame[PC],main);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.counters().calls,1n);
  assert.equal(cpu.counters().tier2Retired,tier===2 ? cpu.counters().retired : 0n);
  assert.deepEqual(starts,[[0,2]]);
  assert.equal(published.length,0,"a two-page module cannot use a single-page cache key");
  // A change unrelated to either page preserves the generated code.
  const alias=input.dataBase+4096n;
  space.map(alias,12288n,3);
  assert.equal(cpu.run(128n),128n);
  assert.equal(cpu.counters().calls,2n);
  assert.equal(cpu.frame[0],544n);
  space.write(alias+96n,Buffer.from("ffc1","hex"));
  assert.equal(cpu.run(128n),128n);
  assert.equal(cpu.frame[0],544n);
  assert.equal(cpu.frame[1],32n);
  assert.equal(cpu.frame[PC],main);
  space.map(main+4096n,12288n,1);
  assert.equal(cpu.run(128n),1n);
  assert.equal(cpu.frame[PC],target);
  assert.equal(cpu.frame[STOP],10n);
  assert.equal(cpu.frame[FAULT],target);
  assert.equal(cpu.frame[4],input.sp-8n);
});

test("a private callee's split instruction depends on the executable prefix of the next page", () => {
  const input=snippet("ffe3 cc"), target=input.start+8191n;
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(8191-3),Buffer.from("ffe0","hex")]);
  const requests=[];
  const registry=createPulmuPageRegistry({compile:job=>{requests.push(job);}});
  const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,msg));
  const {cpu,space}=paged(modules[1][1],input,{
    tier:1,warmup:4,follow:"observed",trace:true,deopt:true,pages,promoteAfter:1,
  });
  cpu.frame[0]=input.start;
  cpu.frame[1]=input.start+2n;
  cpu.frame[3]=target;
  assert.equal(cpu.run(128n),128n);
  assert.equal(cpu.counters().calls,1n);
  assert.equal(requests.length,1);
  assert.deepEqual(requests[0].entries,[0]);
  assert.equal(requests[0].reason,"promote");
  const alias=input.dataBase+4096n;
  space.map(alias,20480n,3);
  space.write(alias,Buffer.from("e1","hex"));
  assert.equal(cpu.run(128n),3n);
  assert.equal(cpu.frame[STOP],11n);
  cpu.frame[PC]=input.start;
  space.unmap(input.start+8192n);
  assert.equal(cpu.run(128n),1n);
  assert.equal(cpu.frame[PC],target);
  assert.equal(cpu.frame[STOP],10n);
  assert.equal(cpu.frame[FAULT],target+1n);
});

test("a region can poll internally only when every short entry checks the next epoch", () => {
  const optimize=createPulmuOptimizer(modules[1][1]);
  for (const longMode of [false,true]) for (const tier of ["tier1","tier2"]) {
    for (const [caseName,count,tail,expected] of [
      ["paired jumps",2,"direct",true],
      ["long block",64,"direct",false],
      ["local back edge",2,"self",false],
      ["unknown return",2,"return",false],
    ]) {
      const bytes=Buffer.alloc(8192,0xcc);
      bytes.fill(0x90,0,count);
      bytes[count]=0xe9;
      bytes.writeInt32LE(4096-count-5,count+1);
      if (tail==="direct") {
        bytes[4096]=0xe9;
        bytes.writeInt32LE(-4101,4097);
      } else bytes.write(tail==="self"?"ebfe":"c3",4096,"hex");
      const {module}=optimize({tier,bytes,windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],
        edges:[],entries:[0n,4096n],atomicEpoch:true,longMode,shared:2,maximum:2n});
      const polled=WebAssembly.Module.exports(module).some(e=>e.name==="v");
      assert.equal(polled,expected,[longMode,tier,caseName].join("/"));
    }
  }
});

test("repeated zero-progress splits back off within a slice and retry on the next entry", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  for (const tier of [1,2]) for (const store of [false,true]) for (const warmup of [4,4096]) {
    const input=snippet(store?"830301 ebfb cc":"0303 ebfc cc");
    input.data=Buffer.alloc(8192);
    input.data.writeUInt32LE(7,4094);
    input.data.writeUInt32LE(19,0);
    compiler.load(input.bytes,input.start,true);
    const module=new WebAssembly.Module(compiler.compile([input.start],2n,{
      tier,paged:true,shared:2,relocate:true,deopt:true,hints:Uint32Array.of(0),
    }));
    const pages={observe(_code,_mode,_max,offer) {
      offer({module,starts:[0],deopt:true,tier});
      return {close(){},publish(){}};
    }};
    const shared={lock:1024n,lockMask:448n,versionedLocks:true};
    const jit=paged(mod,input,{...shared,tier:1,pages,warmup,deopt:true,trace:true});
    const ref=paged(mod,input,{...shared,tier:0,reference:true});
    const label=[tier,store,warmup].join("/");
    function check(offset,budget) {
      for (const {cpu} of [ref,jit]) cpu.frame[3]=input.dataBase+BigInt(offset);
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      for (const index of [98304,98304+4094,90112])
        assert.deepEqual(jit.data.slice(index,index+4),ref.data.slice(index,index+4),label);
    }
    check(0,32n);
    const before=jit.cpu.counters().retired;
    check(4094,1024n);
    const samples=jit.cpu.transfers();
    const hot=warmup===4;
    assert.equal(samples.splitExits,hot?3:32,label);
    assert.equal(samples.skippedRetries,hot?1:480,label);
    assert.equal(samples.skippedRetired,2*samples.skippedRetries,label);
    assert.equal(samples.splitRetired,hot?8:1024,label);
    assert.equal(samples.splitRecompiled,Number(hot),label);
    assert.equal(samples.decodeDeopt,1,label);
    assert.equal(jit.cpu.counters().retired-before,hot?1016n:0n,label);
    const aligned=jit.cpu.counters().retired;
    check(0,132n);
    assert.equal(jit.cpu.counters().retired-aligned,132n,label);
    check(4094,2n);
    assert.equal(jit.cpu.transfers().splitExits,samples.splitExits+Number(!hot),label);
    for (const {space} of [ref,jit]) space.unmap(input.dataBase+4096n);
    check(4094,128n);
    assert.equal(jit.cpu.frame[PC],input.start,label);
    assert.equal(jit.cpu.frame[STOP],store?8n:7n,label);
    assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n,label);
  }
});

test("split backoff across JIT blocks shadows only the empty entry for one slice", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  for (const tier of [1,2]) for (const store of [false,true]) for (const warmup of [4,4096]) {
    const input=snippet("");
    input.bytes=Buffer.alloc(3*4096,0xcc);
    input.data=Buffer.alloc(8192);
    input.data.writeUInt32LE(7,4094);
    input.data.writeUInt32LE(19,0);
    const modulesByOp=new Map();
    // One split operand and two ordinary JIT blocks on other pages.
    // Each branch leaves its own compiled module.
    for (const [i,hex] of [store?"830301":"0303","ffc1","ffc2"].entries()) {
      const at=i*4096, base=input.start+BigInt(at);
      const end=at+input.bytes.write(hex+"e9",at,"hex");
      input.bytes.writeInt32LE((i+1)%3*4096-end-4,end);
      compiler.load(input.bytes.subarray(at,at+4096),base,true);
      const bytes=compiler.compile([base],2n,{tier,paged:true,shared:2,relocate:true,
        deopt:true,follow:false,hints:Uint32Array.of(0)});
      modulesByOp.set(input.bytes[at+1],new WebAssembly.Module(bytes));
    }
    const pages={observe(code,_mode,_max,offer) {
      offer({module:modulesByOp.get(code[1]),starts:[0],deopt:true,tier});
      return {close(){},publish(){}};
    }};
    const shared={lock:1024n,lockMask:448n,versionedLocks:true};
    const jit=paged(mod,input,{...shared,tier:1,pages,warmup,deopt:true,trace:true});
    const ref=paged(mod,input,{...shared,tier:0,reference:true});
    const label=[tier,store,warmup].join("/");
    function check(offset,budget) {
      for (const {cpu} of [ref,jit]) cpu.frame[3]=input.dataBase+BigInt(offset);
      assert.equal(jit.run(budget),ref.run(budget),label);
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      for (const index of [98304,98304+4094,90112])
        assert.deepEqual(jit.data.slice(index,index+4),ref.data.slice(index,index+4),label);
    }
    check(0,12n);
    const before=jit.cpu.counters().retired;
    check(4094,6n*512n);
    const samples=jit.cpu.transfers();
    const hot=warmup===4;
    assert.equal(samples.splitExits,hot?3:32,label);
    assert.equal(samples.skippedRetries,hot?1:480,label);
    assert.equal(samples.skippedRetired,2*samples.skippedRetries,label);
    assert.equal(samples.splitRetired,hot?8:1024,label);
    assert.equal(samples.splitRecompiled,Number(hot),label);
    assert.equal(jit.cpu.counters().retired-before,hot?3064n:2048n,label);
    const aligned=jit.cpu.counters().retired;
    check(0,132n);
    assert.equal(jit.cpu.counters().retired-aligned,132n,label);
    // An incomplete trip or another generation must not inherit the delay.
    check(4094,6n*19n+1n);
    check(0,5n);
    for (const {space} of [ref,jit]) space.unmap(input.dataBase+4096n);
    check(4094,256n);
    assert.equal(jit.cpu.frame[PC],input.start,label);
    assert.equal(jit.cpu.frame[STOP],store?8n:7n,label);
    assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n,label);
  }
});

test("mutable code polls the shared epoch inside an active page or compiled loop", () => {
  const mod=modules[1][1];
  for (const tier of [0,1,2,3]) for (const compact of [false,true]) for (const warm of [false,true]) {
    // ADD EAX,[RBX] / INC ECX / CMP ECX,EDX / JB to the header.
    const input=snippet("0303 ffc1 39d1 72f8 cc");
    const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory), data=new Uint8Array(memory.buffer);
    const word=new BigUint64Array(memory.buffer,2048,1);
    data.set(input.bytes,4096);
    data.fill(0xcc,8192,12288);
    data[16384]=7;
    space.map(input.start,4096n,7);
    space.map(input.dataBase,16384n,3);
    space.map(input.dataBase+4096n,20480n,3);
    data[20480]=7;
    space.epochAddress=2048n;
    space.codeVersion=()=>assert.fail("use the atomic epoch word");
    space.mappingEpoch=()=>5n;
    space.codeCurrent=()=>0;
    Atomics.store(word,0,space.epoch());
    const page=space.page;
    let armed=false,changed=false;
    space.page=(address,mode)=>{
      if (armed && !changed && address>=input.dataBase) {
        // A concurrent writer publishes a newer executable snapshot.
        changed=true;
        space.map(input.start,8192n,5);
        Atomics.store(word,0,space.epoch());
      }
      return page(address,mode);
    };
    const cpu=new PagedCpu(mod,{space,maximum:2n,tier,lock:1024n,lockMask:448n,
      versionedLocks:true,deopt:compact,trace:true});
    const regs=cpu.frame;
    regs[PC]=input.start;
    regs[2]=512n;
    regs[3]=input.dataBase;
    if (warm) {
      assert.equal(cpu.run(160n),160n);
      assert.equal(regs[PC],input.start);
      regs[0]=regs[1]=0n;
      regs[3]+=4096n;
    }
    armed=true;
    const n=cpu.run(1025n), label=[tier,compact,warm,n].join("/");
    assert(changed,label);
    assert(n>1n && n<=65n,label);
    assert.equal(regs[STOP],11n,label);
    const done=n-1n;
    if (tier) assert(cpu.counters().retired>=done,label);
    assert.equal(regs[0],7n*((done+3n)/4n),label);
    assert.equal(regs[1],(done+2n)/4n,label);
    assert.equal(regs[PC],input.start+2n*(done%4n)+1n,label);
  }
});

test("a cross-page baseline rechecks the epoch on a taken edge before executing a remapped callee", () => {
  const input=snippet("e9fb0f0000");
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-5),Buffer.from("e9fbefffff","hex")]);
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const space=new PageSpace(modules[1][1],memory), bytes=new Uint8Array(memory.buffer);
  bytes.set(input.bytes,4096);
  bytes[12288]=0xcc;
  space.map(input.start,4096n,5);
  space.map(input.start+4096n,8192n,5);
  let armed=false;
  space.codeVersion=()=>{
    if(armed){ armed=false;space.map(input.start+4096n,12288n,5); }
    return space.epoch();
  };
  const cpu=new PagedCpu(modules[1][1],{space,maximum:2n,tier:1,warmup:4,
    follow:"observed",trace:true,deopt:true});
  cpu.frame[PC]=input.start;
  assert.equal(cpu.run(100n),100n);
  assert.equal(cpu.counters().calls,1n);
  armed=true;
  assert.equal(cpu.run(100n),2n);
  assert.equal(cpu.frame[PC],input.start+4097n);
  assert.equal(cpu.frame[STOP],11n);
});

for (const promote of [false,true]) test("a private transition observes a mapping change through the "+
  (promote ? "imported" : "embedded")+" atomic epoch", () => {
  const input=snippet("488b03 e9f80f0000");
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-8),Buffer.from("e9fbefffff","hex")]);
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const mod=modules[1][1], space=new PageSpace(mod,memory);
  const data=new Uint8Array(memory.buffer), word=new BigUint64Array(memory.buffer,2048,1);
  data.set(input.bytes,4096);
  data[12288]=0xcc;
  space.map(input.start,4096n,5);
  space.map(input.start+4096n,8192n,5);
  space.map(input.dataBase,16384n,3);
  space.codeVersion=()=>{throw Error("unexpected epoch callback");};
  space.epochAddress=2049n;
  assert.throws(()=>new PagedCpu(mod,{space,maximum:2n,tier:1}),RangeError);
  space.epochAddress=2048n;
  Atomics.store(word,0,space.epoch());
  let armed=false;
  const page=space.page;
  space.page=(va,mode)=>{
    if (armed && va===input.dataBase) {
      armed=false;
      space.map(input.start+4096n,12288n,5);
      Atomics.store(word,0,space.epoch());
    }
    return page(va,mode);
  };
  const optimize=createPulmuOptimizer(mod);
  let imported;
  const baseline=Object.assign((request,receive)=>{
    if (request.wasm) return receive({module:new WebAssembly.Module(request.wasm)});
    const result=optimize(request);
    if (request.windows) imported=WebAssembly.Module.imports(result.module);
    receive(result);
  },{offload:true});
  const pages={observe:()=>({publish(){},close(){},promote(){}})};
  const cpu=new PagedCpu(mod,{space,maximum:2n,tier:1,warmup:4,
    ...(promote && {baseline,pages,promoteAfter:64}),follow:"observed",trace:true,deopt:true});
  assert.throws(()=>cpu.bindFrame(2048n),RangeError);
  cpu.frame[PC]=input.start;
  cpu.frame[3]=input.dataBase;
  assert.equal(cpu.run(300n),300n);
  if (promote) {
    assert.equal(cpu.run(300n),300n);
    assert(imported.some(i=>i.kind==="global" && i.name==="epochAddress"));
    assert(!imported.some(i=>i.name==="version"));
    assert.equal(cpu.counters().tier2Retired,0n);
  }
  assert.equal(cpu.counters().calls,1n);
  armed=true;
  assert.equal(cpu.run(300n),3n);
  assert.equal(cpu.frame[PC],input.start+4097n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.counters().tier2Retired,promote ? 2n : 0n);
});

test("Wasm links across pages keep the exact budget and guard executable aliases and permissions", () => {
  const mod=modules[1][1], input=snippet("48ffc0 ffe3");
  input.bytes=Buffer.concat([input.bytes,Buffer.alloc(4096-5),Buffer.from("48ffc1ffe2","hex")]);
  const {space,cpu}=paged(mod,input,{tier:1,warmup:2,lock:1024n});
  const next=input.entry+4096n, alias=input.dataBase+4096n;
  cpu.frame[2]=input.entry;
  cpu.frame[3]=next;
  assert.equal(cpu.run(100n),100n);
  assert.equal(cpu.frame[PC],input.entry);
  let visits=0;
  const epoch=space.epoch.bind(space);
  space.epoch=()=>{ visits++; return epoch(); };
  assert.equal(cpu.run(40001n),40001n);
  assert.equal(cpu.frame[0],10026n);
  assert.equal(cpu.frame[1],10025n);
  assert.equal(cpu.frame[PC],input.entry+3n);
  assert.equal(visits,1,"a known cycle stays in Wasm");
  space.map(alias,12288n,3);
  space.write(alias,Buffer.from("48ffc9","hex"));
  assert.equal(cpu.run(19n),19n);
  assert.equal(cpu.frame[1],10020n);
  assert.equal(cpu.frame[PC],input.entry);
  space.map(next,12288n,1);
  assert.equal(cpu.run(32n),2n);
  assert.equal(cpu.frame[PC],next);
  assert.equal(cpu.frame[STOP],10n);
  assert.equal(cpu.frame[FAULT],next);
  space.map(next,12288n,5);
  assert.equal(cpu.run(2n),2n);
  assert.equal(cpu.frame[1],10019n);
});

function codeCurrentWrapper() {
  // Typed host function (i64, i64) -> i32 as supplied by process.wasm.
  return new WebAssembly.Module(Buffer.from(
    "0061736d01000000"+"01070160027e7e017f"+"020701016501660000"+"07050101660000","hex"));
}

test("a current immutable page can relink but never vouches for a borrowed page", () => {
  const wrapper=codeCurrentWrapper();
  const mod=modules[1][1], input=snippet("ffd3 ebfc"), main=input.start;
  for (const borrowed of [false,true]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory), data=new Uint8Array(memory.buffer);
    const target=main+8192n+64n;
    data.set(borrowed?input.bytes:Buffer.from("ffc0ebfc","hex"),4096);
    data.set(Buffer.from("ffc0c3","hex"),8192+64);
    space.map(main,4096n,5);
    space.map(main+8192n,8192n,5);
    space.map(input.dataBase,12288n,3);
    let approved=0;
    space.codeCurrent=new WebAssembly.Instance(wrapper,{e:{f:base=>{
      if(base!==main) return 0;
      approved++;
      return 1;
    }}}).exports.f;
    const cpu=new PagedCpu(mod,{space,tier:1,maximum:1n,warmup:4,follow:"observed",deopt:true});
    cpu.frame[PC]=main;
    cpu.frame[3]=target;
    cpu.frame[4]=input.sp;
    assert.equal(cpu.run(400n),400n);
    const alias=input.dataBase+4096n;
    space.map(alias,8192n,3);
    space.write(alias+64n,Buffer.from("ffc1","hex"));
    const epoch=space.epoch(),n=cpu.warmChain(0n,400n,epoch,main);
    assert.equal(n,borrowed?0n:400n);
    if(borrowed) {
      assert.equal(cpu.run(400n,n,epoch),400n);
      assert.equal(cpu.frame[1],100n);
    }
    assert.equal(cpu.frame[0],borrowed?100n:400n);
    assert(approved>0);
  }
});

test("a private link proves every borrowed page against the original full validation", () => {
  const mod=modules[1][1], input=snippet("ffd3 ffd2 ebfa"), main=input.start;
  const a=main+8192n, b=main+16384n, checked=[];
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory), bytes=new Uint8Array(memory.buffer);
  bytes.set(input.bytes,4096);
  bytes.set(Buffer.from("ffc0c3","hex"),8192+64);
  bytes.set(Buffer.from("ffc1c3","hex"),12288+64);
  space.map(main,4096n,5);
  space.map(a,8192n,5);
  space.map(b,12288n,5);
  space.map(input.dataBase,16384n,3);
  const writableCode=input.dataBase+8192n;
  space.map(writableCode,24576n,7);
  let changed=false;
  // A separate typed generation source only tracks mapping changes.
  const mappings=new PageSpace(mod,memory);
  mappings.map(main,4096n,5);
  space.mappingEpoch=mappings.codeVersion;
  space.codeCurrent=new WebAssembly.Instance(codeCurrentWrapper(),{e:{f:(base,epoch)=>{
    checked.push([base,epoch]);
    return +(base===main || base===a || (base===b && !changed));
  }}}).exports.f;
  const cpu=new PagedCpu(mod,{space,tier:1,maximum:1n,warmup:4,follow:"observed",deopt:true});
  const f=cpu.frame;
  f[PC]=main;
  f[2]=b+64n;
  f[3]=a+64n;
  f[4]=input.sp;
  assert.equal(cpu.run(7n*256n),7n*256n);
  const epoch=space.epoch();
  checked.length=0;
  space.map(input.dataBase+4096n,20480n,3);
  assert.equal(cpu.warmChain(0n,700n,space.epoch(),main),700n);
  assert.deepEqual(checked.map(x=>x[0]).sort(),[main,a,b].sort());
  assert(checked.every(x=>x[1]===epoch));
  // Write to unrelated executable memory. All three
  // snapshots already passed codeCurrent under this mapping lease.
  const proven=space.epoch();
  space.write(writableCode,Buffer.from([0xcc]));
  assert.notEqual(space.epoch(),proven);
  assert.equal(cpu.warmChain(0n,700n,space.epoch(),main),700n);
  assert.equal(checked.length,3);
  assert.deepEqual([...f.slice(0,2)],[456n,456n]);
  changed=true;
  mappings.unmap(main);
  space.unmap(b);
  assert.equal(cpu.warmChain(0n,700n,space.epoch(),main),0n);
  assert(checked.every(x=>x[1]===epoch));
  assert.equal(cpu.run(700n),4n);
  assert.equal(f[PC],b+64n);
  assert.equal(f[STOP],10n);
  assert.deepEqual([...f.slice(0,2)],[457n,456n]);
});

test("the dispatcher can share an immutable proof with a warm or compiled chain until remapping", () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc");
  for(const warmup of [4,100000]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory), mappings=new PageSpace(mod,memory);
    const bytes=new Uint8Array(memory.buffer), other=input.dataBase;
    bytes.set(input.bytes,4096);
    bytes[12288]=0xcc;
    space.map(input.start,4096n,5);
    space.map(other,8192n,7);
    mappings.map(input.start,4096n,5);
    space.mappingEpoch=mappings.codeVersion;
    let valid=true, hits=0;
    space.codeCurrent=new WebAssembly.Instance(codeCurrentWrapper(),{e:{f:base=>{
      assert.equal(base,input.start);
      ++hits;
      return +valid;
    }}}).exports.f;
    const cpu=new PagedCpu(mod,{space,maximum:1n,tier:1,deopt:true,warmup,follow:"observed"});
    cpu.frame[PC]=input.start;
    assert.equal(cpu.run(100n),100n);
    assert.equal(cpu.residency().entries,warmup===4?1:0);
    for(let i=0;i<6;i++) {
      const epoch=space.epoch();
      space.write(other,Buffer.from([i]));
      assert.notEqual(space.epoch(),epoch);
      assert.equal(i%2 ? cpu.warmChain(0n,100n,space.epoch(),input.start) : cpu.run(100n),100n);
      assert.equal(hits,1);
    }
    valid=false;
    space.map(input.start,12288n,5);
    mappings.map(input.start,12288n,5);
    assert.equal(cpu.warmChain(0n,100n,space.epoch(),input.start),0n);
    assert.equal(cpu.run(100n),1n);
    assert.equal(cpu.frame[0],350n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal(cpu.residency().entries,0);
  }
});

test("linked entries on one immutable page share validation and forget it on replacement", () => {
  const wrapper=codeCurrentWrapper();
  const input=snippet("48ffc0 eb01 90 48ffc1 ebf5"), mod=modules[1][1];
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory), bytes=new Uint8Array(memory.buffer);
  bytes.set(input.bytes,4096);
  bytes[12288]=0xcc;
  space.map(input.start,4096n,5);
  let hits=0, valid=true;
  space.codeCurrent=new WebAssembly.Instance(wrapper,{e:{f:base=>{
    assert.equal(base,input.start);
    ++hits;
    return +valid;
  }}}).exports.f;
  const cpu=new PagedCpu(mod,{space,tier:1,maximum:1n,warmup:2,follow:false,deopt:true});
  cpu.frame[PC]=input.start;
  assert.equal(cpu.run(100n),100n);
  assert.equal(cpu.residency().entries,2);
  hits=0;
  space.map(input.dataBase,8192n,3);
  assert.equal(cpu.warmChain(0n,100n,space.epoch(),input.start),100n);
  assert.equal(hits,1);
  assert.deepEqual([...cpu.frame.slice(0,2)],[50n,50n]);
  valid=false;
  space.map(input.start,12288n,5);
  assert.equal(cpu.warmChain(0n,100n,space.epoch(),input.start),0n);
  assert.equal(cpu.run(100n),1n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.residency().entries,0);
});

test("warmup can reuse a newly proved image until that code page changes", () => {
  const mod=modules[1][1], input=snippet("ffc0 ebfc");
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory), bytes=new Uint8Array(memory.buffer);
  bytes.set(input.bytes,4096);
  bytes[12288]=0xcc;
  space.map(input.start,4096n,5);
  let valid=true, proofs=0;
  space.codeCurrent=new WebAssembly.Instance(codeCurrentWrapper(),{e:{f:base=>{
    assert.equal(base,input.start);
    ++proofs;
    return +valid;
  }}}).exports.f;
  const cpu=new PagedCpu(mod,{space,maximum:1n,tier:1,deopt:true,warmup:20,follow:"observed"});
  cpu.frame[PC]=input.start;
  assert.equal(cpu.run(6n),6n);
  space.map(input.dataBase,8192n,3);
  assert.equal(cpu.warmChain(0n,10n,space.epoch(),input.start),10n);
  assert.equal(cpu.frame[0],8n);
  assert.equal(proofs,1);
  assert.equal(cpu.residency().entries,0);
  valid=false;
  space.map(input.start,12288n,5);
  assert.equal(cpu.warmChain(0n,10n,space.epoch(),input.start),0n);
  assert.equal(proofs,2);
  assert.equal(cpu.run(10n),1n);
  assert.equal(cpu.frame[STOP],11n);
  assert.equal(cpu.frame[0],8n);
});

test("colliding warmup PCs retain separate visit counts through parking and invalidation", () => {
  const input=snippet("48ffc0 ffe3");
  const {space,cpu,data}=paged(modules[1][1],input,{
    tier:1,warmup:8,follow:"observed",deopt:true,
  });
  const a=input.entry,b=a^(1n<<45n)^(1n<<31n);
  space.map(b,12288n,5);
  data.set(Buffer.from("48ffc1ffe2","hex"),12288);
  const f=cpu.frame;
  f[2]=a;
  f[3]=b;
  const epoch=space.epoch();
  const warm=n=>cpu.warmChain(0n,n,epoch,f[PC]);
  assert.equal(cpu.run(4n),4n);
  assert.equal(warm(12n),12n);
  assert.deepEqual([f[PC],f[0],f[1]],[a,4n,4n]);
  assert.equal(cpu.park(),2);
  assert.equal(warm(4n),0n);
  assert.equal(cpu.run(4n),4n);
  // Three visits per entry remain. A shared counter would promote early.
  assert.equal(warm(16n),12n);
  assert.equal(cpu.residency().entries,0);
  assert.deepEqual([f[PC],f[0],f[1]],[a,8n,8n]);
  cpu.invalidate();
  // Cache a counter that still has room to run. Invalidation need
  // not advance the embedding page service's generation.
  assert.equal(cpu.run(4n),4n);
  assert.equal(warm(4n),4n);
  assert.equal(f[0],10n);
  f[PC]=b;
  cpu.invalidate();
  data[12288]=0xcc;
  assert.equal(warm(4n),0n);
  assert.equal(cpu.run(4n),1n);
  assert.equal(f[STOP],11n);
  assert.equal(f[1],10n);
});

for (const [target,mod] of modules) test("warm reentry uses the same frame with "+target+" compilation", () => {
  const input=snippet("ffe3"),a=input.start,b=a+4096n;
  const options={lock:1024n,versionedLocks:true,follow:"observed",deopt:true};
  for (const code of ["90","89d0","41ffc1","4989c2","4589ca","4885c0","450f57c0",
    "66490f7ec0","428b0406","448906","440f1106","440f1006"]) {
    const body=Buffer.from(code,"hex");
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    const jit=paged(mod,input,{...options,tier:1,warmup:48,trace:true});
    for(const {cpu,space,data} of [ref,jit]) {
      space.map(b,12288n,5);
      data.set([...body,0xeb,254-body.length],12288);
      const f=cpu.frame;
      f[3]=a; f[6]=input.dataBase; f[8]=8n;
      assert.equal(cpu.run(100n),100n);
      f[PC]=b;
      assert.equal(cpu.run(24n),24n);
    }
    const before=jit.cpu.transfers();
    for(const {cpu,data} of [ref,jit]) {
      const f=cpu.frame;
      f[PC]=a; f[3]=b;
      f[0]=0xabcde06576543210n; f[2]=125n; f[8]=16n; f[9]=0x80000000ffffffffn;
      f[26]=77n; f[42]=0x8181818181818181n; f[43]=0x57n;
      writeFlags(f,0x8d7n);
      data.fill(0x81,98304,98368);
      assert.equal(cpu.run(3n),3n,code);
    }
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame,code);
    assert.deepEqual(jit.data.subarray(98304),ref.data.subarray(98304),code);
    const after=jit.cpu.transfers();
    assert.equal(after.revisits-before.revisits,1,code);
    assert.equal(after.loaded-before.loaded,0,code+" read");
    assert.equal(after.stored-before.stored,0,code+" write");
    assert.equal(after.directRetired-before.directRetired,2,code);
  }
});

test("typed warmup crosses revisited pages until promotion and honors a changed epoch", () => {
  const input=snippet("48ffc0 ffe3"), mod=modules[1][1];
  const a=input.entry,b=a+4096n;
  const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,warmup:4,follow:"observed",deopt:true}));
  for(const vm of [ref,jit]) {
    vm.space.map(b,12288n,5);
    vm.data.set(Buffer.from("48ffc1ffe2","hex"),12288);
    vm.cpu.frame[2]=a;
    vm.cpu.frame[3]=b;
    assert.equal(vm.run(4n),4n);
  }
  const {cpu,space}=jit,f=cpu.frame;
  function resume(budget,expected) {
    const epoch=space.epoch();
    f[STOP]=f[FAULT]=0n;
    const prefix=cpu.warmChain(0n,budget,epoch,f[PC]);
    assert.equal(prefix,expected);
    assert.equal(cpu.run(budget,prefix,epoch),ref.run(budget));
    assert.deepEqual(f,ref.cpu.frame);
  }
  resume(10n,10n);
  assert.equal(cpu.residency().entries,0);
  resume(6n,2n);
  assert(cpu.residency().entries>0);
  for(const vm of [ref,jit]) {
    vm.data[16384]=0xcc;
    vm.space.map(a,16384n,5);
  }
  resume(12n,0n);
  assert.equal(f[STOP],11n);
});

test("one chain crosses all four tiers on alternating frames with exact retirement and faults", () => {
  const mod=modules[1][1], start=0x140001000n, data=0x400000000n;
  const compiler=new Compiler(mod);
  const programs=[
    "488b03 48ffc0 488903",       // Tier 0 increments the memory source.
    "48030b 48894b08",            // Tier 1 updates the accumulator.
    "f30f7e4308 660fefc1 66490f7ec1", // Tier 2 crosses XMM and GPR banks.
    "4c01ca 48895310",            // Tier 3 stores the result.
  ].map((hex,tier)=>{
    const code=Buffer.alloc(4096,0xcc), base=start+BigInt(4096*tier);
    const n=Buffer.from(hex.replaceAll(" ",""),"hex").copy(code);
    code[n]=0xe9;
    code.writeInt32LE((tier===3?-12288:4096)-n-5,n+1);
    if (!tier) return {base,code};
    compiler.load(code,base);
    const wasm=compiler.compile([base],1n,{tier,paged:true,shared:2,relocate:true,deopt:true});
    return {base,code,body:{module:new WebAssembly.Module(wasm),tier,starts:[0],deopt:true}};
  });
  function machine(reference,trace) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const bytes=Buffer.from(memory.buffer), space=new PageSpace(mod,memory);
    for (const [i,{base,code}] of programs.entries()) {
      code.copy(bytes,16384+i*4096);
      space.map(base,BigInt(16384+i*4096),5);
    }
    space.map(data,49152n,3);
    space.map(data+4096n,40960n,3);
    const options={space,maximum:1n,lock:8192n,lockMask:448n,versionedLocks:true};
    const pages={promotions:false,observe(code,_wide,_maximum,offer,_shared,base) {
      const item=programs.find(p=>p.base===base);
      assert(item.code.equals(code.subarray(0,4096)));
      if (item.body) offer(item.body);
      return {close(){}};
    }};
    const cpu=reference ? new ReferenceCpu(options) : new PagedCpu(mod,{...options,trace,pages,
      tier:1,warmup:1000000,follow:"observed",deopt:true,onCompile:()=>assert.fail("unexpected compilation")});
    return {cpu,space,bytes};
  }
  const ref=machine(true,false), traced=machine(false,true), native=machine(false,false);
  const frame=ref.cpu.frame.slice();
  let total=0n, prefixes=0n;
  for (let i=0; i<192; ++i) {
    const address=i%2 ? 4096n : 0n;
    const offset=[0,1,4087,4094,4096,8172,8184,8191][(i>>2)&7];
    const budget=BigInt(i<4?196:1+i*67%137);
    frame[0]=BigInt(i);
    frame[3]=data+BigInt(offset);
    frame[28]=0xfeedfacedeadbeefn ^ BigInt(i);
    frame[29]=BigInt(i);
    frame[PC]=programs[i%4].base;
    writeFlags(frame,i%3 ? 0x202n : 0xad7n);
    let expected;
    for (const vm of [ref,traced,native]) {
      const {cpu,space,bytes}=vm;
      cpu.bindFrame(address);
      cpu.frame.set(frame);
      const other=address===0n ? 4096 : 0;
      const inactive=bytes.subarray(other,other+1024), saved=Buffer.from(inactive);
      bytes.fill(i,40960,53248);
      if (i && i%23===0) space.map(data,49152n,3);
      const epoch=space.epoch();
      const prefix=vm===native ? cpu.warmChain(address,budget,epoch,frame[PC]) : undefined;
      if (prefix) prefixes+=prefix;
      const retired=cpu.run(budget,prefix,epoch);
      assert(inactive.equals(saved),"inactive frame changed on slice "+i);
      if (vm===ref) {
        total+=retired;
        expected=retired;
      } else {
        const label=[i,offset,budget].join("/");
        assert.equal(retired,expected,label);
        assert.deepEqual(cpu.frame,ref.cpu.frame,label);
        assert.deepEqual(bytes.subarray(40960,53248),ref.bytes.subarray(40960,53248),label);
      }
    }
  }
  const counts=traced.cpu.counters(), t0=BigInt(traced.cpu.transfers().directRetired);
  assert(t0>0n && prefixes>0n);
  assert(counts.tier2Retired>0n && counts.precompiledRetired>0n);
  assert(counts.retired>counts.tier2Retired+counts.precompiledRetired);
  assert.equal(counts.retired+t0,total);
});

test("mixed chains publish every JIT write to the shared frame across frame changes", () => {
  const mod=modules[1][1], start=0x140001000n;
  const [a,b,c,d]=[0n,1n,2n,3n].map(i=>start+i*4096n);
  for(const modifyVector of [false,true]) {
    // Warm pages A and D touch XMMs and high GPRs. B overwrites the
    // low bank, C can also modify XMM0. Re-enter A from D in a loop.
    const code=["0f28c1 4d01c8 ffe3","48ffc0 ffe2",
      modifyVector?"0f57c0 ffe7":"48ffc1 ffe7","66490f7ec1 4c01c1 ffe6"];
    const pieces=code.map(s=>snippet(s).bytes);
    function machine(mode) {
      const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
      const data=new Uint8Array(memory.buffer), space=new PageSpace(mod,memory);
      space.epochAddress=2048n;
      pieces.forEach((bytes,i)=>{
        data.set(bytes,4096*(i+1));
        space.map(start+4096n*BigInt(i),4096n*BigInt(i+1),5);
      });
      new BigUint64Array(memory.buffer,2048,1)[0]=space.epoch();
      const pages={observe(bytes,longMode,maximum,offer,shared,base) {
        if(base===b||base===c) {
          const compiler=new Compiler(mod);
          compiler.load(bytes,base);
          const wasm=compiler.compile([base],maximum,{
            tier:1,paged:true,relocate:true,shared,deopt:mode!=="plain",
          });
          const module=new WebAssembly.Module(wasm);
          const sections=WebAssembly.Module.customSections(module,"pulmu:layout");
          if(mode!=="plain") {
            assert.equal(sections.length,1);
            const [reads,writes,low,high]=new Uint8Array(sections[0]);
            assert(reads>=writes && writes>=2);
            assert(low+(high<<8)>=reads);
          } else assert.equal(sections.length,0);
          offer({module,starts:[0],tier:1});
        }
        return {close(){},publish(){assert.fail("unexpected compilation")}};
      }};
      const opts={space,maximum:1n,versionedLocks:true,lock:1024n};
      if (mode==="ref") return new ReferenceCpu(opts);
      return new PagedCpu(mod,{...opts,tier:1,trace:mode!=="process",
        warmup:1000000,follow:"observed",deopt:true,pages});
    }
    const machines=["ref","plain","checked","process"].map(machine);
    for(let i=0;i<56;i++) {
      const n=i<5?200n:BigInt(1+i%43);
      for(const cpu of machines) {
        cpu.bindFrame(i%2?3072n:0n);
        const f=cpu.frame;
        f.fill(0n,0,124);
        f[PC]=a;f[3]=b;f[2]=c;f[7]=d;f[6]=a;
        f[28]=BigInt(1000+i);f[29]=99n;f[8]=BigInt(i);
        f[0]=50n;f[9]=45n;
        assert.equal(cpu.run(n),n);
        assert.deepEqual(f,machines[0].frame,[modifyVector,machines.indexOf(cpu),i].join("/"));
      }
    }
    const [,plain,checked]=machines;
    assert(checked.profile().some(e=>e.frameInputs>=e.frameOutputs && e.wasmLocals>=e.frameInputs));
    assert(plain.profile().every(e=>e.frameInputs===undefined));
    for (const cpu of [plain,checked]) {
      assert(cpu.counters().retired>0n);
      assert(cpu.transfers().directRetired>0);
      for (const key of ["loaded","stored","carriedSlots","directSteps"])
        assert.equal(cpu.transfers()[key],0,key);
    }
  }
});

test("revisited pages keep live registers through a fault, remapping and a compiled successor", () => {
  const mod=modules[1][1], input=snippet("48ffc0 ffe3");
  const a=input.entry,b=a+4096n,c=b+4096n;
  for(const locks of [{},{lock:1024n},{lock:1024n,versionedLocks:true}]) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const space=new PageSpace(mod,memory),bytes=new Uint8Array(memory.buffer);
    const epoch=new BigUint64Array(memory.buffer,2048,1);
    space.epochAddress=2048n;
    const page=space.page;
    let remap=false;
    space.page=(va,mode)=>{
      if(remap && va===input.dataBase) {
        remap=false;
        space.map(c,24576n,5);
        Atomics.store(epoch,0,space.epoch());
      }
      return page(va,mode);
    };
    bytes.set(input.bytes,4096); // inc rax, jmp rbx
    bytes.set(Buffer.from("488b0e4801c1ffe2","hex"),8192); // mov rcx,[rsi], add rcx,rax, jmp rdx
    bytes.set(Buffer.from("4989c8ffe7","hex"),12288); // mov r8,rcx, jmp rdi
    bytes[16384]=40;
    bytes[24576]=0xcc;
    for(const [pc,host] of [[a,4096n],[b,8192n],[c,12288n]]) space.map(pc,host,5);
    space.map(input.dataBase,16384n,3);
    Atomics.store(epoch,0,space.epoch());
    const cpu=new PagedCpu(mod,{space,...locks,maximum:1n,tier:1,warmup:16,follow:"observed",deopt:true});
    const f=cpu.frame;
    f[PC]=a; f[2]=c; f[3]=b; f[6]=input.dataBase; f[7]=a;
    assert.equal(cpu.run(7n),7n);
    assert.equal(f[8],41n);
    function resume(n,k) {
      f[STOP]=f[FAULT]=0n;
      assert.equal(cpu.warmChain(0n,n,space.epoch(),f[PC]),k);
    }
    resume(14n,14n);
    assert.equal(f[0],3n);
    assert.equal(f[8],43n);
    assert.equal(f[PC],a);
    f[6]+=4096n;
    resume(12n,2n);
    assert.equal(f[0],4n);
    assert.equal(f[1],43n);
    assert.equal(f[PC],b);
    assert.equal(f[STOP],7n);
    assert.equal(f[FAULT],f[6]);
    // Re-enter directly on the prepared load. A read fault with no
    // retired instructions must still publish its stop and address.
    resume(3n,0n);
    assert.equal(f[STOP],7n);
    assert.equal(f[FAULT],f[6]);
    assert.equal(f[PC],b);
    f[6]=input.dataBase;
    f[PC]=c; f[7]=c;
    assert.equal(cpu.run(80n),80n);
    assert(cpu.residency().entries>0);
    f[PC]=a; f[7]=a;
    resume(7n,7n);
    assert.equal(f[8],45n);
    remap=true;
    resume(12n,5n);
    assert.equal(f[0],6n);
    assert.equal(f[1],46n);
    assert.equal(f[8],45n);
    assert.equal(f[PC],c);
    assert.equal(f[STOP],1n);
    assert.equal(cpu.run(7n),1n);
    assert.equal(f[8],45n);
    assert.equal(f[STOP],11n);
  }
});

for (const trace of [false,true]) test("a compiled caller can revisit an interpreted callee and stop at its precise fault, trace="+trace, () => {
  const input=snippet("48ffc0 ffe3"), mod=modules[1][1];
  const {cpu,data,space}=paged(mod,input,{tier:1,warmup:8,follow:"observed",deopt:true,trace});
  const a=input.entry,b=a+4096n,f=cpu.frame;
  data.set(Buffer.from("488b0effe2","hex"),12288);
  space.map(b,12288n,5);
  f[2]=f[3]=a;
  f[6]=input.dataBase;
  data[98304]=42;
  assert.equal(cpu.run(40n),40n);
  f[3]=b;
  assert.equal(cpu.run(4n),4n);
  assert.equal(f[1],42n);
  data[98304]=67;
  const resume=()=>trace ? cpu.run(8n) : cpu.warmChain(0n,8n,space.epoch(),a);
  assert.equal(resume(),8n);
  assert.equal(f[1],67n);
  const before=cpu.transfers();
  f[6]+=4096n;
  assert.equal(resume(),2n);
  if (trace) {
    assert.equal(cpu.transfers().refills,before.refills);
    assert.equal(cpu.transfers().revisits,before.revisits+1);
  }
  assert.equal(f[PC],b);
  assert.equal(f[FAULT],f[6]);
  assert.equal(f[STOP],7n);
  assert.equal(f[1],67n);
  assert.equal(f[0],24n);
});

test("a revisited split instruction reports its own missing suffix on a zero-length prefix", () => {
  const input=snippet("ffe3"), mod=modules[1][1];
  const {cpu,data,space}=paged(mod,input,{tier:1,warmup:8,follow:"observed",deopt:true});
  const b=input.start+4096n, f=cpu.frame;
  data[12288+4095]=0x48;
  space.map(b,12288n,5);
  f[3]=b+4095n;
  assert.equal(cpu.run(5n),1n);
  assert.equal(f[STOP],10n);
  f[STOP]=f[FAULT]=0n;
  const epoch=space.epoch();
  const n=cpu.warmChain(0n,5n,epoch,f[PC]);
  assert.equal(n,0n);
  assert.equal(f[STOP],10n);
  assert.equal(cpu.run(5n,n,epoch),0n);
  assert.equal(f[FAULT],b+4096n);
  assert.equal(f[PC],b+4095n);
});

test("native linked prefixes resume once at short budgets, splits and changed code", () => {
  const mod=modules[1][1],input=snippet("48ffc0 488b13 ebf8");
  const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,warmup:4,follow:"observed",deopt:true,
    lock:1024n,versionedLocks:true}));
  for(const {cpu,data} of [ref,jit]) {
    cpu.frame[3]=input.dataBase;
    data[98304]=61;
    assert.equal(cpu.run(300n),300n);
  }
  const {cpu,space}=jit;
  const warm=cpu.warmChain;
  assert.equal(warm(4096n,6n,space.epoch(),cpu.frame[PC]),0n,"different CPU frame");
  const call=budget=>{
    const expected=ref.run(budget),epoch=space.epoch(),f=cpu.frame;
    f[STOP]=f[FAULT]=0n;
    const n=warm(0n,budget,epoch,f[PC]);
    const stop=f[STOP];
    assert.equal(cpu.run(budget,n,epoch),expected);
    assert.deepEqual(f,ref.cpu.frame);
    return [n,stop];
  };
  assert.deepEqual(call(300n),[300n,0n]);
  assert.deepEqual(call(1n),[0n,24n]);
  call(2n);
  assert.deepEqual(call(7n),[6n,24n]);
  call(2n);
  for(const vm of [ref,jit]) vm.cpu.frame[3]=input.dataBase+4095n;
  assert.deepEqual(call(20n),[1n,26n]);
  assert.equal(cpu.frame[STOP],7n);
  for(const vm of [ref,jit]) {
    vm.cpu.frame[PC]=input.start;
    vm.cpu.frame[3]=input.dataBase;
    vm.data[12288]=0xcc;
    vm.space.map(input.start,12288n,5);
  }
  assert.deepEqual(call(20n),[0n,0n]);
  assert.equal(cpu.frame[STOP],11n);
});

test("long loops can replace a live baseline at the committed header and spend exactly the remaining budget", () => {
  const mod=modules[1][1],optimize=createPulmuOptimizer(mod);
  // The preheader must run only once. The long inner loop updates
  // flags and memory and may run out of fuel partway through a trip.
  const input=snippet("b801000000 eb00 4801d0 488903 48ffc1 48ffc9 ebf2");
  const start=input.start, header=start+7n;
  const options={tier:1,warmup:4,lock:1024n,versionedLocks:true,follow:"observed",deopt:true};
  for (const tail of [0n,1n,3n,4n,5n,12n,7003n]) for(const remap of [false,true]) {
    let job;
    const installs=[];
    const registry=createPulmuPageRegistry({
      notify:(client,message)=>client.receive(structuredClone(message)),
      compile(message,finish){ job={message,finish}; },
    });
    const client=createPulmuPageClient(registry.index,msg=>registry.handle(client,structuredClone(msg)));
    let first=true;
    const pages={...client,observe(...args) {
      const channel=client.observe(...args);
      if(first) {
        first=false;
        const result=optimize({bytes:args[0],tier:"tier1",entries:[0,7],hints:Uint32Array.of(0,7),
          maximum:2n,longMode:true,shared:2});
        assert.deepEqual(result.starts,[0,7]);
        channel.publish(result);
        args[3](result);
      }
      return channel;
    }};
    const vm=paged(mod,input,{...options,pages,promoteAfter:450,onInstall:e=>installs.push(e.tier)});
    const ref=paged(mod,input,{...options,tier:0,reference:true});
    for(const {cpu} of [vm,ref]) {
      cpu.frame[2]=0x8000000000000001n;
      cpu.frame[3]=input.dataBase;
      assert.equal(cpu.run(502n),502n);
      assert.equal(cpu.frame[PC],header);
    }
    const {cpu,space}=vm, epoch=space.epoch();
    assert.deepEqual(job.message.entries,[0,7]);
    const prefix=cpu.warmChain(0n,75n,epoch,header);
    assert.equal(prefix,75n);
    assert.equal(cpu.frame[PC],header);
    assert.equal(cpu.frame[STOP],0n);
    assert.equal(ref.run(prefix),prefix);
    assert.deepEqual(cpu.frame,ref.cpu.frame);
    const promoted=optimize(job.message);
    assert.deepEqual(promoted.starts,[0,7]);
    job.finish(promoted);
    assert.equal(cpu.warmChain(0n,25n,epoch,header),0n);
    if(remap) for(const {data,space} of [vm,ref]) {
      data[12288+7]=0xcc;
      space.map(start,12288n,5);
    }
    const charged=ref.run(tail);
    assert.equal(cpu.run(prefix+tail,prefix,epoch),prefix+charged);
    assert.deepEqual(cpu.frame,ref.cpu.frame);
    assert.deepEqual(vm.data.slice(98304,98312),ref.data.slice(98304,98312));
    assert.equal(vm.data[1024]&1,0);
    assert.deepEqual(installs,remap?[1]:[1,2]);
    assert.throws(()=>cpu.run(2n,3n,epoch),RangeError);
  }
});

test("a promotion interrupts native links until the worker applies the upgrade", () => {
  const input=snippet("48ffc0 ebfb");
  let offer,artifact,hot=0;
  const pages={observe(_bytes,_mode,_max,receive) {
    offer=receive;
    return {publish:a=>{artifact=a;},promote:()=>++hot};
  }};
  const {space,cpu}=paged(modules[1][1],input,{tier:1,warmup:2,pages,promoteAfter:120});
  const warm=()=>cpu.warmChain(0n,100n,space.epoch(),cpu.frame[PC]);
  assert.equal(cpu.run(100n),100n);
  assert.equal(hot,0);
  assert.equal(warm(),100n);
  assert.equal(warm(),0n);
  assert.equal(cpu.run(100n),100n);
  assert.equal(hot,1);
  assert.equal(warm(),100n);
  offer({...artifact,tier:2});
  assert.equal(warm(),0n);
  assert.equal(cpu.run(100n),100n);
  assert.equal(warm(),100n);
  assert.equal(cpu.frame[0],300n);
});

test("dynamic link hints compare the whole PC, survive collisions and drop stale code", () => {
  const input=snippet("48ffc0 ffe3");
  const {space,cpu,data}=paged(modules[1][1],input,{tier:1,warmup:2,lock:1024n});
  // Bits 45 and 31 both fold onto bit 3 of the 14-bit hint.
  const first=input.entry, second=first^(1n<<45n)^(1n<<31n);
  const host=BigInt(data.length-4096);
  space.map(second,host,5);
  data.set(Buffer.from("48ffc9ffe2","hex"),Number(host));
  cpu.frame[2]=first;
  cpu.frame[3]=second;
  assert.equal(cpu.run(4000n),4000n);
  assert.equal(cpu.frame[PC],first);
  assert.equal(cpu.frame[0],1000n);
  assert.equal(cpu.frame[1],BigInt.asUintN(64,-1000n));
  cpu.invalidate();
  data.set(Buffer.from("48ffc1ffe2","hex"),Number(host));
  assert.equal(cpu.run(4000n),4000n);
  assert.equal(cpu.frame[PC],first);
  assert.equal(cpu.frame[0],2000n);
  assert.equal(cpu.frame[1],0n);
});

test("BND-prefixed branches use the end of the complete instruction for targets and return addresses", () => {
  // JAE skips INT3. CALL jumps past the second INT3 and returns to it.
  const input=snippet("f27301 cc f2e801000000 cc f2c3"),mod=modules[1][1];
  for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(17,0n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(PC),input.entry+4n);
    assert.equal(vm.run(2n),2n);
    assert.equal(vm.get(PC),input.entry+10n);
    assert.equal(vm.get(4),input.sp);
    vm.put(PC,input.entry);
    vm.put(17,1n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(PC),input.entry+3n);
  }
});

test("prefetch hints consume SIB and displacement without probing pages, streaming writes store normally", () => {
  const input=snippet("0f18848012345678 0f0d08 480fc30b 0f2b4310 660fe74b20");
  const mod=modules[1][1];
  for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(0,-1n); vm.put(1,65537n); vm.put(3,input.dataBase);
    for (let i=0;i<4;i++) vm.put(i+26,BigInt(i+4));
    const before=vm.flags();
    assert.equal(vm.run(5n),5n);
    assert.equal(vm.get(PC),input.entry+BigInt(input.bytes.length));
    assert.equal(vm.flags(),before);
    const out=Buffer.from(Array.from({length:48},(_,i)=>vm.getData(i)));
    assert.equal(out.readBigUInt64LE(),65537n);
    for(let i=0;i<4;i++) assert.equal(out.readBigUInt64LE(16+i*8),BigInt(i+4));
  }
});

test("FPREM and FPREM1 report quotient bits and iterate through a large exponent gap", () => {
  const mod=modules[1][1];
  for(const [op,x,y,expected,cc] of [
    ["f8",-7,2,-1,0x4200n],["f5",-7,2,1,0x100n],["f5",-5,2,-1,0x4000n],
    ["f5",3,5,-2,0x200n],["f5",2.5,5,2.5,0n],["f8",-4,2,-0,0x4000n],
    ["f8",2**1000,3,1],["f5",2**1001,3,-1],["f8",42,0,NaN],
  ]) {
    const input=snippet("dbe3 dd03 dd4308 d9"+op+" dd5b10");
    input.data.writeDoubleLE(y);
    input.data.writeDoubleLE(x,8);
    for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(3,input.dataBase);
      assert.equal(vm.run(4n),4n);
      let steps=1;
      while(vm.get(60)&0x400n) {
        assert(++steps <= 33);
        vm.put(PC,input.entry+7n);
        assert.equal(vm.run(1n),1n);
      }
      assert.equal(steps>1,x>=2**1000);
      if (cc !== undefined) assert.equal(vm.get(60) & 0x4700n,cc);
      assert.equal(vm.run(1n),1n);
      const out=Buffer.from(Array.from({length:8},(_,i)=>vm.getData(i+16))).readDoubleLE();
      assert.equal(out,expected,op+" "+x+" "+y);
    }
  }
});

test("x87 sine, cosine and tangent preserve signs and reduce arguments before rounding", () => {
  const mod=modules[1][1];
  for (const [op,calc,second] of [["fe",Math.sin],["ff",Math.cos],["fb",Math.cos,Math.sin],["f2",()=>1,Math.tan]]) {
    const input=snippet("dbe3 dd03 d9"+op+" dd5b08 dd5b10");
    for (const x of [0,-0,0.25,-1,2,-3.75,5.3,-1e10,Math.PI,Math.PI/2,2**-750,2**62,2**63]) {
      input.data.writeDoubleLE(x);
      for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
        vm.put(3,input.dataBase);
        assert.equal(vm.run(3n),3n);
        const rejected=x===2**63;
        const pushed=second && !rejected;
        assert.equal(vm.get(60)&0x3c00n,rejected ? 0x3c00n : pushed ? 0x3000n : 0x3800n);
        assert.equal(vm.run(pushed ? 2n : 1n),pushed ? 2n : 1n);
        const data=Buffer.from(Array.from({length:16},(_,i)=>vm.getData(i+8)));
        for (const [i,fn] of (pushed ? [calc,second] : [calc]).entries()) {
          const expected = rejected ? x : fn(x);
          const actual = data.readDoubleLE(i*8);
          assert(Object.is(expected,actual) || (expected !== 0 && Math.abs(expected-actual) <= Math.abs(expected)*Number.EPSILON),
            op+"("+x+") = "+actual+", expected "+expected);
        }
      }
    }
  }
});

test("repeated x87 powers retain both words across control changes, collisions and other helpers",()=>{
  const mod=modules[1][1],execution=Compiler.execution(mod);
  // The flat compiler exposes the uncached x87 arithmetic. Exercise the
  // same public helpers imported by prepared bodies on the live CPU.
  const ref=new Compiler(mod).arithmetic;
  function cpu(trace) {
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    return bindEngine(execution,{memory,page:()=>-1n},{shared:2,trace});
  }
  const live=cpu(false),traced=cpu(true),top=1n<<63n;
  const read=(vm,args)=>[unsigned(vm.fp(...args)),unsigned(vm.fpMeta())];
  const one=[top,0x3fffn],half=[top,0x3ffen];
  const samples=[
    [11,...one,top+1n,0x3fffn],[11,...one,top+2n,0x3fffn],
    [11,...half,top+1n,0x3fffn],[11,top+1n,0x3fffn,...half],
    [11,...one,...half],[11,...one,top,0xbffen],[11,...one,0n,0n],
    [11,...one,1n,0n],[11,0n,0x8000n,0n,0n],[11,...one,top,0x7fffn],
    [12,...one,...half],[12,...one,top,0xbffen],[12,...one,0n,0x8000n],
    [13,...half,...half],[13,top,0xbffen,top,0xbffen],
    [13,...half,top+2n,0x7fffn],[13,...half,1n,0n],[13,top+3n,0x7fffn,...half],
    [13,0n,0x8000n,0n,0x8000n],[13,1n,0x3fffn,...half],
  ];
  for (const control of [0x37fn,0x77fn,0xb7fn,0xf7fn,0x7fn,0x27fn,0x37dn,0x35fn]) {
    for (const sample of samples) {
      const args=[...sample,control],expected=read(ref,args);
      for (const vm of [live,traced]) {
        assert.deepEqual(read(vm,args),expected);
        read(vm,[1,...one,...half,control]);
        assert.deepEqual(read(vm,args),expected);
      }
    }
  }
  // Fill beyond the bounded table. Walk backwards so this covers
  // immediate hits, evictions and reuse after a conflicting insert.
  const many=Array.from({length:1300},(_,i)=>[11,...one,top+(BigInt(i)<<51n),0x3ffen,0x37fn]);
  const expected=many.map(a=>read(ref,a));
  for(let pass=0;pass<2;++pass) for(let i=0;i<many.length;++i) {
    const j=pass?many.length-1-i:i;
    assert.deepEqual(read(live,many[j]),expected[j]);
  }
});

test("x87 logarithm, small arguments, exponent rounding and scaling", () => {
  const mod = modules[1][1];
  const cases = [
    ["f1",5,8,15],["f1",2,0.75,2*Math.log2(0.75)],["f1",1,0,-Infinity],
    ["f1",0,Infinity,NaN],["f1",-1,0.5,1],["f1",2,-1,NaN],
    ["f1",0.25,2 ** -1022,-255.5],["f1",2,1-2**-53,2*Math.log2(1-2**-53)],
    ["f9",7,-0.25,7*Math.log2(0.75)],["f9",1,-0,-0],
    ["f9",2**600,2**-600,Math.LOG2E],
    ["f0",0,1,1],["f0",0,-1,-0.5],["f0",0,-0,-0],
    ["f0",0,-0.5,Math.expm1(-0.5*Math.LN2)],["f0",0,2**-600,2**-600*Math.LN2],
    ["fd",-2.99,11,2.75],["fd",2.99,0.75,3],["fd",1e300,2,Infinity],
    ["fd",-1e300,-2,-0],["fd",Infinity,0,NaN],
  ];
  for (const [op,y,x,expected] of cases) {
    const input = snippet("dbe3 dd03 dd4308 d9" + op + " dd5b10");
    input.data.writeDoubleLE(y);
    input.data.writeDoubleLE(x,8);
    for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(3,input.dataBase);
      assert.equal(vm.run(5n),5n);
      const out = Buffer.from(Array.from({length:8},(_,i)=>vm.getData(i+16))).readDoubleLE();
      assert(Object.is(out,expected) || (expected !== 0 && Number.isFinite(expected) &&
        Math.abs(out-expected) <= Math.abs(expected)*Number.EPSILON),op+" "+x+" "+y+" -> "+out+" expected "+expected);
    }
  }
});

test("FRNDINT honors the x87 control word and carries through 2^63", () => {
  const mod = modules[1][1];
  for (const [control,expected] of [[0,-2],[1,-3],[2,-2],[3,-2]]) {
    const input = snippet("dbe3 d96b08 dd03 d9fc dd5b10");
    input.data.writeDoubleLE(-2.5);
    input.data.writeUInt16LE(0x37f | (control << 10),8);
    for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(3,input.dataBase);
      assert.equal(vm.run(4n),4n);
      assert.equal(vm.get(60) & 0x220n, control === 1 ? 0x220n : 0x20n);
      assert.equal(vm.run(1n),1n);
      const out = Buffer.from(Array.from({length:8},(_,i)=>vm.getData(i+16))).readDoubleLE();
      assert.equal(out,expected);
    }
  }
  const input = snippet("dbe3 db2b d9fc");
  input.data.writeBigUInt64LE(0xffffffffffffffffn);
  input.data.writeUInt16LE(16383+62,8);
  for (const vm of [initialize(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(3,input.dataBase);
    assert.equal(vm.run(3n),3n);
    assert.equal(unsigned(vm.get(72)),1n << 63n);
    assert.equal(vm.get(73),16383n+63n);
    assert.equal(vm.get(60) & 0x221n,0x220n);
  }
});

test("RSQRT and RCP preserve NaN payloads, signed zero, scalar tails and MXCSR across tiers", () => {
  const mod=modules[1][1];
  const pair=(a,b)=>BigInt(a) | (BigInt(b)<<32n);
  const samples=[
    // Input, reciprocal square root and reciprocal as f32 bits.
    [0,0x7f800000,0x7f800000],[0x80000000,0xff800000,0xff800000],
    [1,0x7f800000,0x7f800000],[0x807fffff,0xff800000,0xff800000],
    [0x40800000,0x3f000000,0x3e800000],[0xc0800000,0xffc00000,0xbe800000],
    [0x7f800000,0,0],[0xff800000,0xffc00000,0x80000000],
    [0x7f801234,0x7fc01234,0x7fc01234],[0xffc05555,0xffc05555,0xffc05555],
    [0x00800000,0x5f000000,0x7e800000],[0x7f000000,0x1fb504f3,0],
  ];
  for(const [op,k] of [["52",1],["53",2]]) {
    const input=snippet("0f"+op+"c1");
    for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      for(let i=0;i<samples.length;i+=4) {
        const [a,b,c,d]=samples.slice(i,i+4);
        vm.put(PC,input.entry);
        vm.put(58,0xe041n);
        vm.put(28,pair(a[0],b[0]));
        vm.put(29,pair(c[0],d[0]));
        assert.equal(vm.run(1n),1n);
        assert.equal(unsigned(vm.get(26)),pair(a[k],b[k]));
        assert.equal(unsigned(vm.get(27)),pair(c[k],d[k]));
        assert.equal(vm.get(58),0xe041n);
      }
    }
    // Only the final four bytes of this page are readable at the operand.
    const scalar=snippet("f30f"+op+"03");
    scalar.data.writeFloatLE(4,4092);
    for(const vm of [initialize(mod,scalar),translated(mod,scalar),translated(mod,scalar,{tier:2})]) {
      vm.put(3,scalar.dataBase+4092n);
      vm.put(26,pair(0,0x87654321));
      vm.put(27,0x1234n);
      assert.equal(vm.run(1n),1n);
      assert.equal(unsigned(vm.get(26)),pair(samples[4][k],0x87654321));
      assert.equal(vm.get(27),0x1234n);
    }
  }
});

test("SSE horizontal arithmetic, dot masks and integral rounding preserve MXCSR", () => {
  const mod = modules[1][1];
  function pair(a, b) {
    const buffer = Buffer.alloc(8);
    buffer.writeFloatLE(a);
    buffer.writeFloatLE(b,4);
    return buffer.readBigUInt64LE();
  }
  for (const [op,lo,hi,flags=0] of [
    ["660f3a40c17f",pair(17,17),pair(17,17)],
    ["660f3a40c1f5",pair(37,0),pair(37,0)],
    ["f20f7cc1",pair(3,7),pair(3,9)],
    ["f20f7dc1",pair(-1,-1),pair(-1,-1)],
    ["f20fd0c1",pair(0,4),pair(-1,9)],
    ["660f3a08c100",pair(2,-2),pair(-0,3),32],
    ["660f3a08c109",pair(1,-3),pair(-1,3)],
    ["660f3a0ac102",pair(2,2),pair(3,4),32],
    ["660f3a0ac108",0x400000007fc00001n,pair(3,4),1],
  ]) {
    const input = snippet(op);
    for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      const round = op.startsWith("660f3a0");
      const a = op.endsWith("0ac108") ? 0x7f800001n : round ? pair(1.5,-2.5) : pair(1,2);
      [pair(1,2),pair(3,4),a,round ? pair(-0.5,3.125) : pair(4,5)].forEach((x,i)=>vm.put(26+i,x));
      vm.put(58,0x1f80n);
      assert.equal(vm.run(1n),1n,op);
      assert.equal(unsigned(vm.get(26)),lo,op);
      assert.equal(unsigned(vm.get(27)),hi,op);
      assert.equal(vm.get(58),0x1f80n | BigInt(flags),op);
    }
  }
});

test("SSE4.2 explicit and implicit lengths, text masks, index and flags", () => {
  const mod = modules[1][1];
  // A = "ab", B = "acbab". The implicit lengths stop before a later 'a'.
  const cases = [
    ["60","00",0x1dn], ["60","40",0xffffff00ffn],
    ["62","10",0xffe2n], ["62","30",2n],
    ["60","0c",8n], ["62","08",0xffe1n], ["60","04",0x1dn],
    ["61","00",0n], ["61","40",4n], ["63","4c",3n], ["63","10",1n],
  ];
  for (const [op, imm, expected] of cases) {
    const input = snippet("660f3a" + op + "ca" + imm);
    for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(28, 0x6261n);
      vm.put(30, 0x61006261626361n);
      vm.put(0, 0x1234fffffffen);
      vm.put(2, 0x100000005n);
      vm.put(1, -1n);
      vm.put(27, -1n);
      assert.equal(vm.run(1n),1n);
      const index = op === "61" || op === "63";
      assert.equal(unsigned(vm.get(index ? 1 : 26)),expected,op + imm);
      if (!index) assert.equal(vm.get(27),0n);
      const bit0 = ["10","30","0c","4c"].includes(imm) ? 0n : 0x800n;
      assert.equal(vm.flags() & 0x8d5n, 0xc1n | bit0, op + imm);
    }
  }
  // REX.W uses the full, saturated count even for INT64_MIN.
  const input = snippet("66480f3a61ca01 660f3a61ca01");
  for (const vm of [initialize(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(0, 1n << 63n);
    vm.put(2, 1n);
    vm.put(28, 0x100000000n);
    vm.put(30, 1n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(1),0n);
    assert.equal(vm.flags() & 0xc0n,0x40n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(1),8n);
    assert.equal(vm.flags() & 0x8d5n,0xc0n);
  }
});

test("CRC32 consumes little endian bytes and always clears the destination high half", () => {
  for (const code of ["f2480f38f103", "f20f38f103 f20f38f14304",
    "66f20f38f103 f2660f38f14302 f20f38f14304"]) {
    const input = snippet(code + " f20f38f0c1");
    input.data.write("12345678");
    const mod = modules[0][1];
    for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(0,-1n); vm.put(3,input.dataBase); vm.put(1,57n);
      const flags = vm.flags(), steps = BigInt(code.split(" ").length + 1);
      assert.equal(vm.run(steps),steps,code);
      assert.equal(vm.get(0),0xe3069283n ^ 0xffffffffn,code);
      assert.equal(vm.flags(), flags);
    }
  }
});

test("relocatable code preserves RIP-relative loads, call/return, absolute immediates and 32-bit wrap", () => {
  const original=0x140001000n, other=0x7ff333001000n;
  const bytes=Buffer.alloc(40);
  // MOV RAX,[RIP+25], CALL local, MOV RBX,RAX, INT3. Callee reads its
  // caller's return PC and writes an ordinary constant with the same bits.
  Buffer.from("488b0519000000e8040000004889c3cc488b0c2448ba","hex").copy(bytes);
  bytes.writeBigUInt64LE(original+12n,22);
  bytes[30]=0xc3;
  bytes.writeBigUInt64LE(0xcab005en,32);
  const mod=modules[1][1];
  for(const tier of [1,2]) {
    const compiler=new Compiler(mod);
    function build(code,base,longMode=true) {
      compiler.load(code,base,longMode);
      return compiler.compile([base],2n,{tier,paged:true,relocate:true});
    }
    const binary=build(bytes,original);
    assert.deepEqual(build(bytes,other),binary);
    const memory=new WebAssembly.Memory({initial:2n, maximum:2n, address:"i64",shared:true});
    const space=new PageSpace(mod,memory);
    space.map(other,4096n,5);
    space.map(0x20000n,16384n,3);
    new Uint8Array(memory.buffer,4096).set(bytes);
    const f=new BigUint64Array(memory.buffer,0,128);
    f[PC]=other;
    f[4]=0x20800n;
    const instance=bin=>new WebAssembly.Instance(new WebAssembly.Module(bin),{env:{memory,page:space.page}}).exports.f;
    const run=instance(binary);
    assert.equal(run(0n,other,0n,0n,20n),7n);
    assert.equal(f[STOP],11n);
    assert.equal(f[PC],other+16n);
    assert.equal(f[3],0xcab005en);
    assert.equal(f[1],other+12n);
    assert.equal(f[2],original+12n);
    assert.equal(f[4],0x20800n);
    const jump=instance(build(Buffer.from("ebfb","hex"),0x401000n,false));
    f[PC]=0n;
    assert.equal(jump(0n,0n,0n,0n,5n),1n);
    assert.equal(f[PC],0xfffffffdn);
  }
});

test("FXAM classifies the current logical x87 slot and preserves TOP and exception flags", () => {
  const input=snippet("d9e5");
  for (const vm of [initialize(modules[0][1],input),translated(modules[1][1],input,{tier:2})]) {
    const bit=1n<<63n;
    for (const [sig, exp, code] of [[0n,0n,0x4000n],[1n,0n,0x4400n],[bit,1n,0x400n],
        [bit,0x7fffn,0x500n],[bit+1n,0x7fffn,0x100n],[1n,1n,0n]]) {
      for(const sign of [0n,1n]) for(const empty of [false,true]) {
        vm.put(PC,input.entry);
        vm.put(59,0x37fn);
        vm.put(60,0x5f20n);
        vm.put(61,empty ? 3n<<6n : 3n);
        vm.put(72,sig);
        vm.put(73,exp | sign<<15n);
        assert.equal(vm.run(1n),1n);
        assert.equal(vm.get(60),0x1820n | (empty ? 0x4100n : code) | sign<<9n);
        assert.equal(unsigned(vm.get(72)),sig);
      }
    }
  }
});

test("live interpreter promotes at a branch boundary, yields for faults and resumes across tiers", () => {
  for (const options of [{tier:0}, {tier:1,warmup:2}, {tier:2,warmup:2}]) {
    const input=snippet("b905000000 f048ff03 ffc9 75f8 cc");
    const compiles = [];
    const {cpu,space,data}=paged(modules[1][1],input,{...options,lock:1024n,onCompile:info=>compiles.push(info)});
    cpu.frame[3]=input.dataBase+4092n;
    const view = new DataView(data.buffer);
    view.setUint32(98304+4092,0xfffffffe,true);
    assert.equal(cpu.run(12n),1n);
    assert.equal(cpu.frame[PC],input.entry+5n);
    assert.equal(cpu.frame[STOP],8n);
    assert.equal(cpu.frame[FAULT],input.dataBase+4096n);
    assert.equal(view.getUint32(1024,true),0);
    assert.equal(view.getUint32(98304+4092,true),0xfffffffe);
    space.map(input.dataBase+4096n,65536n,3);
    assert.equal(cpu.run(5n),5n);
    assert.equal(cpu.frame[1],3n);
    assert.equal(view.getUint32(98304+4092,true),0);
    assert.equal(view.getUint32(65536,true),1);
    assert.equal(cpu.run(25n),11n);
    assert.equal(cpu.frame[STOP],11n);
    assert.equal(cpu.frame[1],0n);
    assert.equal(view.getUint32(98304+4092,true),3);
    assert.equal(view.getUint32(1024,true),0);
    assert.equal(compiles.length,options.tier===0 ? 0 : 1);
  }
});

test("SIMD comparisons respect limits, register updates, both branch forms and second-load faults", () => {
  for (const tail of ["380c03 720c 770b 4883c001 4839c6 75ec", "380c03 750a 4883c001 4839f0 75ee",
    "3a0c03 7509 48ffc0 4839f0 75ef"]) {
    const input = snippet("0fb60c07 " + tail + " cc cc cc");
    for (const [level,lock,versionedLocks] of [[2,null,false],[2,1024n,false],
      [1,null,false],[1,1024n,false],[1,1024n,true]]) {
      const lockMask = lock ? 960n : 0n;
      const [ref, jit] = [0,level].map(tier => paged(modules[1][1], input,
        {tier,lock,lockMask,versionedLocks,...(level===1?{warmup:2,follow:"observed",deopt:true}:{})}));
      const second = input.dataBase + 8192n;
      for (const {space} of [ref,jit]) space.map(second,65536n,3);
      const start = ref.cpu.frame.slice();
      function run(length,budget,diff=-1,first=9,other=1,alias=false) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          cpu.frame[1] = 0x123456789abcdef0n;
          cpu.frame[6] = BigInt(length);
          cpu.frame[7] = input.dataBase + BigInt(first);
          cpu.frame[3] = (alias ? input.dataBase : second) + BigInt(other);
          for (let i=0; i<64; ++i) {
            const byte = (i*73+21)&255;
            if (first+i<4096) data[98304+first+i] = byte;
            if (other+i<4096) data[65536+other+i] = i===diff ? byte^0x80 : byte;
          }
        }
        const count = ref.run(BigInt(budget));
        assert.equal(jit.run(BigInt(budget)), count);
        assert.deepEqual(jit.cpu.frame, ref.cpu.frame, [tail,length,budget,diff,first,other].join("/"));
        if (lock) for (let i=1024;i<2048;i+=64)
          assert.equal(jit.data[i]&(versionedLocks?1:255),0);
      }
      for (let n=1; n<=48; ++n) {
        run(n,512);
        run(49,512,n-1);
      }
      for (let b=0; b<=288; ++b) run(40,b);
      for (let n=0; n<=32; ++n) {
        run(40,512,-1,0,4096-n);
        assert.equal(jit.cpu.frame[STOP],7n);
        assert.equal(jit.cpu.frame[FAULT],second+4096n);
        assert.equal(jit.cpu.frame[PC],input.entry+4n);
        assert.equal(jit.cpu.frame[1],BigInt((n*73+21)&255));
        run(40,512,-1,4096-n,0);
        assert.equal(jit.cpu.frame[PC],input.entry);
      }
      run(55,512,-1,7,7,true);
    }
  }
});

test("cached address deltas follow aligned vectors across virtual wrap and physical aliases", () => {
  // MOVDQA from RCX to RDX. The source advances from the last page to
  // page zero. The destination's second page aliases the first source.
  const input=snippet("660f6f01 660f7f02 4883c110 4883c210 ffc8 75ec cc");
  const high=0xfffffffffffff000n, dst=0x70000000n;
  for(const soleThread of [true,false]) {
    const [ref,jit]=[0,1].map(tier=>paged(modules[1][1],input,{tier,soleThread,
      lock:1024n,lockMask:960n,versionedLocks:true,follow:"observed",deopt:true,warmup:2,trace:true}));
    const start=ref.cpu.frame.slice();
    for(const {space} of [ref,jit]) {
      space.map(high,65536n,1);
      space.map(0n,73728n,1);
      space.map(dst,81920n,3);
    }
    for(const [rights,offset] of [[3,0],[3,0],[1,0],[3,0],[3,1]]) {
      for(const {space,cpu,data} of [ref,jit]) {
        space.map(dst+4096n,65536n,rights);
        for(let i=0;i<20480;i++) data[65536+i]=(i*17+(i>>>11))&255;
        cpu.frame.set(start);
        cpu.frame[0]=16n;
        cpu.frame[1]=high+3968n+BigInt(offset);
        cpu.frame[2]=dst+3968n;
      }
      assert.equal(jit.run(1024n),ref.run(1024n));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
      assert.deepEqual(jit.data.slice(65536,86016),ref.data.slice(65536,86016));
      if(rights===1) {
        assert.equal(jit.stop(),8);
        assert.equal(jit.get(FAULT),dst+4096n);
      }
    }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("baseline string comparisons preserve both cursors, zeroes, mismatches and faults", () => {
  const mod=modules[1][1];
  for (const [width,hex] of [
    [1,"3a02 7510 4883c201 0fb601 4883c101 84c0 75ed cc cc"],
    [2,"663b02 7511 4883c202 0fb701 4883c102 6685c0 75eb cc cc"],
  ]) {
    const input=snippet(hex), second=input.dataBase+8192n;
    const compiler=new Compiler(mod);
    compiler.load(input.bytes,input.start);
    const raw=compiler.compile([input.start],2n,{paged:true,tier:1,deopt:true,shared:2});
    assert(Buffer.from(raw).includes(Buffer.from("fd51fd5345","hex")));
    for (const [lock,versionedLocks] of [[null,false],[1024n,false],[1024n,true]]) {
      const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,lock,versionedLocks,
        lockMask:lock?960n:0n,follow:"observed",warmup:2,deopt:true}));
      const start=ref.cpu.frame.slice();
      for (const {space} of [ref,jit]) space.map(second,65536n,3);
      function run(n,budget,diff=-1,first=7,other=9) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          cpu.frame[0]=0x8888000000000001n;
          cpu.frame[1]=input.dataBase+BigInt(first+width);
          cpu.frame[2]=second+BigInt(other);
          for(let i=0;i<65;i++) {
            // Some nonzero words have a zero low byte, some a zero high byte.
            const v=i===n?0:(i+1)<<(width===2 && i%2?8:0);
            for(let k=0;k<width;k++) {
              const offset=i*width+k, byte=(v>>>(8*k))&255;
              if(first+offset<4096) data[98304+first+offset]=byte;
              if(other+offset<4096) data[65536+other+offset]=byte^(i===diff?128:0);
            }
          }
        }
        const count=ref.run(BigInt(budget));
        assert.equal(jit.run(BigInt(budget)),count);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,[width,n,budget,diff,first,other].join("/"));
        if (lock) for(let i=1024;i<2048;i+=64) assert.equal(jit.data[i]&1,0);
      }
      run(60,512);
      for (let n=1;n<=40;n++) {
        run(n,512);
        run(48,512,n-1);
      }
      for (let b=0;b<=290;b++) run(42,b);
      for(let n=1;n<=34;n++) {
        run(60,512,-1,7,4096-n);
        assert.equal(jit.cpu.frame[STOP],7n);
        assert.equal(jit.cpu.frame[FAULT],second+4096n);
        run(60,512,-1,4096-n,9);
        assert.equal(jit.cpu.frame[STOP],7n);
        // The first left element was already in the accumulator on entry.
        assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n+BigInt(Math.max(0,width-n)));
      }
    }
  }
});

test("bounded SIMD searches honor needle, remaining count, index scale and short slices", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  // CMP [rax],cl / JE hit / ADD rax,1 / ADD rdx,-1 / JNE loop.
  // The indexed version tests [rbx+rax*2] and compares rdx with rax.
  function loop(cmp,step,stop) {
    const tail="4883c0"+step+stop;
    const next=tail.length/2+3;
    const back=256-cmp.length/2-2-tail.length/2-2;
    return [cmp,"74"+next.toString(16).padStart(2,"0"),tail,"75"+back.toString(16),"cc cc"].join(" ");
  }
  function widened(hex,tier=1) {
    const input=snippet(hex);
    compiler.load(input.bytes,input.start);
    const raw=compiler.compile([input.start],2n,{paged:true,tier,deopt:true,shared:2});
    return Buffer.from(raw).includes(Buffer.from("fd64","hex")); // i8x16.bitmask
  }
  const countdown="4883c2ff", stop="4839c2";
  const byte=loop("3808","01",countdown), word=loop("663908","02","4883ea01");
  const zero=loop("803800","01","48ffca"), index=loop("66833c4300","01",stop);
  for (const code of [
    byte.replace("3808","3800"), byte.replace("3808","3810"), byte.replace("3808","3820"),
    byte.replace("74","75"), byte.replace(countdown,"4883c0ff"), byte.replace(countdown,"4883c2fe"),
    word.replace("c002","c001"), zero.replace("3800","3801"),
    index.replace("3c43","3c03"), index.replace("3c43","3c40"), index.replace(stop,"4839c0"),
  ]) assert.equal(widened(code),false,code);
  for (const [hex,width,needle,indexed] of [
    [byte,1,0x82,false],[word,2,0xac01,false],[zero,1,0,false],[index,2,0,true],
  ]) {
    assert.ok(widened(hex),hex);
    const input=snippet(hex);
    for (const [tier,lock,versionedLocks] of [[1,null,false],[1,1024n,false],[1,1024n,true],[2,1024n,true]]) {
      const [ref,jit]=[0,tier].map(level=>paged(mod,input,{tier:level,lock,versionedLocks,
        lockMask:lock?960n:0n,follow:"observed",warmup:2,deopt:true}));
      const start=ref.cpu.frame.slice();
      function run(at,length=54,budget=400,offset=3,idx=5n) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          const addr=input.dataBase+BigInt(offset);
          cpu.frame[0]=indexed?idx:addr;
          cpu.frame[1]=0x130000000n+BigInt(needle);
          cpu.frame[2]=BigInt.asUintN(64,(indexed?idx:0n)+BigInt(length));
          cpu.frame[3]=BigInt.asUintN(64,addr-idx*BigInt(width));
          for (let i=0;i<70;i++) {
            const v=i===at?needle:needle && i%5===0?0:width===1?0x81:i%2?0x0100:0x00ff;
            for(let k=0;k<width && offset+i*width+k<4096;k++) {
              data[98304+offset+i*width+k]=v>>>(8*k);
            }
          }
        }
        const label=[hex,tier,lock,versionedLocks,at,length,budget,offset,idx].join("/");
        assert.equal(jit.run(BigInt(budget)),ref.run(BigInt(budget)),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
        if (lock) for(let i=1024;i<2048;i+=64) assert.equal(jit.data[i]&1,0,label);
      }
      run(44);
      for (let i=0;i<=55;i++) {
        run(i);
        run(34,i);
        if (indexed) run(i,46,400,3,0xfffffffffffffff0n);
      }
      for (let budget=0;budget<=190;budget++) run(33,46,budget);
      for (let n=1;n<=33;n++) {
        run(50,54,400,4096-n);
        assert.equal(jit.cpu.frame[STOP],7n);
        assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n);
        if (n>=width) run(50,Math.floor(n/width),400,4096-n);
      }
    }
  }
});

test("baseline SIMD searches preserve first/last matches, signed needles and every short slice", () => {
  const mod=modules[1][1];
  const first="0fbe10 39d1 7409 4883c001 84d2 75f1 cc cc";
  const last="440fbe01 4439c2 480f44c1 4883c101 4585c0 75ec cc";
  const wide="440fb701 664139d0 480f44c1 4883c102 664585c0 75ea cc";
  function widened(hex) {
    const input=snippet(hex), compiler=new Compiler(mod);
    compiler.load(input.bytes,input.start);
    const raw=compiler.compile([input.start],2n,{paged:true,tier:1,deopt:true,shared:2});
    return Buffer.from(raw).includes(Buffer.from("fd50fd64","hex")); // v128.or, i8x16.bitmask
  }
  for (const hex of [first.replace("7409","7509"),first.replace("39d1","39d0"),
    last.replace("480f44c1","480f44d1"),last.replace("480f44c1","400f44c1"),
    wide.replace("664585c0","404584c0"),wide.replace("c102","c101")]) {
    assert.equal(widened(hex),false,hex);
  }
  for (const [width,hex] of [[1,first],[1,last],[2,wide]]) {
    const input=snippet(hex), cursor=hex===first?0:1;
    assert(widened(hex),hex);
    for (const [lock,versionedLocks] of [[null,false],[1024n,false],[1024n,true]]) {
      const [ref,jit]=[0,1].map(tier=>paged(mod,input,{tier,lock,versionedLocks,
        lockMask:lock?960n:0n,follow:"observed",warmup:2,deopt:true}));
      const start=ref.cpu.frame.slice(), match=width===1?0x80:0xac01;
      function run(at,budget=512,needle=width===1?0xffffff80:match,offset=3) {
        for (const {cpu,data} of [ref,jit]) {
          cpu.frame.set(start);
          cpu.frame[0]=0x1234567800000000n;
          cpu.frame[cursor]=input.dataBase+BigInt(offset);
          cpu.frame[cursor+1]=BigInt(needle);
          for(let i=0;i<65;i++) {
            const value=i===48?0:i===at||i===at+11?match:width===1?0x81:i%2?0x0100:0x00ff;
            for(let k=0;k<width && offset+i*width+k<4096;k++) {
              data[98304+offset+i*width+k]=value>>>(8*k);
            }
          }
        }
        const count=ref.run(BigInt(budget));
        assert.equal(jit.run(BigInt(budget)),count);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,[hex,at,budget,needle,offset].join("/"));
        if (lock) for(let i=1024;i<2048;i+=64) assert.equal(jit.data[i]&1,0);
      }
      run(36);
      for (let i=0;i<=50;i++) {
        run(i);
        run(i,512,0);
        run(i,512,match);
      }
      for (let budget=0;budget<=300;budget++) run(33,budget);
      for (let n=1;n<=33;n++) {
        run(45,512,match,4096-n);
        assert.equal(jit.cpu.frame[STOP],7n);
        assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n);
      }
    }
  }
});

test("SIMD scans preserve scalar flags, budgets, terminators and the first inaccessible byte", () => {
  for (const [width, hex, indexed] of [
    [1,"807c010100 488d4001 75f5",true],
    [1,"803900 488d4901 75f7"],
    [2,"66833900 488d4902 75f6"],
    [4,"833900 488d4904 75f7"],
    [8,"48833900 488d4908 75f6"],
  ]) for (const [level,lock,versionedLocks] of [[2,null,false],[2,1024n,false],
    [1,null,false],[1,1024n,false],[1,1024n,true]]) {
    const input = snippet(hex + " cc");
    const [ref, jit] = [0, level].map(tier => paged(modules[1][1], input,
      {tier, lock, versionedLocks, ...(level===1?{warmup:2,follow:"observed",deopt:true}:{})}));
    const physical = n => (n < 4096 ? 98304 : 65536 - 4096) + n;
    const start = ref.cpu.frame.slice();
    function run(offset, end, budget) {
      for (const {cpu, data} of [ref, jit]) {
        data.fill(0x7f,98304,98304+4096);
        data.fill(0x7f,65536,65536+4096);
        if (end !== undefined) {
          for (let i=0; i<width; i++) data[physical(offset+end*width+i)] = 0;
        }
        cpu.frame.set(start);
        cpu.frame[1] = input.dataBase + BigInt(offset) - (indexed ? 1n : 0n);
      }
      const count = ref.run(BigInt(budget));
      assert.equal(jit.run(BigInt(budget)), count);
      assert.deepEqual(jit.cpu.frame, ref.cpu.frame, [width,offset,end,budget].join("/"));
      if (lock) assert.equal(new DataView(jit.data.buffer).getUint32(Number(lock),true)&(versionedLocks?1:-1),0);
    }
    for (let n=0; n<=33; n++) run(3,n,150);
    for (let budget=0; budget<=104; budget++) run(5,33,budget);
    run(4096-45, undefined, 200);
    assert.equal(jit.cpu.frame[STOP], 7n);
    assert.equal(jit.cpu.frame[FAULT], input.dataBase+4096n);
    run(4096-32,32/width-1,200);
    for (const {space} of [ref, jit]) space.map(input.dataBase+4096n,65536n,3);
    for (let at=0; at<16; at++) run(4096-32-at,54,200);
  }
});

function libraryFixture(longMode=true) {
  const file=Buffer.alloc(0x4200);
  const nt=64, opt=nt+24, size=longMode?240:224, sec=opt+size;
  const directory=opt+(longMode?112:96);
  const raw=rva=>512+rva-4096;
  for (const [at,n] of [[0,0x5a4d],[nt+4,longMode?0x8664:0x14c],[nt+6,1],
    [nt+20,size],[opt,longMode?0x20b:0x10b]]) file.writeUInt16LE(n,at);
  for (const [at,n] of [[60,nt],[nt,0x4550],[opt+16,4096],[opt+56,20480],[directory,0x4800],
    [directory+4,0x60],[sec+8,16384],[sec+12,4096],[sec+16,16384],[sec+20,512],[sec+36,0x60000020],
    [raw(0x4800)+16,1],[raw(0x4800)+20,2],[raw(0x4800)+28,0x4840],[raw(0x4840),0x1050],
    [raw(0x4844),0x4850]]) file.writeUInt32LE(n,at);
  file.fill(0xcc,512,raw(0x4800));
  if (longMode) {
    file.writeUInt32LE(0x4900,directory+24);
    file.writeUInt32LE(12,directory+28);
    file.writeUInt32LE(0x4010,raw(0x4900));
    file.writeUInt32LE(0x4016,raw(0x4904));
  }
  // Entry and two private direct targets. The final target in the
  // first page is only reachable after processing the third page.
  for (const [from,to] of [[4096,8192],[8192,12288],[12288,0x1100]]) {
    file[raw(from)]=0xe9;
    file.writeInt32LE(to-from-5,raw(from)+1);
  }
  file.set([0xb8,42,0,0,0,0xcc],raw(0x1100));
  return file;
}

test("DLL analysis follows cross-page cycles, exports, unwind roots and valid profile sites in both modes", () => {
  const compiler=new Compiler(modules[1][1]);
  for (const longMode of [true,false]) {
    const file=libraryFixture(longMode);
    const name="fixture.dll";
    const result=analyzePulmuImage(compiler,{name,file});
    assert.equal(result.longMode,longMode);
    assert.equal(result.stats.exports,1);
    assert.equal(result.stats.unwind,+longMode);
    assert.equal(result.stats.seeds,2+Number(longMode));
    assert.equal(result.stats.discovered,3);
    assert.deepEqual(result.pages[0].entries,[0,80,256]);
    assert.equal(result.pages[0].bytes.length,4110);
    if (longMode) {
      const key=result.functions.find(fn=>fn.rva===0x4010).functionKey;
      const profile={regions:new Map([[key,[{offset:2,retired:17},{offset:7,retired:21}]]])};
      const trained=analyzePulmuImage(compiler,{name,file},profile);
      assert.deepEqual(trained.pages.at(-1).entries,[18,16]);
      assert(trained.pages.at(-1).preferred);
      assert.equal(trained.pages.at(-1).bytes.length,4096);
    }
  }
});

test("application block counts preserve branch ratios and reject ambiguous or malformed observations", () => {
  const samples=[
    [[8,2,50000,40000],[0,7,8,-1],[20,2,512,-1],[32,4,3,0],[16,1,9,0]],
    [[0,7,7,-1],[8,2,50000,10000],[20,3,7,-1],[32,4,1,-1],[20,2,1,-1]],
    [[-1,2,3,-1],[4096,1,3,1],[1,0,2,1],[2,256,1,0],[3,1,0,-1],[5,2,4,5],[6,2,1,-2],
     [7,2,2**32,0],[11,2,7.1,0],[],{},null],
    Array(129).fill([9,1,8,7]),null,
  ];
  const decode=word=>[Number(word&4095n),Number(word>>26n&255n),Number(word>>12n&16383n),
    Number(word>>35n&16383n),Number(word>>49n)];
  assert.deepEqual(Array.from(pulmuBlockWeights(samples),decode),
    [[8,2,16383,8192,16383],[0,7,15,0,0],[16,1,9,0,9]]);
  assert.equal(pulmuBlockWeights(samples.slice(2)),undefined);
  const many=Array.from({length:129},(_,i)=>[[i,2,i+1,-1]]);
  const ranked=pulmuBlockWeights(many);
  assert.equal(ranked.length,128);
  assert.equal(ranked[0]&4095n,128n);
  assert.equal(ranked[127]&4095n,1n);
});

test("application block counts select a Tier 3 hot path while preserving both exits", () => {
  const mod=modules[1][1],compiler=new Compiler(mod);
  const input=snippet("4585c0 7504 ffc0 eb02 ffc8 ffc9 75f1 cc");
  const locks={lock:1024n,versionedLocks:true};
  const ref=paged(mod,input,{...locks,tier:0,reference:true});
  const initial=ref.cpu.frame.slice(), layouts=[];
  for (const taken of [0,64]) {
    const weights=pulmuBlockWeights([[[0,2,64,taken]]]);
    compiler.load(input.bytes,0x10000000n,true);
    const end=compiler.measureNext();
    const wasm=compiler.compile([0x10000000n],2n,{tier:3,shared:2,paged:true,relocate:true,
      deopt:true,hints:new Set([0,5,9,11]),weights});
    const metrics=end(performance.now());
    assert.equal(metrics.weightedBlocks,1);
    assert.equal(metrics.preferredPaths,1);
    layouts.push(wasm);
    const artifact={module:new WebAssembly.Module(wasm),tier:3,starts:[0],deopt:true};
    const pages={observe(_code,_mode,_limit,receive) {
      receive(artifact);
      return {close(){},publish(){}};
    }};
    const jit=paged(mod,input,{...locks,tier:1,warmup:4,trace:true,deopt:true,pages});
    for (const arm of [0n,1n]) for (const budget of [1n,2n,3n,4n,5n,6n,111n,1024n]) {
      for (const {cpu} of [ref,jit]) {
        cpu.frame.set(initial);
        cpu.frame[1]=64n;
        cpu.frame[8]=arm;
      }
      assert.equal(jit.run(budget),ref.run(budget));
      assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    }
    assert(jit.cpu.counters().precompiledRetired>0n);
  }
  assert.notDeepEqual(layouts[0],layouts[1]);
});

test("application profiles rank actual executable sites across threads, images and modes", () => {
  const file=libraryFixture(), images=[{name:"app.dll",file},{name:"other.exe",file:libraryFixture(false)}];
  const entry=(rva,calls,retired,image="APP.DLL")=>({image,rva,calls:String(calls),retired:String(retired)});
  const traces=[{entries:[
    entry(0x1000,0,0),entry(0x1100,8,200),entry(0x1050,3,21),entry(0x2000,1,2),
    entry(0x4010,4,45,"other.exe"),entry(0x4020,1,1,"other.exe"),
    entry(0,5000,10000),entry(0x5000,900,4000),entry(-1,4,3),entry(0x1000,-2,1000),
    {...entry(0x3000,1000,5000),cache:"host"},entry(0x2000,10,100,"ignored.exe"),
  ]},{entries:[entry(0x1050,10,1000,"dir/app.dll")]}];
  const [first,second]=profilePulmuImages(images,traces,{pages:2,roots:1,primary:1});
  assert.deepEqual(first.stats,{calls:22,retired:1223,pages:2,selectedCalls:13,selectedRetired:1021,selectedPages:1});
  assert.equal(first.pages[0].bytes.length,4110);
  assert.deepEqual(first.pages[0].entries,[80]);
  assert.equal(first.pages[0].preferred,true);
  assert.equal(second.pages[0].bytes.length,4096);
  assert.equal(second.pages[0].longMode,false);
  assert.equal(second.pages[0].preferred,false);
  assert.deepEqual(second.pages[0].entries,[16]);
  assert.throws(()=>profilePulmuImages([...images,{name:"APP.dll",file}],traces),/Duplicate/);
  assert.throws(()=>profilePulmuImages(images,traces,{pages:0}),/limit/);
});

test("application AOT reuses verified bodies, invalidates individual pages and shifts supplemental packs", async t => {
  const dst=mkdtempSync(join(tmpdir(),"pulmu-app-"));
  t.after(()=>rmSync(dst,{recursive:true,force:true}));
  const module=modules[1][1], file=libraryFixture();
  file.set(Buffer.from("8b038b4b04894308ffc975f4cc","hex"),512+256);
  const entries=[0x1100,0x2000,0x3000].map(rva=>({image:"app.dll",rva,calls:20,retired:900}));
  const cache=createPulmuBuildCache(dst,Buffer.of(1),"compact","test");
  function build(cache) {
    const application=profilePulmuImages([{name:"app.dll",file}],[{entries}],{primary:0});
    return packagePulmuCpu(dst,{module,work:dst,profile:{},application,maximum:2n,passes:"compact",cache});
  }
  const original=build(cache);
  assert.equal(original.totals.verified,original.totals.blocks);
  assert.equal(original.totals.reused,0);
  assert.equal(original.totals.unique,3);
  const reused=build(cache);
  assert.equal(reused.totals.reused,3);
  assert.deepEqual(reused.manifest,original.manifest);
  entries[0].blockCounts=[[256,5,4096,4095]];
  entries[0].tier="tier2";
  assert.equal(build(cache).totals.reused,3);
  entries[0].tier="tier1";
  const trained=build(cache);
  assert.equal(trained.totals.observed,1);
  assert.equal(trained.totals.conditional,1);
  assert.equal(trained.totals.reused,2);
  assert.equal(build(cache).totals.reused,3);
  entries[0].blockCounts[0][3]=1;
  assert.equal(build(cache).totals.reused,2);
  delete entries[0].blockCounts;
  file[512+4096+50]^=1;
  assert.equal(build(cache).totals.reused,2);
  const other=createPulmuBuildCache(dst,Buffer.of(2),"compact","test");
  const changed=build(other);
  assert.equal(changed.totals.reused,0);
  const key=other.key(file,"test",[0],[0]);
  writeFileSync(join(dst,key+".wasm.bin"),Buffer.of(1,2,3));
  assert.equal(other.read(key),undefined);
  const manifest=appendPulmuManifest({files:[{name:"unrelated"}],images:{},pages:{}},changed.manifest);
  assert.equal(manifest.files[1].extra,2);
  assert.equal(changed.manifest.files[0].extra,1);
  assert.equal(manifest.images.application[0][2],1);
  const packs=createPulmuPacks(manifest,async name=>new Response(readFileSync(join(dst,name))));
  const aot=createPulmuAot(manifest,packs);
  const bytes=file.subarray(512,512+4110);
  const result=await aot.find({bytes,...pulmuPageKey(bytes,true,2n,2)});
  assert.equal(result.tier,3);
  assert(result.starts.includes(0x100));
  assert.throws(()=>appendPulmuManifest(manifest,changed.manifest),/Duplicate/);
});

test("DLL AOT packs install lazily, deduplicate relocated images, and reject stale pages", {timeout:30000}, async t => {
  const dst = mkdtempSync(join(tmpdir(),"pulmu-pages-"));
  t.after(()=>rmSync(dst,{recursive:true,force:true}));
  const module=modules[1][1];
  const file=libraryFixture(), i386=libraryFixture(false);
  const {manifest,totals}=packagePulmuCpu(dst,{module,work:dst,maximum:2n,profile:{},images:[
    {name:"ucrtbase.dll",file},{name:"same.dll",file},{name:"i386-comctl32.dll",file:i386},
  ]});
  assert.equal(totals.entries,totals.covered);
  assert.equal(totals.verified,totals.blocks);
  assert(totals.unique<totals.pages);
  assert.equal(Object.keys(manifest.pages).length,2);
  const reads=[];
  const fetch=async name=>{
    reads.push(name);
    return new Response(readFileSync(join(dst,name)));
  };
  const packs=createPulmuPacks(manifest,fetch);
  const aot=createPulmuAot(manifest,packs);
  assert.deepEqual(reads,[]);
  const code=file.subarray(512,512+4110);
  const page={bytes:code,...pulmuPageKey(code,true,2n,2)};
  for (const key of [pulmuPageKey(code,true,3n,2).key,pulmuPageKey(code,true,2n,false).key,
    pulmuPageKey(code,true,2n,true).key])
    assert.equal(await aot.find({...page,key}),undefined);
  assert.deepEqual(reads,[]);
  const changed=Uint8Array.from(code);
  changed[4109]^=1;
  assert.equal(await aot.find({...page,bytes:changed}),undefined,"a routing collision cannot authorize code");
  const broken=createPulmuAot(manifest,createPulmuPacks(manifest,async name=>{
    const bytes=readFileSync(join(dst,name));
    bytes[bytes.length-1]^=1;
    return new Response(bytes);
  }));
  assert.equal(await broken.find(page),undefined);
  for (const [longMode,delta,mutate] of [[true,0n,false],[true,0x20000n,false],
    [false,0n,false],[true,0n,true]]) {
    const ready=Promise.withResolvers();
    const registry=createPulmuPageRegistry({aot,notify(client,message) {
      client.receive(structuredClone(message));
      ready.resolve();
    }});
    const pages=createPulmuPageClient(registry.index,msg=>registry.handle(pages,structuredClone(msg)));
    const input=snippet("90");
    input.start=(longMode?input.start:0x401000n)+delta;
    input.entry=input.start+256n;
    input.bytes=(longMode?file:i386).subarray(512,512+8192);
    const {cpu,space}=paged(module,input,{longMode,tier:1,lock:1024n,versionedLocks:true,warmup:96,trace:true,pages});
    assert.equal(cpu.run(2n),2n);
    assert.equal(cpu.frame[0],42n);
    if (mutate) {
      space.map(0x5000n,4096n,3);
      space.write(0x5101n,Uint8Array.of(9));
    }
    await ready.promise;
    cpu.frame[PC]=input.entry;
    assert.equal(cpu.run(2n),2n);
    assert.equal(cpu.frame[0],mutate?9n:42n);
    assert.equal(cpu.counters().precompiledRetired,mutate?0n:2n);
    cpu.invalidate();
    registry.close(pages);
  }
  assert.equal(new Set(reads).size,reads.length);
});

test("build-time discovery reports direct cross-page targets and exact split continuations", () => {
  for (const [, mod] of modules) {
    const compiler = new Compiler(mod);
    const base = 0x4000n, code = new Uint8Array(4110).fill(0xcc);
    // CALL +0x1000, then a fallthrough INT3 in this page.
    code.set([0xe8,0xfb,0x0f,0,0]);
    code.set([0x48,0x83,0xc0,1],4094);
    compiler.load(code,base);
    assert.deepEqual(compiler.discover([base,base+4094n]),{
      starts:[base,base+4094n,base+5n],successors:[base+4096n,base+4098n],
    });
    assert.deepEqual(compiler.discover([base,base+4094n],[base]),
      {starts:[base+4094n],successors:[base+4098n]});
    assert.deepEqual(compiler.discover([base+4096n]),{starts:[],successors:[]});
  }
});

test("a profiled baseline follows repeated edges and returns to cold code exactly", () => {
  const input = snippet("48ffc1 75fb 48ffc3 ebfe");
  const installs = [];
  const {cpu} = paged(modules[1][1],input,{
    tier:1, warmup:3, follow:"observed", onInstall: ({starts}) => installs.push(starts),
  });
  cpu.frame[1] = -10n;
  assert.equal(cpu.run(21n),21n);
  assert.equal(cpu.frame[PC],input.entry+8n);
  assert.equal(cpu.frame[3],1n);
  assert.deepEqual(installs,[[0]]);
  assert.equal(cpu.run(32n),32n);
  assert.deepEqual(installs,[[0],[8]]);
  assert.equal(cpu.frame[3],1n);
  const seen=[];
  const hot=paged(modules[1][1],snippet("48ffc1 eb00 48ffc3 ebf6"),{
    tier:1, warmup:3, follow:"observed", onInstall:({starts})=>seen.push(starts),
  });
  assert.equal(hot.run(64n),64n);
  assert.deepEqual(seen,[[0,5]]);
  assert.equal(hot.get(1),16n);
  assert.equal(hot.get(3),16n);
});

test("a warmed indirect call can target its own continuation after block layout", () => {
  // CALL RBX, increment ECX and conditionally EDX, repeat. The
  // original callee increments EAX and returns to the INC ECX.
  const input=snippet("ffd3 ffc1 f6c101 7402 ffc2 ebf3 ffc0 c3");
  const {cpu,data}=paged(modules[1][1],input,{
    tier:1,warmup:4,follow:"observed",trace:true,deopt:true,lock:1024n,versionedLocks:true,
  });
  cpu.frame[3]=input.start+13n;
  assert.equal(cpu.run(600n),600n);
  assert.equal(cpu.frame[PC],input.start);
  assert.equal(cpu.frame[0],80n);
  assert.equal(cpu.frame[1],80n);
  assert.equal(cpu.frame[2],40n);
  assert.equal(cpu.frame[4],input.sp);
  cpu.frame[3]=input.start+2n;
  const calls=cpu.counters().calls;
  assert.equal(cpu.run(6n),6n);
  assert.equal(cpu.counters().calls,calls+1n);
  assert.equal(cpu.frame[PC],input.start);
  assert.equal(cpu.frame[0],80n);
  assert.equal(cpu.frame[1],81n);
  assert.equal(cpu.frame[2],41n);
  assert.equal(cpu.frame[4],input.sp-8n);
  assert.equal(new DataView(data.buffer,98304+0xff0).getBigUint64(0,true),input.start+2n);
});

test("observed indirect calls and returns stay local but always use the live target", () => {
  // CALL RBX -> INC EAX, RET. The continuation jumps to CALL.
  const input=snippet("ffd3 ebfc ffc0 c3 ffc1 c3 cc");
  const installs=[];
  const {cpu,data}=paged(modules[1][1],input,{
    tier:1,warmup:4,follow:"observed",trace:true,deopt:true,lock:1024n,
    onInstall:({starts})=>installs.push(starts),
  });
  const pc=input.start;
  cpu.frame[3]=pc+4n;
  assert.equal(cpu.run(1024n),1024n);
  assert.equal(cpu.frame[0],256n);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.frame[PC],pc);
  assert.deepEqual(installs.map(a=>a.toSorted((x,y)=>x-y)),[[0,2,4]]);
  assert.equal(cpu.counters().calls,1n);
  cpu.frame[3]=pc+7n;
  assert.equal(cpu.run(4n),4n);
  assert.equal(cpu.frame[0],256n);
  assert.equal(cpu.frame[1],1n);
  cpu.frame[3]=pc+4n;
  assert.equal(cpu.run(1n),1n);
  assert.equal(cpu.frame[4],input.sp-8n);
  const stack=new DataView(data.buffer,98304+0xff0);
  assert.equal(stack.getBigUint64(0,true),pc+2n);
  stack.setBigUint64(0,pc+10n,true);
  assert.equal(cpu.run(32n),3n);
  assert.equal(cpu.frame[4],input.sp);
  assert.equal(cpu.frame[PC],pc+11n);
  assert.equal(cpu.frame[STOP],11n);
});

test("predicted returns follow the actual guest stack through nested calls, faults and sliced execution", () => {
  const mod=modules[1][1];
  for(const longMode of [true,false]) for(const code of [
    "e801000000 cc e801000000 c3 83c02a c3",
    "e804000000 83c001 cc 83042403 c3",
    "e801000000 cc 85c9 7401 c3 c20400",
    "e806000000 e801000000 cc 83c001 c3",
  ]) {
    const input=snippet(code);
    if(!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x300000n;
      input.sp=input.dataBase+4088n;
    }
    const opts={longMode,lock:1024n};
    const ref=paged(mod,input,{...opts,tier:0});
    const jit=paged(mod,input,{...opts,tier:3,warmup:1,deopt:true,trace:true});
    const initial=jit.cpu.frame.slice();
    for(const sp of [input.sp,input.dataBase+8n,input.dataBase+1n]) {
      for(let n=12n;n>0n;--n) {
        for (const vm of [ref,jit]) {
          vm.cpu.frame.set(initial);
          vm.cpu.frame[1]=n&1n;
          vm.cpu.frame[4]=sp;
          vm.data.fill(0,98304,102400);
        }
        const tag=[longMode,code,sp,n].join(" ");
        assert.equal(jit.run(n),ref.run(n),tag);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,tag);
        assert.deepEqual(jit.data.subarray(98304,102400),ref.data.subarray(98304,102400),tag);
      }
    }
    assert(jit.cpu.counters().precompiledRetired>0n);
  }
});

test("direct self edges retain precise yields, forward branches and indirect back edges", () => {
  const input = snippet("48ffc1 75fb 48ffc3 ffe0");
  for (const tier of [1, 2]) {
    const compiles = [];
    const { cpu } = paged(modules[1][1], input, {tier, onCompile: info => compiles.push(info)});
    const f = cpu.frame;
    f[0] = input.entry;
    f[1] = -101n;
    assert.equal(cpu.run(201n), 201n);
    assert.equal(f[PC], input.entry + 3n);
    assert.equal(f[1], 0n);
    assert.equal(f[3], 0n);
    f[PC] = input.entry;
    f[1] = -31n;
    assert.equal(cpu.run(65n), 65n);
    assert.equal(f[PC], input.entry + 3n);
    assert.equal(f[1], 1n);
    assert.equal(f[3], 1n);
    assert.equal(compiles.length, 1);
    assert.equal(compiles[0].entries, 2);
    const forever = paged(modules[1][1], snippet("ebfe"), {tier});
    assert.equal(forever.run(12345n), 12345n);
    assert.equal(forever.cpu.frame[PC], input.entry);
    assert.equal(forever.stop(), 0);
  }
});

test("linked dispatch preserves interior entries, back edges, indirect exits and exact budgets", () => {
  // Forward jumps place labels on both sides of the one-byte LEB128 limit.
  const count = 160;
  const input = snippet("eb00".repeat(count) + "ffe0");
  for (const tier of [1, 2]) {
    const compiles = [];
    const { cpu } = paged(modules[1][1], input, {tier, onCompile: info => compiles.push(info)});
    cpu.frame[0] = input.entry;
    assert.equal(cpu.run(BigInt(count + 2)), BigInt(count + 2));
    assert.equal(cpu.frame[PC], input.entry + 2n);
    assert.equal(compiles.length, 1);
    assert.equal(compiles[0].entries, count + 1);
    for (const entry of [0n, 1n, 61n, 127n, 128n, 159n, 160n]) {
      cpu.frame[PC] = input.entry + 2n * entry;
      assert.equal(cpu.run(1000n), 1000n);
      assert.equal(cpu.frame[PC], input.entry + 2n * ((entry + 1000n) % 161n));
      assert.equal(cpu.frame[STOP], 0n);
      assert.equal(compiles.length, 1);
    }
    cpu.frame[0] = 0x1234n;
    cpu.frame[PC] = input.entry + 320n;
    assert.equal(cpu.run(25n), 1n);
    assert.equal(cpu.frame[PC], 0x1234n);
    assert.equal(cpu.frame[STOP], 10n);
  }
});

test("XGETBV reads enabled frame components and rejects unimplemented register numbers precisely", () => {
  const input = snippet("0f01d0");
  for (const mod of modules.map(pair => pair[1])) {
    for (const vm of [initialize(mod,input), translated(mod,input), translated(mod,input,{tier:2})]) {
      vm.put(0, 123n);
      vm.put(1, 1n);
      vm.put(2, 456n);
      assert.equal(vm.run(1n), 0n);
      assert.equal(vm.stop(), 18);
      assert.equal(vm.get(0), 123n);
      assert.equal(vm.get(2), 456n);
      assert.equal(vm.get(PC), input.entry);
      vm.put(1, 1n << 32n);
      assert.equal(vm.run(1n), 1n);
      assert.equal(vm.get(0), 7n);
      assert.equal(vm.get(2), 0n);
    }
  }
});

test("FPATAN respects signed quadrants, extended range and the pop of ST(0)", () => {
  const cases = [[5, 12], [7, 17], [1, -1], [-1, -1], [-17, 7], [0, -0], [-0, -0],
    [0, 0], [-0, 0], [1, 0], [1, Infinity], [-Infinity, Infinity], [Infinity, -Infinity],
    [2 ** -700, 2 ** 240], [2 ** 900, -Number.MIN_VALUE], [NaN, 1]];
  const mod = modules[1][1];
  for (const [y, x] of cases) {
    const input = snippet("dbe3 dd03 dd4308 d9f3 dd5b10");
    const data = Buffer.from(input.data.buffer, input.data.byteOffset, input.data.byteLength);
    data.writeDoubleLE(y, 0);
    data.writeDoubleLE(x, 8);
    const expected = Math.atan2(y, x);
    for (const vm of [initialize(mod,input), translated(mod,input),translated(mod,input,{tier:2})]) {
      vm.put(3, input.dataBase);
      assert.equal(vm.run(4n),4n);
      assert.equal(vm.get(60) & 0x3800n, 0x3800n);
      assert.equal(vm.run(1n),1n);
      assert.equal(vm.get(61),65535n);
      const out = Buffer.from(Array.from({length:8},(_,i) => vm.getData(i+16))).readDoubleLE();
      assert(Object.is(out, expected) || (expected !== 0 && Math.abs(out-expected) <= Math.abs(expected)*Number.EPSILON),
        "atan2(" + y + "," + x + ")=" + out + ", expected " + expected);
    }
  }
});

test("paged translations survive unrelated mappings and revalidate the whole fetch window", () => {
  const input = snippet("90");
  const compiles = [];
  const { cpu, space, data } = paged(modules[1][1],input,{tier:2,onCompile: info => compiles.push(info)});
  const next = input.start + 4096n, pc = next - 2n;
  data.set([0x48, 0x83], 8190);
  data.set([0xc0, 42, 0x0f, 0x0b], 16384);
  space.map(next, 16384n, 5);
  const execute = (result, count) => {
    cpu.frame[0]=0n;
    cpu.frame[PC]=pc;
    assert.equal(cpu.run(1n),1n);
    assert.equal(cpu.frame[0],result);
    assert.equal(compiles.length,count);
  };
  execute(42n,1);
  space.map(0x5000n, 28672n, 3);
  execute(42n,1);
  space.map(0x6000n, 16384n, 3);
  space.write(0x6001n, Uint8Array.of(17));
  execute(17n,2);
  space.map(next, 16384n, 1);
  cpu.frame[PC]=pc;
  assert.equal(cpu.run(1n),0n);
  assert.equal(cpu.frame[STOP],10n);
  assert.equal(cpu.frame[FAULT],next);
  space.map(next, 16384n, 5);
  execute(17n,3);
  cpu.invalidate();
  execute(17n,4);
});

test("a revalidated code window checks every word and both ends of a discontiguous tail", () => {
  for (const offset of [4096,4097]) {
    const memory = new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
    const data = new Uint8Array(memory.buffer);
    const base = 0x170001000n;
    let epoch = 0n, compiles = 0;
    const space = {memory, epoch:()=>epoch, page:pc=>{
      const page = pc & ~4095n;
      return page === base ? BigInt(offset) : page === base+4096n ? 16384n : -1n;
    }};
    const cpu = new PagedCpu(modules[1][1],{space,maximum:2n,tier:1,onCompile:()=>++compiles});
    // CD 03, unlike the single byte CC, goes through the compiler.
    data.set([0xcd,3],offset+4090);
    const check = expected => {
      ++epoch;
      cpu.frame[PC] = base+4090n;
      assert.equal(cpu.run(2n),1n);
      assert.equal(cpu.frame[PC],base+4092n);
      assert.equal(cpu.frame[STOP],13n);
      assert.equal(compiles,expected);
    };
    check(1);
    check(1);
    let expected = 1;
    for (const position of [offset,offset+3,offset+2049,offset+4095,16384,16397]) {
      data[position] ^= 0x80;
      check(++expected);
      check(expected);
    }
    data[16398] = 7;
    check(expected);
  }
});

test("mixed integer, vector and x87 entries restore full state on partial runs and faults", () => {
  const mod=modules[1][1], optimize=createPulmuOptimizer(mod);
  const entries=Array.from({length:12},(_,i)=>48*i);
  for (const longMode of [true,false]) for (const tier of ["tier1","tier2"]) for (const vector of [false,true]) {
    const input=snippet("cc");
    if (!longMode) {
      input.start=input.entry=0x50001000n;
      input.dataBase=0x300000n;
      input.sp=input.dataBase+4088n;
    }
    const {start,entry,dataBase}=input;
    const code=input.bytes=Buffer.alloc(4096,0xcc);
    for (const pc of entries) code.write("8d4001ffe7",pc,"hex");
    // Two FP labels with an integer label between them. A fault after
    // the first update must expose that update even on a short slice.
    const moves=reg=>Array.from({length:6},(_,i)=>"660f6f"+(0xc0+8*i+reg).toString(16)).join("");
    const jump=48+code.write((vector?moves(7):"d9e8")+"8b16",48,"hex");
    code.set([0xeb,96-jump-2],jump);
    code.write("ffc1eb2c",96,"hex");
    code.write((vector?moves(6):"d9ee")+"ffe3",144,"hex");
    const result=optimize({tier,bytes:code,entries,hints:Uint32Array.from(entries),
      longMode,measure:true,maximum:2n,shared:2});
    const pages={observe(_code,_mode,_max,offer) {offer(result);return {close(){},publish(){}};}};
    const setup={longMode,lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...setup,tier:0,reference:true});
    const jit=paged(mod,input,{...setup,tier:1,warmup:4,trace:true,deopt:true,pages});
    const initial=ref.cpu.frame.slice();
    for (const pc of [0,48,96,144,240]) for (const via of [48,640]) {
      for (const fault of [false,true]) for (const n of [0n,1n,2n,3n,5n,7n,8n,9n,15n,21n,25n]) {
        const f=jit.cpu.frame;
        f.set(initial);
        f[PC]=entry+BigInt(pc);
        f[7]=start+BigInt(via);
        f[3]=start+240n;
        f[6]=fault?0n:dataBase;
        f[59]=0x37fn;
        f[60]=0x1800n;
        f[61]=0xffffn;
        for (let i=26;i<42;++i) f[i]=BigInt(i)*0x100000003n+n;
        for (let i=72;i<88;i+=2) f[i]=BigInt(i)*0x200000002n+n;
        ref.cpu.frame.set(f);
        const label=[longMode,tier,vector,pc,via,fault,n].join("/");
        assert.equal(jit.run(n),ref.run(n),label);
        assert.deepEqual(jit.cpu.frame,ref.cpu.frame,label);
      }
    }
    assert(jit.cpu.counters().retired>0n);
  }
});

test("masked x87 groups preserve physical slots, precise waits, faults and budget exits", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  for (const longMode of [true,false]) for (const tier of [1,2,3]) {
    // fld dword [ebx], fld1, faddp, fxch, fabs, fxch, fstp, fwait
    const input=snippet("d903 d9e8 dec1 d9c9 d9e1 d9c9 dd5b10 9b cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    input.data.writeUInt32LE(0xbf900000);
    const report=compiler.measureNext();
    compiler.load(input.bytes,input.start,longMode);
    const wasm=compiler.compile([input.entry],2n,{tier,paged:true,relocate:true,
      deopt:true,shared:2,hints:Uint32Array.of(0)});
    const artifact={tier,module:new WebAssembly.Module(wasm),deopt:true,
      starts:[0],metrics:report(performance.now())};
    const pages={observe(code,mode,maximum,offer) {
      offer(artifact);
      return {publish(){},close(){}};
    }};
    const config={longMode,versionedLocks:true,lock:1024n};
    const ref=paged(mod,input,{...config,tier:0,reference:true});
    const jit=paged(mod,input,{...config,tier:1,warmup:1,follow:"observed",deopt:true,trace:true,pages});
    assert.equal(artifact.metrics.x87Groups,1);
    assert.equal(artifact.metrics.x87Steps,7);
    assert(artifact.metrics.wasmLocals>0);
    for (const [cw,sw,offset] of [
      [0x7f,0x2820,0],[0x37f,0x2800,0],[0x27f,0x3800,0],[0xc7f,0x4085,0],
      [0x37b,0x8084,0],[0x37f,0x2800,4094],[0x37f,0,4080],[0x37e,0,0],
    ]) for (let budget=9n;budget>0n;--budget) {
      const f=ref.cpu.frame;
      f[PC]=input.entry;
      f[3]=input.dataBase+BigInt(offset);
      f[59]=BigInt(cw);
      f[60]=BigInt(sw);
      f[61]=0xa3cen;
      for(let i=0;i<8;i++) {
        f[72+2*i]=cw===0x7f ? 0x8890120000000000n : 0x8890123456789000n+BigInt(7-i);
        f[73+2*i]=BigInt(0x3ffd+i);
      }
      jit.cpu.frame.set(f);
      const at=[longMode,tier,cw,sw,offset,budget].join("/");
      assert.equal(jit.run(budget),ref.run(budget),at);
      assert.deepEqual(jit.cpu.frame,f,at);
      assert.deepEqual(jit.data.slice(98304),ref.data.slice(98304),at);
    }
    const stats=jit.cpu.counters();
    assert([stats.retired,stats.tier2Retired,stats.precompiledRetired][tier-1]>0n);
  }
});

test("replay of an x87 expression commits each load up to a failed read or final store", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  for (const longMode of [false, true]) for (const tier of [1, 2, 3]) {
    // inc eax (as FF /0), fild [bx], fmul st1, fadd [si], fstp [di],
    // fwait, fxsave [bx+256], fnstenv [bx+1024], int3.
    const input = snippet("ffc0 db03 d8c9 d806 d91f 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start = input.entry = 0x401000n;
      input.dataBase = 0x700000n;
      input.sp = input.dataBase + 4088n;
    }
    const base = input.dataBase;
    input.data.writeInt32LE(-57);
    input.data.writeFloatLE(0.7346192002296448, 4);
    const report = compiler.measureNext();
    compiler.load(input.bytes, input.start, longMode);
    const wasm = compiler.compile([input.entry], 2n, {tier, paged:true, relocate:true,
      deopt:true, shared:2, hints:Uint32Array.of(0)});
    const artifact = {tier, module:new WebAssembly.Module(wasm), deopt:true,
      starts:[0], metrics:report(performance.now())};
    assert.equal(artifact.metrics.x87Steps, 4);
    const pages = {observe(code, mode, maximum, offer) {
      offer(artifact);
      return {publish(){}, close(){}};
    }};
    const config = {longMode, versionedLocks:true, lock:1024n, lockMask:192n};
    const ref = paged(mod, input, {...config, tier:0, reference:true});
    const jit = paged(mod, input, {...config, tier:1, warmup:1, follow:"observed", deopt:true, trace:true, pages});
    for (const vm of [ref, jit]) {
      vm.space.map(base + 4096n, 32768n, 1);
      vm.space.map(base + 8192n, 40960n, 3);
    }
    for (const [read, write] of [[4,8], [4094,8], [4,12286], [4,4094], [4,4096],
      [12288,8], [4,12288], [12286,8], [4,8200]]) {
      for (const [cw, sw, tags] of [
        [0x7f, 0x20, 0xfffc], [0x7f, 0, 0xfffc], [0x37f, 0x2800, 0xffff],
        [0x37f, 0x3800, 0], [0x77e, 0, 0xffff], [0x37e, 0x8081, 0xfffc],
      ]) for (let budget = 9n; budget > 0n; --budget) {
        const f = ref.cpu.frame;
        f[PC] = input.entry;
        f[0] = 0xffff_ffffn;
        f[3] = base;
        f[6] = base + BigInt(read);
        f[7] = base + BigInt(write);
        f[59] = BigInt(cw);
        f[60] = BigInt(sw);
        f[61] = BigInt(tags);
        f[72] = 0xfffe000000000000n;
        f[73] = 0x400dn;
        jit.cpu.frame.set(f);
        const at = [longMode, tier, read, write, cw, sw, tags, budget].join("/");
        assert.equal(jit.run(budget), ref.run(budget), at);
        assert.deepEqual(jit.cpu.frame, f, at);
        for (const page of [32768, 40960, 98304])
          assert.deepEqual(jit.data.subarray(page, page + 4096), ref.data.subarray(page, page + 4096), at);
      }
    }
    const stats = jit.cpu.counters();
    assert([stats.retired, stats.tier2Retired, stats.precompiledRetired][tier - 1] > 0n);
  }
});

test("the final x87 store through a code alias retires once and refetches its successor", () => {
  for (const width of [4, 8]) {
    const input = snippet(width === 4 ? "d903 d9e1 d91f 9b ffc0 cc" : "d903 d9e1 dd1f 9b ffc0 cc");
    input.data.writeUInt32LE(width === 4 ? 0xbf8000cc : 0xbf800001);
    const {cpu, space, data} = paged(modules[1][1], input, {
      lock:1024n, versionedLocks:true, tier:1, warmup:1, deopt:true, trace:true, follow:"observed",
    });
    const alias = input.dataBase + 4096n, f = cpu.frame;
    space.map(alias, 4096n, 3);
    for (let i = 0; i < 3; ++i) {
      f[PC] = input.start;
      f[0] = 0n;
      f[3] = input.dataBase;
      f[7] = i === 2 ? alias + (width === 4 ? 6n : 128n) : input.dataBase + 16n;
      f[59] = 0x7fn;
      f[60] = 0x20n;
      f[61] = 0xffffn;
      const changed = i === 2 && width === 4;
      assert.equal(cpu.run(12n), changed ? 4n : 6n);
      assert.equal(f[0], changed ? 0n : 1n);
      assert.equal(f[PC], input.start + (changed ? 7n : 10n));
      assert.equal(f[STOP], 11n);
      assert.equal(f[60], 0x20n);
      assert.equal(f[61], 0xffffn);
    }
    assert(cpu.counters().retired > 0n);
    if (width === 4) assert.equal(data[4096 + 6], 0xcc);
    else assert.equal(new DataView(data.buffer).getFloat64(4096 + 128, true), 1 + 2 ** -23);
  }
});

test("a balanced x87 expression materializes only the popped cell in the frame", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const pc=0x400000n;
  for (const longMode of [false,true]) for (const tier of [1,2,3]) {
    const code=Buffer.from("d903d84304d95b08ebf6","hex");
    compiler.load(code,pc,longMode);
    const report=compiler.measureNext();
    compiler.compile([pc],2n,{tier,paged:true,relocate:true,deopt:true,shared:2,
      hints:Uint32Array.of(0)});
    const m=report(performance.now());
    assert.equal(m.singleSteps,3);
    // Seven untouched cells account for fourteen otherwise needless
    // frame loads and stores, even on an early budget or guard exit.
    assert(m.frameInputs<16);
    assert(m.frameOutputs<12);
  }
});

test("guarded binary32 x87 expressions preserve stack images, flags and exact memory order", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  const cases = [
    "d903", "d95b10", "d95310", "ddd8", "ddd9", // independent transfers
    "db03", "df03", "dd03", "dd5b10", "dd5310", // integer and double transfers
    "d84308", "d86308", "d86b08", "d84b08", "d87308", "d87b08",
    "d9fa", "d8c8", "d85308", "d85b08", "dbf0", "dff0", // isolated C1 and comparisons
    "ddd9 ddd8", "d95b10 d903", "d95310 d903 d95b14",
    "db03 d8c9 d84308 d95b10", // fild, fmul live input, fadd, fstp
    "df03 de4308 d95b10", // fild word, fiadd word
    "d903 d86308 d95b10", "d903 d86b08 d95b10", // sub, subr
    "d903 d87308 d95b10", "d903 d87b08 d95b10", // div, divr
    "d903 d9fa d95b10", "dd03 d9e0 dd5b10",
    "d903 d9c0 d9e1 dec1 d95b10", // duplicate, abs, addp
    "d903 d84b08 d95b10", // multiply
    "d903 d84b08 d903 d84b08 dec1 d95b10",
    "d903 d94308 d9c9 ddd9 d95b10",
    "d903 d9c9 ddd8", "d903 ddd9", "d903 ddd8",
    "d903 d94308 ded9", "d903 d85b08", "d903 dff1", "d903 dfe9",
    "d903 d9e8 d8c9 dec1 d95b10",
    // Keep new pushes or consume caller-owned registers. The final
    // case pops an input, reuses its physical slot and pops it again.
    "d903 d9c0 d9e1 d95b10", "d903 d95310", "d903 d85308",
    "d903 d8d1", "d903 ded9", "d903 d9c0 deca d9c9 dec1 d95b10",
    "d903 d9c0 deca dee1 d95b10", "d84308 d95b10", "d9e1 d95b10",
    "d9e1 d95b10 d903 d95b14",
    // No store overwrites C1 after these operations.
    "d903 d94308", "d903 d9c0", "d903 d9e1", "d903 d9c9", "d903 d9ee",
    "d903 d84308", "d903 d86308", "d903 d86b08", "d903 d84b08",
    "d903 d87308", "d903 d87b08", "d903 d9fa", "d903 d8c9",
    "d903 d9c0 deca", "d903 d95310 d84b08", "d903 d95310 d9e0",
  ];
  for (const longMode of [false, true]) for (const tier of [1, 2, 3]) for (const code of cases) {
    const input = snippet(code + " 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start = input.entry = 0x401000n;
      input.dataBase = 0x700000n;
      input.sp = input.dataBase + 4088n;
    }
    const report = compiler.measureNext();
    compiler.load(input.bytes, input.start, longMode);
    const wasm = compiler.compile([input.entry], 2n, {tier, paged:true, relocate:true, deopt:true,
      shared:2, hints:Uint32Array.of(0)});
    const artifact = {tier, module:new WebAssembly.Module(wasm), deopt:true, starts:[0], metrics:report(performance.now())};
    const count = code.split(" ").length;
    const label = [longMode, tier, code].join("/");
    assert.equal(artifact.metrics.singleGroups, 1, label);
    assert.equal(artifact.metrics.singleSteps, count, label);
    const pages = {observe(code, mode, maximum, offer) {
      offer(artifact);
      return {publish(){}, close(){}};
    }};
    const config = {longMode, versionedLocks:true, lock:1024n, lockMask:192n};
    const ref = paged(mod, input, {...config, tier:0, reference:true});
    const jit = paged(mod, input, {...config, tier:1, warmup:1, follow:"observed", deopt:true, trace:true, pages});
    const integer = code.startsWith("db"), wide = code.startsWith("dd");
    const inputs = [
      [integer ? -57 : 0x3f888000, 0x3f3c1001, 1.25],
      [0, 0x80000000, -0], [0x80000000, 0x40000000, 0],
      [0x3f800000, 0x3f800000, -2.5], [0x1000000, 0, 1.5],
      [0x1000001, 1, 1 + 2 ** -40], [0x800000, 0x3f000000, 2 ** -126],
      [0x7f7fffff, 0x00800000, Number.MAX_VALUE], [1, 0x7f800000, Number.MIN_VALUE],
      [0x7fc00011, 0xbf800000, NaN], [0x7f800000, 0xff800000, -Infinity],
      // Products rounded to either sign of zero or the smallest
      // normal must preserve the extended value in the popped cell.
      [0x00800000, 0x00800000, 1], [0x80800000, 0x00800000, 1],
      [0x00800000, 0x3f7fffff, 1], [0x80800000, 0x3f7fffff, 1],
      [0x80800000, 0x7f7fffff, 1], [0x7f7fffff, 0x80800000, 1],
      [0x80000000, 0x80800000, 1], [0xc0000000, 0x80000000, 1],
      // Tiny addends, ties, exact cancellation and negative rounded
      // values. An exposed C1 describes rounding in magnitude.
      [0x3f800000, 0x33800000, 1], [0x3f800001, 0x33800000, 1],
      [0x3f800000, 0xbf800000, 1], [0x00800000, 0x3f800000, 1],
      [0x3f800000, 0x80800000, 1], [0xbf800000, 0x00800000, 1],
      [0x40000000, 0xc0400000, 1], [0xc0000000, 0x40400000, 1],
      [0xc0000000, 0xc0400000, 1], [0xbf888001, 0x3fc12221, 1],
      [0x40400000, 0x3f000000, 1], [0x41200000, 0xc0400000, 1],
      [0x3f800000, 0x40800000, 1, 0x37f],
      [0x3f800000, 0x40800000, 1, 0x7f, 0],
      [0xbf800000, 0x40800000, 1, 0x7f, 0x20, 0n],
    ];
    for (const [index, [x, y, d, cw = 0x7f, flags = 0x20, live = 0xfffcn]] of inputs.entries()) {
      const top = index & 7, f = ref.cpu.frame;
      f[PC] = input.entry;
      f[3] = input.dataBase;
      f[59] = BigInt(cw);
      f[60] = BigInt((top << 11) | flags | 0x4700);
      f[61] = ((live * 65537n) >> BigInt((16 - 2 * top) & 15)) & 0xffffn;
      for (let i = 0; i < 8; ++i) {
        f[72 + 2 * i] = 0xfffe000000000000n + BigInt(i);
        f[73 + 2 * i] = BigInt(0x400d - i);
      }
      jit.cpu.frame.set(f);
      for (const vm of [ref, jit]) {
        const b = new DataView(vm.data.buffer, 98304);
        if (wide) b.setFloat64(0, d, true);
        else b.setUint32(0, x, true);
        b.setUint32(8, y, true);
      }
      const budget = BigInt(count + 4), at = label + "/" + index;
      assert.equal(jit.run(budget), ref.run(budget), at);
      assert.deepEqual(jit.cpu.frame, f, at);
      assert.deepEqual(jit.data.slice(98304), ref.data.slice(98304), at);
      if (!index) {
        const stats = jit.cpu.counters();
        assert([stats.retired, stats.tier2Retired, stats.precompiledRetired][tier - 1] >= BigInt(count), at);
        assert.equal(stats.misses, 0n, at);
      }
    }
  }
});

test("a compiled x87 read group samples one generation during concurrent aliased stores",
  {timeout:30000}, async t => {
  const mod=modules[1][1],memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const code=new Uint8Array(memory.buffer,16384,4096),gate=new Int32Array(memory.buffer,5000,1);
  const space=new PageSpace(mod,memory),base=0x400000000n,entry=0x140001000n;
  // Readers subtract two adjacent floats. Every 64-bit store changes
  // both values at once, even across the unaligned cache-line boundary.
  // Any result other than +0 reaches INT3 while the loop is still live.
  code.set(snippet("d903 d86304 d95b08 837b0800 7504 ffc9 75ee cc").bytes);
  code.set(snippet("48b80000803f0000803f 488903 488913 ffc9 75ec").bytes,64);
  space.map(entry,16384n,5);
  space.map(base,8192n,3);
  const vm=new PagedCpu(mod,{space,frame:0n,maximum:1n,lock:4096n,lockMask:192n,
    versionedLocks:true,tier:1,deopt:true,trace:true});
  const f=vm.frame;
  function read(n) {
    f[1]=n;
    f[3]=base+61n;
    f[PC]=entry;
    f[59]=0x7fn;
    f[60]=0x20n;
    f[61]=0xffffn;
    assert.equal(vm.run(7n*n),7n*n);
    assert.equal(f[STOP],0n);
    assert.equal(f[1],0n);
    assert.equal(f[61],0xffffn);
  }
  read(128n);
  const worker=new Worker(new URL("./pulmu-moonbit-worker.mjs",import.meta.url),{
    workerData:{memory,compiler:mod,tier:1,frame:1024n,ready:5000,entryOffset:64n,
      versionedLocks:true,lock:4096n,lockMask:192n,base:base+65536n,variable:61n,
      offset:8192n,iterations:250000n,perIteration:5n},
  });
  t.after(()=>worker.terminate());
  await once(worker,"message");
  const done=once(worker,"message");
  Atomics.store(gate,0,1);
  Atomics.notify(gate,0);
  read(180000n);
  const [[retired,,stop]]=await done;
  assert.equal(retired,1250000n);
  assert.equal(stop,0n);
  assert.equal(vm.counters().misses,0n);
  assert(vm.counters().retired>=1260000n);
});

test("an x87 read span replays splits, missing pages and PE32 wrap with precise FDP", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  for (const longMode of [false,true]) for (const [tier,group] of [[1,false],[1,true],[2,false],[3,false]]) {
    // fld [bx], fst [di], fadd [si], fsub [si+4], fabs, fstp [di+4].
    // A missed range after the first store must restart from the add.
    const input=snippet("d903 d917 d806 d86604 d9e1 d95f04 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    input.data.writeFloatLE(-2.25,0);
    input.data.writeFloatLE(1.5,4);
    input.data.writeFloatLE(0.25,8);
    input.data.writeFloatLE(2,4092);
    // Four entries qualify for the shared move wrappers. The span
    // across two adjacent pages can then use two independent loads.
    const starts=group ? [0,64,80,96] : [0];
    if (group) {
      const program=input.bytes;
      input.bytes=Buffer.alloc(112,0xcc);
      input.bytes.set(program);
      for (const off of starts.slice(1)) input.bytes.set([0x40,0x90,0xeb,0xfc],off);
    }
    const measure=compiler.measureNext();
    compiler.load(input.bytes,input.start,longMode);
    const wasm=compiler.compile(starts.map(i=>input.entry+BigInt(i)),2n,{tier,shared:2,paged:true,relocate:true,
      deopt:true,hints:Uint32Array.from(starts)});
    const artifact={tier,starts,deopt:true,module:new WebAssembly.Module(wasm),metrics:measure(performance.now())};
    assert.equal(artifact.metrics.singleSteps,6);
    assert.equal(artifact.metrics.singleReadsSaved,1);
    const pages={observe(code,mode,maximum,offer) {
      offer(artifact);
      return {publish(){},close(){}};
    }};
    const base=input.dataBase;
    for (const [si,second,saturated,segment=0n] of [[base+4n,false,false],[base+4n,false,true],
      [base+4092n,false,false],[base+4092n,true,false],[base+4090n,true,false],
      [0xfffffffcn,true,false],[0xfffffffcn,false,false],
      [0xfffffffcn,true,false,8n],[0xfffffffcn,false,false,8n]]) {
      if (longMode && segment) continue;
      const opts={longMode,versionedLocks:true,lock:1024n};
      const ref=paged(mod,input,{...opts,tier:0,reference:true});
      const jit=paged(mod,input,{...opts,tier:1,warmup:1,follow:"observed",trace:true,deopt:true,pages});
      for (const vm of [ref,jit]) {
        vm.space.map(0xfffff000n,98304n,1);
        if (segment) vm.space.map(0x100000000n,98304n,1);
        if (second) {
          vm.space.map(base+4096n,32768n,1);
          vm.space.map(0n,32768n,1);
          new DataView(vm.data.buffer).setFloat32(32768+Number(segment),1.25,true);
        }
        if (saturated) new BigUint64Array(vm.data.buffer,1024,1)[0]=0xfffffffffffffffen;
      }
      for (let budget=10n;budget>0n;--budget) {
        const f=ref.cpu.frame;
        f[PC]=input.entry;
        f[123]=segment; // DS, intentionally not page-aligned in the wrap cases
        f[3]=base-segment;
        f[6]=si;
        f[7]=base+16n-segment;
        f[59]=0x7fn;
        f[60]=(budget<<11n & 0x3800n)|0x20n;
        f[61]=0xffffn;
        jit.cpu.frame.set(f);
        const label=[longMode,tier,group,si,second,saturated,segment,budget].join("/");
        assert.equal(jit.run(budget),ref.run(budget),label);
        assert.deepEqual(jit.cpu.frame,f,label);
        assert.deepEqual(jit.data.slice(98304),ref.data.slice(98304),label);
        if (budget===10n) {
          if (si===base+4n) assert.equal(jit.cpu.counters().misses,0n,label);
          if (group && second && (si===base+4092n || (!longMode && si===0xfffffffcn)))
            assert.equal(jit.cpu.transfers().splitExits,0,label);
        }
      }
    }
  }
});

test("x87 live inputs rotate tags across pops, faults and reuse of the popped register", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  for (const longMode of [false, true]) for (const tier of [1, 2, 3]) for (const code of [
    "d91a", "d906", "ddd8", "ddd9", "ddd9 ddd8",
    "d91f d906 d91a", // leading store checkpoint
    "d9c9 d91f d91a", // fxch, two pops
    "d9e0 d91f d906 d91a", // pop, push into same physical register, pop
    "d8c1 ded9", // add st1 then fcompp
    "d9c9 d91f d9c9 d91a", // exchange twice, with distinct inputs
  ]) {
    const input = snippet(code + " 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start = input.entry = 0x401000n;
      input.dataBase = 0x700000n;
      input.sp = input.dataBase + 4088n;
    }
    input.data.writeFloatLE(-1.25, 4);
    const report = compiler.measureNext();
    compiler.load(input.bytes, input.start, longMode);
    const wasm = compiler.compile([input.entry], 2n, {tier, paged:true, relocate:true,
      deopt:true, shared:2, hints:Uint32Array.of(0)});
    const artifact = {tier, module:new WebAssembly.Module(wasm), deopt:true,
      starts:[0], metrics:report(performance.now())};
    const count = code.split(" ").length;
    const label = [longMode, tier, code].join("/");
    assert.equal(artifact.metrics.singleGroups, 1, label);
    assert.equal(artifact.metrics.singleSteps, count, label);
    const pages = {observe(code, mode, maximum, offer) {
      offer(artifact);
      return {publish(){}, close(){}};
    }};
    const config = {longMode, versionedLocks:true, lock:1024n, lockMask:192n};
    const base = input.dataBase;
    const ref = paged(mod, input, {...config, tier:0, reference:true});
    const jit = paged(mod, input, {...config, tier:1, warmup:1, follow:"observed", deopt:true, trace:true, pages});
    for (const [si, dx] of [[4,16], [4,4094], [4094,16]]) {
      for (let top = 0; top < 8; ++top) for (let n = count + 4; n > 0; --n) {
        const f = ref.cpu.frame;
        f[PC] = input.entry;
        f[2] = base + BigInt(dx);
        f[3] = base;
        f[6] = base + BigInt(si);
        f[7] = base + 8n;
        f[59] = 0x7fn;
        f[60] = BigInt((top << 11) | 0x4720);
        f[61] = ((0xffc0n * 65537n) >> BigInt(16 - 2 * top)) & 0xffffn;
        for (let i = 0; i < 8; ++i) {
          f[72 + 2 * i] = 0xfffe000000000000n;
          f[73 + 2 * i] = BigInt(0x400d - i);
        }
        jit.cpu.frame.set(f);
        const at = [label, si, dx, top, n].join("/");
        assert.equal(jit.run(BigInt(n)), ref.run(BigInt(n)), at);
        assert.deepEqual(jit.cpu.frame, f, at);
        assert.deepEqual(jit.data.slice(98304), ref.data.slice(98304), at);
        if (si === 4 && dx === 16 && n === count + 4 && top === 0) {
          assert.equal(jit.cpu.counters().misses, 0n, at);
          assert(jit.cpu.counters().retired >= BigInt(count), at);
        }
      }
    }
  }
});

test("x87 transfers preserve binary64 fractions and every signed dword without a precision exit", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const forms=[
    ["db03 dd5b20","integer"], // FILD, FSTP
    ["dd03 d9e0 dd5310 dd5b20","double"], // FCHS and two visible stores
    ["dd03 dc5b08","double"], // FCOMP m64
    ["dd03 dd4308 dff1","double"], // FCOMIP ST(1)
    ["dd03 d85b08","single"], // FCOMP m32
    ["dd5b20","live"], // FSTP an incoming ST(0)
  ];
  for (const longMode of [false,true]) for (const tier of [1,2,3]) for (const [op,kind] of forms) {
    const steps=op.split(" ").length;
    const input=snippet(op+" 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    compiler.load(input.bytes,input.start,longMode);
    const report=compiler.measureNext();
    const wasm=compiler.compile([input.entry],2n,{tier,paged:true,relocate:true,
      deopt:true,shared:2,hints:Uint32Array.of(0)});
    const artifact={tier,module:new WebAssembly.Module(wasm),starts:[0],deopt:true,metrics:report(performance.now())};
    assert.equal(artifact.metrics.singleSteps,steps,op);
    const pages={observe(_c,_m,_n,offer){offer(artifact);return {publish(){},close(){}};}};
    const opts={longMode,lock:1024n,lockMask:192n,versionedLocks:true};
    const ref=paged(mod,input,{...opts,tier:0,reference:true});
    const jit=paged(mod,input,{...opts,tier:1,warmup:1,trace:true,follow:"observed",deopt:true,pages});
    const initial=ref.cpu.frame.slice();
    function compare(value,cw,n=BigInt(steps+4),extra=0n) {
      const f=ref.cpu.frame;
      f.set(initial);
      f[3]=input.dataBase;
      f[59]=BigInt(cw);
      f[60]=0x4700n;
      f[61]=0xffffn;
      if (kind==="live") {
        const sign=value>>63n, exponent=value>>52n&2047n;
        f[61]=exponent?0xfffcn:0xfffdn;
        f[72]=exponent ? ((value&0xfffffffffffffn)|0x10000000000000n)<<11n|extra : 0n;
        f[73]=sign<<15n|(exponent ? exponent+15360n : 0n);
      }
      jit.cpu.frame.set(f);
      for (const {data} of [ref,jit]) {
        data.fill(0xaa,98304,102400);
        const view=new DataView(data.buffer,98304);
        view.setBigUint64(0,value,true);
        if (kind==="single") view.setFloat32(8,1,true);
        else view.setFloat64(8,1,true);
      }
      const label=[tier,longMode,op,value,cw,n,extra].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(jit.cpu.frame,f,label);
      assert.deepEqual(jit.data.slice(98304),ref.data.slice(98304),label);
    }
    const values=kind==="integer" ?
      [0n,1n,0x01000001n,0x7fffffffn,0x80000000n,0xfeffffffn,0xffffffffn] :
      [0n,0x8000000000000000n,0x0010000000000000n,0x8010000000000000n,
       0x3fefffffffffffffn,0x3ff0000000000001n,0xbff0000000000001n,0x7fefffffffffffffn];
    for (const cw of [0x7f,0x47f,0xa7f,0xf7f]) for (const value of values) compare(value,cw);
    assert.equal(jit.cpu.transfers().x87Exits,0,op);
    for (let n=1n;n<=BigInt(steps);++n) compare(values.at(-1),0x37f,n);
    // A real 64-bit significand may need rounding. A memory NaN or
    // denormal may raise an exception, including after a status clear.
    if (kind==="live") compare(0x3ff0000000000001n,0x37f,5n,1n);
    else if (kind!=="integer") for (const v of [1n,0x7ff0000000000000n,0x7ff0000000000001n])
      compare(v,0x37f);
  }
});

test("compiled x87 integer stores round before checking signed bounds and publishing C1", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const forms=["df12","df1a","df0a","db12","db1a","db0a","df3a","dd0a"];
  for (const longMode of [false,true]) for (const tier of [1,2,3]) for (const op of forms) {
    // Force the conversion after a successful store. A later fault,
    // including a split, must keep the pushed value and the earlier store.
    const input=snippet("d903 d95310 "+op+" 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    compiler.load(input.bytes,input.start,longMode);
    const report=compiler.measureNext();
    const wasm=compiler.compile([input.entry],2n,{tier,paged:true,relocate:true,
      deopt:true,shared:2,hints:Uint32Array.of(0)});
    const artifact={tier,module:new WebAssembly.Module(wasm),starts:[0],deopt:true,metrics:report(performance.now())};
    assert.equal(artifact.metrics.singleSteps,3,op);
    const pages={observe(_c,_m,_n,offer){offer(artifact);return {publish(){},close(){}};}};
    const opts={longMode,lock:1024n,lockMask:192n,versionedLocks:true};
    const ref=paged(mod,input,{...opts,tier:0,reference:true});
    const jit=paged(mod,input,{...opts,tier:1,warmup:1,trace:true,follow:"observed",deopt:true,pages});
    const initial=ref.cpu.frame.slice();
    function compare(value,cw,sticky,offset=32,n=7n) {
      const f=ref.cpu.frame;
      f.set(initial);
      f[2]=input.dataBase+BigInt(offset);
      f[3]=input.dataBase;
      f[59]=BigInt(cw);
      f[60]=BigInt(0x4700|sticky);
      f[61]=0xffffn;
      jit.cpu.frame.set(f);
      for (const {data} of [ref,jit]) {
        data.fill(0xaa,98304,102400);
        new DataView(data.buffer,98304).setFloat32(0,value,true);
      }
      const label=[tier,longMode,op,value,cw,sticky,offset,n].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(jit.cpu.frame,f,label);
      assert.deepEqual(jit.data.slice(98304),ref.data.slice(98304),label);
    }
    for (const cw of [0x7f,0x47f,0xa7f,0xf7f]) {
      for (const x of [1,-1.25,-0,-0.5,-1.5,-2.5,0.5,1.5,2.5,2.75,-32768,32766.25])
        compare(x,cw,x===1?32:0);
    }
    assert.equal(jit.cpu.transfers().x87Exits,0,op);
    for (const n of [1n,2n,3n,7n]) compare(-1.75,0x7f,0,4095,n);
    for (const x of [-32768.75,32767.75,32768,-2147483648,2147483648,-(2**63),2**63,NaN,Infinity])
      compare(x,0x7f,0);
    compare(-0.75,0x5f,0);
  }
});

test("x87 register copies consume the post-comparison TOP across all entry points and stops",()=>{
  const mod=modules[1][1], compiler=new Compiler(mod);
  for(const longMode of [false,true]) for(const [prefix,count,pop,dst,incoming,pushes] of [
    ["d9e8 d9ee d903 d8da",4,1,1,false], // FCOMP ST2
    ["d9e8 d9ee d903 d8da",4,1,7,false], // overwrite the popped slot
    ["d9e8 d9ee d903 ded9",4,2,2,false], // FCOMPP
    ["d9e8 d81b",2,1,1,true], // FCOMP m32 exposes the incoming ST0
    ["d9e8"+"d803".repeat(12)+"d9e1 d9ee d8d9",16,1,1,false,2], // comparison through FABS
  ]) {
    // Save every logical slot after AX has captured the intermediate TOP.
    const input=snippet(prefix+" dfe0 dd"+(0xd8+dst).toString(16)+" 9b 0fae8300010000 cc");
    if(!longMode){
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
      input.sp=input.dataBase+4088n;
    }
    const data=input.dataBase, steps=count+2;
    compiler.load(input.bytes,input.start,longMode);
    for(const [tier,observed] of [[1,true],[2,true],[3,true],[2,false],[3,false]]){
      const report=compiler.measureNext();
      const wasm=compiler.compile([input.entry],2n,{tier,paged:true,relocate:true,
        shared:2,deopt:true,hints:observed?Uint32Array.of(0):undefined});
      const artifact={tier,starts:[0],deopt:true,module:new WebAssembly.Module(wasm)};
      const metrics=report(performance.now());
      assert.equal(metrics.singleGroups,1,[prefix,longMode,tier,observed].join("/"));
      assert.equal(metrics.singleSteps,steps);
      const pages={promotions:false,observe(_code,_mode,_max,offer){
        offer(artifact);
        return {publish(){},close(){}};
      }};
      const config={longMode,versionedLocks:true,lock:1024n,lockMask:192n};
      const jit=paged(mod,input,{...config,tier:1,warmup:1,trace:true,follow:"observed",deopt:true,pages});
      const ref=paged(mod,input,{...config,reference:true});
      const frame=ref.cpu.frame,initial=jit.cpu.frame.slice();
      for(const top of [0,3,7]) for(const v of [0.5,-0,2,NaN,2**-147]){
        for(let n=steps+3;n>0;--n){
          frame.set(initial);
          frame[0]=0x1234abcd0000n;
          frame[3]=data;
          frame[FCW]=0x7fn;
          frame[FSW]=BigInt((top<<11)|0x4720);
          frame[FTW]=incoming?0xffffn^(3n<<BigInt(2*top)):0xffffn;
          for(let i=0;i<16;i++)frame[72+i]=BigInt(i+11);
          if(incoming){
            frame[72]=v===2?0xc000000000000001n:0xc000000000000000n;
            frame[73]=0x4000n;
          }
          jit.cpu.frame.set(frame);
          for(const w of [jit,ref]){
            w.data.fill(0,98304,102400);
            new DataView(w.data.buffer).setFloat32(98304,v,true);
          }
          const key=[longMode,tier,observed,prefix,top,v,n].join("/");
          assert.equal(jit.run(BigInt(n)),ref.run(BigInt(n)),key);
          assert.deepEqual(jit.cpu.frame,frame,key);
          assert.deepEqual(jit.data.slice(98304,102400),ref.data.slice(98304,102400),key);
          if(n===steps && v===0.5) {
            const before=(top-(pushes??(incoming?1:3))+pop)&7;
            assert.equal(Number(frame[0]>>11n)&7,before,key);
            assert.equal(Number(frame[FSW]>>11n)&7,(before+1)&7,key);
          }
        }
      }
      const retired=jit.cpu.counters().retired;
      assert(retired>=BigInt(steps),[longMode,tier,prefix,retired].join("/"));
    }
  }
});

test("a failed later x87 guard restores the most recent store, TOP, tags and data pointer", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  for (const longMode of [false, true]) for (const [tier, observed] of [[1,true],[2,true],[3,true],[2,false],[3,false]]) {
    // fld [bx], fld st0, fabs, fstp [di] leaves the signed value on the
    // stack. Then multiply by [si], pop to [dx] and copy twice via [bx].
    const input = snippet("d903 d9c0 d9e1 d91f d80e d91a d903 d95b18 d94318 d95b20 9b 0fae8300010000 d9b300040000 cc");
    if (!longMode) {
      input.start = input.entry = 0x401000n;
      input.dataBase = 0x700000n;
      input.sp = input.dataBase + 4088n;
    }
    input.data.writeUInt32LE(0xbf8000cc);
    input.data.writeFloatLE(1.25, 4);
    input.data.writeUInt32LE(0x7fc00001, 40);
    const report = compiler.measureNext();
    compiler.load(input.bytes, input.start, longMode);
    const wasm = compiler.compile([input.entry], 2n, {tier, paged:true, relocate:true,
      deopt:true, shared:2, hints:observed?Uint32Array.of(0):undefined});
    const artifact = {tier, module:new WebAssembly.Module(wasm), deopt:true,
      starts:[0], metrics:report(performance.now())};
    assert.equal(artifact.metrics.singleGroups, 1);
    assert.equal(artifact.metrics.singleSteps, 10);
    const pages = {observe(code, mode, maximum, offer) {
      offer(artifact);
      return {publish(){}, close(){}};
    }};
    const config = {longMode, versionedLocks:true, lock:1024n, lockMask:192n};
    const base = input.dataBase;
    for (const [di, si, dx] of [
      [8,4,16], [8,8,16], [8,40,16], [8,4096,16], [8,4094,16], [8,4,4096],
      [8,4,4094], [4096,4,16], [8,4,8192], [8200,4,16],
    ]) {
      const ref = paged(mod, input, {...config, tier:0, reference:true});
      const jit = paged(mod, input, {...config, tier:1, warmup:1, follow:"observed", deopt:true, trace:true, pages});
      for (const vm of [ref, jit]) vm.space.map(base + 8192n, 4096n, 3);
      const alias = di >= 8192 || dx >= 8192;
      for (let budget = 14n; budget > 0n; --budget) {
        const f = ref.cpu.frame;
        f[PC] = input.entry;
        f[2] = base + BigInt(dx);
        f[3] = base;
        f[6] = base + BigInt(si);
        f[7] = base + BigInt(di);
        f[59] = 0x7fn;
        f[60] = ((budget & 7n) << 11n) | 0x220n;
        f[61] = 0xffffn;
        for (let i = 0; i < 16; ++i) f[72 + i] = BigInt(i + 1);
        jit.cpu.frame.set(f);
        const at = [longMode, tier, observed, di, si, dx, budget].join("/");
        assert.equal(jit.run(budget), ref.run(budget), at);
        assert.deepEqual(jit.cpu.frame, f, at);
        assert.deepEqual(jit.data.slice(98304), ref.data.slice(98304), at);
        assert.deepEqual(jit.data.slice(4096, 8192), ref.data.slice(4096, 8192), at);
        if (budget === 14n && !alias && si === 4 && dx === 16 && di === 8) {
          assert.equal(jit.cpu.counters().misses, 0n);
          assert(jit.cpu.counters().retired >= 10n);
        }
        if (alias) break;
      }
    }
  }
});

test("Tier 0 x87 control hints steer only the matching site in Tier 1 and Tier 2", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  const input = snippet("d903 d84b04 d95b08 d9430c d95b10 9b cc");
  // Two independent expressions. Only the first needs 24-bit precision.
  const base = 0x410000n, addr = 0x700000n;
  const memory = new WebAssembly.Memory({initial:2n, maximum:2n, shared:true, address:"i64"});
  const space = new PageSpace(mod, memory);
  space.map(base, 4096n, 5);
  space.map(addr, 8192n, 3);
  new Uint8Array(memory.buffer, 4096).set(input.bytes);
  const f = new BigUint64Array(memory.buffer, 0, 128);
  const engine = bindEngine(Compiler.execution(mod), {memory, page:space.page}, {linked:false});
  for (const [cw, mode, steps] of [[0x7f,0,5],[0x37f,0x10000,2],[0x7e,0x20000,0]]) {
    keepPage(engine, input.bytes, base, BigInt(cw), false, true);
    for (let run = 0; run < 2; ++run) {
      f[PC] = base;
      f[3] = addr;
      f[59] = BigInt(cw);
      f[60] = 0x20n;
      f[61] = 0xffffn;
      assert.equal(engine.runPage(5n, 12, false), 5n);
    }
    function read(n) {
      return Array.from({length:n}, (_, i) => engine.baselineHint(i)).filter(h => h & (1 << 26)).sort();
    }
    const hints = read(engine.localEdges(base));
    assert.deepEqual(hints, [0x4002008 | mode, 0x4003000 | mode]);
    assert.deepEqual(read(engine.baselineProfile(base, 0)), hints);
    for (const tier of [1, 2]) {
      const report = compiler.measureNext();
      compiler.load(input.bytes, base, false);
      const wasm = compiler.compile([base], 2n, {tier, paged:true, relocate:true, shared:2,
        deopt:true, hints:Uint32Array.of(0, ...hints)});
      assert(WebAssembly.validate(wasm));
      assert.equal(report(performance.now()).singleSteps, steps, tier + "/" + cw);
    }
  }
});

test("Tier 0 x87 hints end at integer suffixes and stop at a control reload", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const input=snippet("db03 90 d87304 90 d9fa 90 d95b08 90 d92b d903 d95b0c cc");
  const base=0x410000n, addr=0x700000n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const space=new PageSpace(mod,memory);
  space.map(base,4096n,5);
  space.map(addr,8192n,3);
  new Uint8Array(memory.buffer,4096).set(input.bytes);
  const data=new DataView(memory.buffer,8192);
  data.setInt32(0,4,true);
  data.setFloat32(4,2,true);
  const regs=new BigUint64Array(memory.buffer,0,128);
  const engine=bindEngine(Compiler.execution(mod),{memory,page:space.page},{linked:false});
  for (const [cw,mode,count] of [[0x7f,0,6],[0x37f,0x10000,4],[0x7e,0x20000,2]]) {
    keepPage(engine,input.bytes,base,BigInt(cw),false,true);
    regs[PC]=base;
    regs[3]=addr;
    regs[59]=BigInt(cw);
    regs[60]=0x20n;
    regs[61]=0xffffn;
    assert.equal(engine.runPage(8n,12,false),8n);
    const hints=Array.from({length:engine.localEdges(base)},(_,i)=>engine.baselineHint(i))
      .filter(h=>h&(1<<26)).sort((a,b)=>a-b);
    assert.deepEqual(hints,[0,3,7,10].map(i=>0x4001000|mode|i));
    for (const tier of [1,2]) {
      const report=compiler.measureNext();
      compiler.load(input.bytes,base,false);
      const wasm=compiler.compile([base],2n,{tier,paged:true,relocate:true,shared:2,
        deopt:true,hints:Uint32Array.of(0,...hints)});
      assert(WebAssembly.validate(wasm));
      // A post-FLDCW expression must use its own runtime guard.
      assert.equal(report(performance.now()).singleSteps,count,[tier,cw].join("/"));
    }
  }
});

test("a split-repaired x87 block rechecks the exclusive lease before the next store", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,16,32,48], code=Buffer.alloc(64,0xcc);
  for (const at of starts) code.write("d903d91feb0a",at,"hex");
  for (const wide of [false,true]) {
    compiler.load(code,pc,wide);
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),1n,{
      tier:1,paged:true,relocate:true,deopt:false,shared:2,splitRepair:true,follow:false,
    }));
    preparePulmuEntry(module);
    const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
    const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const words=new BigUint64Array(memory.buffer), data=new DataView(memory.buffer);
    const src=0x34000n, dest=0x35000n, lock=12288n, control=16384n;
    const calls=[];
    let revoked=false,split=false;
    const env={memory,version:()=>1n,tagOffset:2048,page(address, access) {
      calls.push([Number(address),access]);
      if (revoked) {
        engine.releaseMappingLease();
        if (access===2) return -1n;
      }
      if (split && address===dest+4096n) return 28672n;
      return access===1 ? 8192n : 20480n;
    }};
    const engine=bindEngine(Compiler.execution(mod),env,{shared:2,trace:false,frame});
    engine.useMappingLease(control,1);
    for (const name of ["m2","m6"]) env[name]=(...args)=>{
      calls.push(name);
      return engine[name](...args);
    };
    const {f}=new WebAssembly.Instance(module,{env}).exports;
    engine.linkPage(pc,1n,f,false,false);
    engine.markJit(pc,pc,f,0n,1,false,false,0);
    const table=Number(frame+2048n)/8;
    function run(budget=12n) {
      words[Number(control/8n)]=1n;
      regs[PC]=pc;
      regs[STOP]=0n;
      regs[LOCK]=lock;
      regs[127]=0n;
      regs[3]=src+3n;
      regs[7]=dest+(split ? 4094n : 5n);
      regs[59]=0x7fn;
      regs[60]=0x20n;
      regs[61]=0xffffn;
      data.setFloat32(8195,1.125,true);
      data.setFloat32(20485,99,true);
      calls.length=0;
      const n=engine.runChain(frame,budget,1n,pc);
      assert.equal(env.leaseTags.value,0);
      assert.equal(words[Number(control/8n)],1n);
      return n;
    }
    cacheTranslation(words,table,src,8192n,3,lock,0n);
    cacheTranslation(words,table,dest,20480n,3,lock,0n);
    assert.equal(run(),12n);
    assert.equal(data.getFloat32(20485,true),1.125);
    assert.deepEqual(calls,[]);
    split=true;
    assert.equal(run(3n),3n);
    assert.equal(data.getUint16(24574,true),0);
    assert.equal(data.getUint16(28672,true),0x3f90);
    assert.equal(data.getFloat32(20485,true),99);
    split=false;
    revoked=true;
    cacheTranslation(words,table,src,8192n,2,lock,0n);
    cacheTranslation(words,table,dest,20480n,1,lock,0n);
    assert.equal(run(3n),0n);
    assert.equal(regs[STOP],26n);
    assert.equal(regs[PC],pc);
    assert.equal(data.getFloat32(20485,true),99);
    assert.deepEqual(calls,[[Number(src)+3,1],[Number(dest)+5,2]]);
  }
});

test("private array walks stop at the first page edge and preserve overlapping operands",()=>{
  const mod=modules[1][1],compiler=new Compiler(mod);
  const pc=0x400000n,frame=4096n,lock=32768n;
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const low=new Uint32Array(memory.buffer,65536,1<<20);
  const tags=new BigUint64Array(memory.buffer,Number(frame)+2048,192);
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const bytes=new Uint8Array(memory.buffer,8192,12288), data=new DataView(bytes.buffer);
  let page;
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:(a,p)=>page(a,p)};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  // A synchronized move can reuse its own frame tags even when the
  // exclusive lease is off. Count transfers before that second lookup.
  let moves=0;
  env.m2=(...args)=>{ moves++; return engine.m2(...args); };
  const tag=va=>Number(((va>>12n)^(va>>18n))&63n);
  for(const wide of [true,false]) for(const down of [false,true]) {
    const p=wide?"48":"";
    const input=snippet("8b0416 0303 8906 "+p+(down?"83ee04 ":"83c604 ")+p+
      "3b7308 "+(down?"77":"72")+(wide?"ef":"f1")+" cc");
    input.entry=input.start=pc;
    input.dataBase=0x700000n;
    const delta=wide?0x100000000n:0n;
    const src=delta+0x20000n,dst=delta+0x31000n,base=delta+0x44000n;
    const ref=paged(mod,input,{reference:true,longMode:wide,lock,versionedLocks:true});
    compiler.load(input.bytes,pc,wide);
    for(const tier of [1,2,3]) {
      const options={tier,paged:true,relocate:true,deopt:true,shared:2,follow:false,hints:Uint32Array.of(0)};
      const baseline=compiler.measureNext();
      compiler.compile([pc],66n,options);
      assert.equal(baseline(performance.now()).arrayLoops,0);
      const measure=compiler.measureNext();
      const module=new WebAssembly.Module(compiler.compile([pc],66n,{...options,arrayWalks:true}));
      const m=measure(performance.now());
      assert.equal(m.arrayLoops,1,[wide,down,tier].join("/"));
      function run({from=128,to=128,alias=false,lease=true,miss=false,readOnly=false,
          wrap=false,steps=24n,object=false}={}) {
        const source=wrap?BigInt.asUintN(wide?64:32,-4096n):src;
        const pages=new Map([[source,8192n],[dst,alias?8192n:12288n],[base,object?12288n:16384n]]);
        const calls=[];
        const label=[wide,down,tier,from,to,alias,lease,miss,readOnly,wrap,steps,object].join("/");
        page=(address,access)=>{
          calls.push([address,access]);
          const page=address&-4096n;
          return readOnly && access===2 && page===dst ? -1n : pages.get(page)??-1n;
        };
        const {f}=new WebAssembly.Instance(module,{env}).exports;
        bytes.fill(0);
        tags.fill(0n);
        for(const [va,host] of pages) {
          const permissions=va===dst && readOnly || wide && va!==dst?1n:3n;
          ref.space.map(va,host,Number(permissions));
          const at=tag(va);
          tags[at]=(miss && va===base?va+0x100000n:va)|permissions;
          tags[at+64]=host;
          if(!wide) low[Number(va>>12n)]=(va===base && miss || permissions!==3n)?0:Number(host>>12n);
        }
        for(let i=0;i<4096;i+=4) data.setUint32(8192+i,41+3*i,true);
        const info=Number(pages.get(base));
        data.setUint32(info,7,true);
        data.setBigUint64(info+8,down?dst-4096n:dst+8192n,true);
        ref.data.set(bytes,8192);
        regs.fill(0n);
        regs[PC]=pc;
        regs[LOCK]=lock;
        regs[2]=BigInt.asUintN(wide?64:32,source+BigInt(from)-dst-BigInt(to));
        regs[3]=base;
        regs[6]=dst+BigInt(to);
        writeFlags(regs,0xad7n);
        ref.cpu.frame.set(regs);
        env.leaseTags.value=lease?2048:0;
        moves=0;
        const n=f(frame,pc,1n,0n,steps);
        if(steps<6n) {
          assert.equal(n,0n,label);
          assert.equal(regs[STOP],24n,label);
          assert.equal(regs[PC],pc,label);
          assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
          return {n,calls};
        }
        assert.equal(n,ref.run(steps),label);
        assert.deepEqual(regs,ref.cpu.frame,label);
        assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
        return {n,calls,moves,stop:regs[STOP]};
      }
      for(const options of [{},{alias:true,to:down?124:132},{alias:true,to:130},
          {object:true,to:down?4:0,steps:12n},{steps:6n}]) {
        const hot=run(options);
        assert.deepEqual(hot.calls,[]);
        assert.equal(hot.moves,0);
        assert.equal(hot.n,options.steps??24n);
      }
      for(let steps=1n;steps<6n;steps++)assert.deepEqual(run({steps}).calls,[]);
      const shared=run({lease:false}),missed=run({miss:true});
      assert(shared.moves);
      assert(missed.calls.length);
      // A partial hit still belongs to the ordinary path. It must
      // not perform a second per-operand lease lookup in this module.
      assert.equal(missed.moves,shared.moves);
      const denied=run({readOnly:true});
      assert.equal(denied.n,2n);
      assert.equal(denied.stop,8n);
      const edge=down?4:4088;
      const read=run({from:edge});
      assert.equal(read.n,12n);
      assert.equal(read.stop,7n);
      const store=run({to:edge});
      assert.equal(store.n,14n);
      assert.equal(store.stop,8n);
      if(!down)assert.equal(run({from:4092,wrap:true}).n,6n);
    }
  }
});

test("partial array walks keep dynamic reads, checked updates and ordered faults on both ISAs",()=>{
  const mod=modules[1][1],compiler=new Compiler(mod);
  const pc=0x400000n,frame=4096n,lock=32768n;
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const data=new DataView(memory.buffer),bytes=new Uint8Array(memory.buffer,8192,16384);
  const low=new Uint32Array(memory.buffer,65536,1<<20);
  const tags=new BigUint64Array(memory.buffer,Number(frame)+2048,192);
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  let page;
  const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:(a,p)=>page(a,p)};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const probes=[];
  env.probe=(f,tag)=>{probes.push(tag);return engine.cpuProbe(f,tag);};
  for(const wide of [false,true]) {
    // The first field selects a word from another array. The sum,
    // the later reload and both output fields may alias that array.
    const input=snippet("8b0b 0fbf044a 014304 8b7304 8937 894704 "+
      (wide?"4883c708 83ed01 75e6":"83c708 83ed01 75e7")+" cc");
    input.start=input.entry=pc;
    input.dataBase=0x700000n;
    const ref=paged(mod,input,{reference:true,longMode:wide,lock,versionedLocks:true});
    const delta=wide?0x100000000n:0n;
    const object=delta+0x21000n,source=delta+0x32000n,output=delta+0x43000n;
    compiler.load(input.bytes,pc,wide);
    const options={paged:true,relocate:true,shared:2,deopt:true,follow:false,hints:Uint32Array.of(0)};
    const baseline=compiler.measureNext();
    compiler.compile([pc],66n,{...options,tier:1,arrayWalks:true});
    assert.equal(baseline(performance.now()).arrayLoops,0);
    const measured=compiler.measureNext();
    const module=new WebAssembly.Module(compiler.compile([pc],66n,{...options,tier:2,arrayWalks:true}));
    assert.equal(measured(performance.now()).arrayLoops,1);
    // Use the same public PC set in both orders. A mid-loop entry
    // executes its suffix once, then returns to the complete header.
    const whole=compiler.measureNext();
    const plain=new WebAssembly.Module(compiler.compile([pc],66n,{
      ...options,tier:2,hints:undefined,follow:true,arrayWalks:true
    }));
    const normal=whole(performance.now());
    assert(normal.blocks>1);
    assert.equal(normal.arrayLoops,1);
    const splitEntries=[[0,2,12],[12,0,2]].map(starts=>{
      const report=compiler.measureNext();
      const result=new WebAssembly.Module(compiler.compile(starts.map(o=>pc+BigInt(o)),66n,{
        ...options,tier:2,hints:Uint32Array.from(starts),arrayWalks:true
      }));
      const metrics=report(performance.now());
      assert.equal(metrics.blocks,3);
      assert.equal(metrics.arrayLoops,1);
      return result;
    });
    function run({body=module,start=0,striped=false,lease=true,alias=false,revoke=false,readOnly=false,missing=false,offset=0,steps=36n,cross=false,split=false,saturated=false,next=false,cold=false}={}) {
      const label=[wide,start,striped,lease,alias,revoke,readOnly,missing,offset,steps,cross,split,saturated,next,cold].join("/");
      const frames=new Map([[object,8192n],[source,12288n],[output,alias?8192n:16384n]]);
      if(next)frames.set(output+4096n,20480n);
      else ref.space.unmap(output+4096n);
      bytes.fill(0);
      tags.fill(0n);
      data.setUint32(8192,1,true);
      data.setUint32(8196,split?2049:cross?2050:7,true);
      const stamp=saturated?0xfffffffffffffffen:0n;
      data.setBigUint64(Number(lock),stamp,true);
      data.setBigUint64(Number(lock)+64,stamp,true);
      data.setBigUint64(Number(lock)+128,stamp,true);
      data.setBigUint64(Number(lock)+192,stamp,true);
      probes.length=0;
      data.setInt16(split?12291:12290,-2,true);
      data.setInt16(12298,5,true);
      ref.data.set(bytes,8192);
      for(const [va,host] of frames) {
        const rights=readOnly && va===object?1:3;
        if(missing && va===source)ref.space.unmap(source);
        else ref.space.map(va,host,rights);
        const present=va!==source || (!missing && !revoke && !cold);
        if(present) {
          const at=Number(((va>>12n)^(va>>18n))&63n);
          tags[at]=va|BigInt(rights);
          tags[at+64]=host;
        }
        if(!wide)low[Number(va>>12n)]=present && rights===3?Number(host>>12n):0;
      }
      const calls=[];
      let dropped=false;
      page=(addr,access)=>{
        for (const index of [0,64,128,192])
          assert.equal(data.getBigUint64(Number(lock)+index,true)&1n,0n,label);
        calls.push([addr,access]);
        const va=addr&-4096n;
        if(va===source && missing)return -1n;
        if(va===source && cold) {
          const at=Number(((va>>12n)^(va>>18n))&63n);
          tags[at]=va|3n;
          tags[at+64]=frames.get(va);
          if(!wide)low[Number(va>>12n)]=3;
        }
        if(va===source && revoke) {
          // The read completes. The descriptor mapping has been
          // withdrawn before the next checked in-place update.
          env.leaseTags.value=0;
          tags.fill(0n);
          if(!wide)low[Number(object>>12n)]=0;
          dropped=true;
        }
        if(va===object && (dropped || (readOnly && access===2)))return -1n;
        return frames.get(va)??-1n;
      };
      regs.fill(0n);
      regs[PC]=pc+BigInt(start);
      if(start===2)regs[1]=1n;
      if(start===12){regs[6]=19n;regs[0]=23n;}
      regs[LOCK]=lock;
      regs[LOCK_MASK]=striped?192n:0n;
      regs[2]=source+(split?1n:0n);
      regs[3]=object;
      regs[5]=4n;
      regs[7]=output+BigInt(offset);
      writeFlags(regs,0xad7n);
      ref.cpu.frame.set(regs);
      env.leaseTags.value=lease?2048:0;
      const {f}=new WebAssembly.Instance(body,{env}).exports;
      let n=f(frame,pc,1n,0n,steps);
      let committed=0n;
      if(regs[STOP]===26n) {
        // Only the first trip and the following index load precede
        // a split word. A split pair of grouped stores in an ordinary
        // suffix leaves both uncommitted. Check both restart PCs.
        if(split) {
          assert.equal(n,10n,label);
          assert.equal(regs[PC],pc+2n,label);
          assert.equal(ref.run(n),n,label);
        } else {
          assert.equal(start,12,label);
          assert.equal(offset,4092,label);
          assert.equal(n,0n,label);
        }
        committed=n;
        assert.equal(regs[FAULT],pc+BigInt(start),label);
        regs[STOP]=regs[FAULT]=0n;
        assert.deepEqual(regs,ref.cpu.frame,label);
        assert.deepEqual(bytes,ref.data.subarray(8192,8192+bytes.length),label);
        const retry=paged(mod,input,{tier:0,longMode:wide,lock,versionedLocks:true});
        for(const [va,host] of frames) retry.space.map(va,host,3);
        retry.cpu.frame.set(regs);
        retry.data.set(bytes,8192);
        n+=retry.run(steps-n);
        regs.set(retry.cpu.frame);
        bytes.set(retry.data.subarray(8192,8192+bytes.length));
      }
      if(steps<9n) {
        assert.equal(n,0n,label);
        assert.equal(regs[STOP],24n,label);
        assert.equal(regs[PC],pc,label);
        assert.deepEqual(calls,[],label);
      } else {
        if(revoke) {
          assert(dropped,label);
          assert.equal(ref.run(2n),2n,label);
          ref.space.unmap(object);
          assert.equal(ref.run(steps-2n),0n,label);
          assert.equal(n,2n,label);
        } else assert.equal(n,committed+ref.run(steps-committed),label);
        assert.deepEqual(regs,ref.cpu.frame,label);
      }
      assert.deepEqual(bytes,ref.data.subarray(8192,24576),label);
      return {n,calls,stop:regs[STOP],stamp:data.getBigUint64(Number(lock),true)};
    }
    if(!wide) {
      for (const [body,start] of [[plain,0], [splitEntries[0],2], [splitEntries[1],12]]) {
        regs.fill(0n);
        regs[PC]=pc+BigInt(start);
        regs[DATA_BASES+3]=16n;
        const before=regs.slice();
        const {f}=new WebAssembly.Instance(body,{env}).exports;
        assert.equal(f(frame,pc,1n,0n,36n),0n);
        before[STOP]=25n;
        assert.deepEqual(regs,before);
      }
    }
    for(const body of [plain,...splitEntries]) {
      for(const lease of [true,false]) {
        assert.equal(run({body,lease}).n,36n);
        assert.equal(run({body,lease,steps:8n}).n,0n);
        assert.equal(run({body,lease,offset:4088}).n,13n);
        if(body===plain)continue;
        assert.equal(run({body,lease,start:2,steps:35n}).n,35n);
        assert.equal(run({body,lease,start:2,steps:35n,missing:true}).n,0n);
        assert.equal(run({body,lease,start:12,steps:32n}).n,32n);
        assert.equal(run({body,lease,start:12,steps:32n,offset:4092}).n,1n);
      }
    }
    for(let steps=1n;steps<=9n;steps++)run({steps});
    for(const options of [{},{alias:true},{alias:true,offset:2,steps:9n}]) {
      const result=run(options);
      assert.equal(result.n,options.steps??36n);
      assert.deepEqual(result.calls,[]);
    }
    for(const lease of [true,false]) {
      const r=run({lease});
      assert.equal(r.n,36n);
      assert.deepEqual(probes,[object|3n,output|2n,source|1n]);
      // A single stripe is shared by the update and both stores.
      // It must be published exactly once on return.
      assert.equal(r.stamp,lease?0n:2n);
      assert.deepEqual(r.calls,[]);
      // The first two stores change the index in the aliased object.
      // The following read must probe a new page and fault exactly there.
      assert.equal(run({lease,alias:true,cross:true}).n,10n);
      assert.equal(probes.at(-1),(source+4096n)|1n);
      // This time the first byte has the cached tag. The second byte
      // still needs a new page. A cached hit must check the full width.
      const straddled=run({lease,alias:true,split:true});
      assert.equal(straddled.n,10n);
      assert.equal(straddled.stop,7n);
      assert.deepEqual(probes,[object|3n,output|2n,source|1n]);
      // Warm a missing dynamic tag via one precise read. Do not
      // abandon every later trip just because this one needed help.
      const one=run({lease,cold:true,steps:9n});
      assert.equal(one.n,9n);
      assert.deepEqual(one.calls[0],[source+2n,1]);
      // A service can invalidate every pointer. The scalar update
      // may need a second lookup, but later trips must need none.
      const warmed=run({lease,cold:true});
      assert.equal(warmed.n,36n);
      assert.deepEqual(warmed.calls,one.calls);
      assert.deepEqual(probes,[object|3n,output|2n,source|1n,object|3n,output|2n,source|1n]);
      const following=(output+4096n)|2n;
      for(const offset of [4088,4092]) {
        const next=run({lease,next:true,offset});
        assert.equal(next.n,36n);
        assert.deepEqual(probes.slice(-3),[object|3n,following,source|1n]);
      }
      assert.equal(run({lease,next:true,offset:4088,steps:9n}).n,9n);
      assert(!probes.includes(following));
    }
    for(const body of [module,plain,...splitEntries]){
      // Physical frame 2 selects +128 and frame 4 selects +0.
      // The indexed source at +192 is read using a stable generation.
      for(const alias of [false,true]){
        const result=run({body,striped:true,lease:false,alias});
        assert.equal(result.n,36n);
        const scalar=body===plain;
        assert.equal(result.stamp,alias?0n:scalar?16n:8n);
        assert.equal(data.getBigUint64(Number(lock)+128,true),alias?(scalar?24n:2n):8n);
        assert.equal(data.getBigUint64(Number(lock)+192,true),0n);
      }
    }
    assert.equal(run({lease:false,saturated:true}).stamp,0xfffffffffffffffen);
    assert.equal(run({lease:false,revoke:true}).stop,8n);
    assert.equal(run({revoke:true}).stop,8n);
    assert.equal(run({readOnly:true}).n,2n);
    assert.equal(run({missing:true}).n,1n);
    // The first output and update commit before the second store
    // faults. An exhausted prefix may still finish one more update.
    assert.equal(run({offset:4092}).n,5n);
    assert.equal(run({offset:4088}).n,13n);
  }
});

test("Whole x87 function commits the selected return with every popped cell intact",()=>{
  // abs(*ecx - **(esp+4)) against a threshold. Only the longer
  // return multiplies by a double and updates a second stack word.
  const input=snippet("83ec08 8b44240c d901 d820 d91c24 d90424 d9e1 d94104 ded9 dfe0 f6c405 7b14"+
    " d901 dc4908 d95c2404 b801000000 83c408 c20400 31c0 83c408 c20400");
  input.start=input.entry=0x401000n;
  input.dataBase=0x400000n;
  const mod=modules[1][1],compiler=new Compiler(mod),pc=input.start;
  const frame=4096n,lock=32768n,stack=0x21000n,object=0x32000n,point=0x43000n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const tags=new BigUint64Array(memory.buffer,Number(frame)+2048,192);
  const data=new DataView(memory.buffer),bytes=new Uint8Array(memory.buffer,8192,12288);
  const ref=paged(mod,input,{reference:true,longMode:false,lock,versionedLocks:true});
  let page;
  const env={memory,version:()=>1n,tagOffset:2048,page:(a,p)=>page(a,p)};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  compiler.load(input.bytes,pc,false);
  function build(tier,fpFunctions) {
    const report=compiler.measureNext();
    const wasm=compiler.compile([pc],2n,{tier,paged:true,relocate:true,shared:2,deopt:true,fpFunctions});
    const metrics=report(performance.now());
    if(tier===2 && (fpFunctions===true || fpFunctions==="count")) {
      assert.equal(metrics.floatLeaves,1);
      assert.equal(metrics.leafExits,2);
      assert.equal(metrics.leafChecks,1);
      assert(metrics.forwardedLoads>=1);
    } else assert(!metrics.floatLeaves);
    return wasm;
  }
  for(const tier of [1,3])assert.deepEqual(build(tier,false),build(tier,true));
  // Caller-only policies must leave independent page compilations unchanged.
  for(const mode of ["loop","count-loop","local","count-local","retry","count-retry"])
    assert.deepEqual(build(2,false),build(2,mode));
  const counted=new WebAssembly.Module(build(2,"count")),timed=new WebAssembly.Module(build(2,true));
  assert(!WebAssembly.Module.exports(timed).some(e=>e.name==="q"));
  function run({body=counted,lease=false,mask=448n,budget=18n,alias=false,limit=4,
    ctrl=0x7fn,status=0x20n,tagsIn=0xffffn,value=3.25,other=-0.625,factor=0.5,conflict=false}={}) {
    const label=[lease,mask,budget,alias,limit,ctrl,status,tagsIn,value,other,factor,conflict].join("/");
    const frames=new Map([[stack,8192n],[object,12288n],[point,alias?8192n:16384n]]);
    regs.fill(0n);
    tags.fill(0n);
    bytes.fill(0x55);
    const stamps=new BigUint64Array(memory.buffer,Number(lock),64);
    stamps.fill(0n);
    data.setUint32(8192+32,0x51040,true);
    data.setUint32(8192+36,Number(point)+(alias?24:0),true);
    data.setFloat32(12288,value,true);
    data.setFloat32(12292,limit,true);
    data.setFloat64(12296,factor,true);
    data.setFloat32(alias?8192+24:16384,other,true);
    ref.data.set(bytes,8192);
    for(const [va,host] of frames) {
      ref.space.map(va,host,3);
      const at=Number(((va>>12n)^(va>>18n))&63n);
      tags[at]=va|3n;
      tags[at+64]=host;
    }
    page=addr=>frames.get(addr&-4096n)??-1n;
    let interrupted=false;
    env.probe=(f,tag)=>{
      if(conflict && !interrupted && (tag&-4096n)===point) {
        // Revoke the earlier pointer after it was followed. The
        // precise path must use the new argument and publish once.
        interrupted=true;
        data.setUint32(8192+36,Number(point)+4,true);
        data.setFloat32(16388,3,true);
        ref.data.set(bytes,8192);
        stamps[Number(128n&mask)/8]+=2n;
      }
      return engine.cpuProbe(f,tag);
    };
    env.leaseTags.value=lease?2048:0;
    regs[PC]=pc;
    regs[LOCK]=lock;
    regs[LOCK_MASK]=mask;
    regs[4]=stack+32n;
    regs[1]=object;
    regs[FCW]=ctrl;
    regs[FSW]=status;
    regs[FTW]=tagsIn;
    for(let j=0;j<16;++j)regs[ST+j]=BigInt(0x1110+j);
    regs[MXCSR]=0x1f80n;
    writeFlags(regs,0xad7n);
    ref.cpu.frame.set(regs);
    const {f,q}=new WebAssembly.Instance(body,{env}).exports;
    const n=f(frame,pc,1n,0n,budget);
    if(regs[STOP]===24n || regs[STOP]===26n || regs[STOP]===27n) {
      assert(n<budget,label);
      if(regs[STOP]!==24n)assert.equal(regs[FAULT],pc,label);
      regs[STOP]=regs[FAULT]=0n;
      if(n)assert.equal(ref.run(n),n,label);
      assert.deepEqual(regs,ref.cpu.frame,label);
      assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
      // Resume at the actual instruction, never at the owner of
      // the compiled entry if a precise prefix already retired.
      const retry=paged(mod,input,{tier:0,longMode:false,lock,versionedLocks:true});
      for(const [va,host] of frames)retry.space.map(va,host,3);
      retry.cpu.frame.set(regs);
      retry.data.set(bytes,8192);
      assert.equal(retry.run(budget-n),ref.run(budget-n),label);
      regs.set(retry.cpu.frame);
      bytes.set(retry.data.subarray(8192,20480));
    } else if(regs[STOP]===1n) {
      assert(n<budget,label);
      regs[STOP]=0n;
      assert.equal(ref.run(n),n,label);
    } else assert.equal(n,ref.run(budget),label+" stop "+regs[STOP]);
    assert.deepEqual(regs,ref.cpu.frame,label);
    assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
    assert.equal(interrupted,conflict);
    assert(stamps.every(v=>(v&1n)===0n));
    return {n,commits:q?.value};
  }
  for(const lease of [true,false])for(const mask of [0n,448n])for(const limit of [0,4]) {
    const count=limit?18n:15n;
    for(let budget=1n;budget<=count+1n;budget++) {
      const result=run({lease,mask,limit,budget});
      assert.equal(result.commits,budget<count?0n:1n);
      if(budget>=count)assert.equal(result.n,count);
    }
  }
  for(const opts of [{value:-0},{value:0,other:0},{value:2**-32},{value:2**24},
    {value:1,other:2**-30},{status:0x4720n},{limit:3.875},{factor:-0}])
    assert.equal(run(opts).commits,1n);
  for(const opts of [{ctrl:0x37fn},{ctrl:0x47fn},{ctrl:0x7en},{status:0n},{status:0x820n},{tagsIn:0x3fffn},
    {value:NaN},{value:Infinity},{value:2**-149},{value:2**-33},{value:2**25},
    {factor:0.1},{factor:NaN},{alias:true},{conflict:true}])
    assert.equal(run(opts).commits,0n);
  assert.equal(run({body:timed}).n,18n);
});

test("Region SSA loop commits whole trips or replays the original header before any effect",()=>{
  // Advance a 64-bit position, reload its upper dword, index a signed
  // sample and store a scaled float. The update can fault before the
  // sample. A later FP exception must preserve the completed update.
  const input=snippet("488b06 480107 8b4f04 410fbf044a 0f57c0 f30f2ac0 f30f59c1 f30f1103 4883c304 83ed01 75da cc");
  const mod=modules[1][1],compiler=new Compiler(mod),pc=input.start;
  const frame=4096n,lock=32768n,object=0x100021000n,source=0x100032000n,output=0x100043000n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const tags=new BigUint64Array(memory.buffer,Number(frame)+2048,192);
  const data=new DataView(memory.buffer),bytes=new Uint8Array(memory.buffer,8192,12288);
  let current=input;
  let ref=paged(mod,input,{reference:true,longMode:true,lock,versionedLocks:true});
  let page;
  const env={memory,version:()=>1n,tagOffset:2048,page:(a,p)=>page(a,p)};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  compiler.load(input.bytes,pc,true);
  function build(tier,loopBodies,packs=0,starts=[0]) {
    const report=compiler.measureNext();
    const wasm=compiler.compile(starts.map(s=>pc+BigInt(s)),2n,{tier,paged:true,relocate:true,shared:2,deopt:true,
      follow:false,hints:Uint32Array.from(starts),loopBodies});
    const metrics=report(performance.now());
    assert.equal(metrics.blocks,starts.length);
    assert.equal(metrics.loopBodies,Number(tier===2 && !!loopBodies));
    if(metrics.loopBodies) {
      assert(metrics.forwardedLoads>=1);
      assert.equal(metrics.loopPacks,packs);
    }
    return wasm;
  }
  for(const tier of [1,3])assert.deepEqual(build(tier,false),build(tier,true));
  const timed=new WebAssembly.Module(build(2,true)),counted=new WebAssembly.Module(build(2,"count"));
  assert(!WebAssembly.Module.exports(timed).some(e=>e.name==="q"));
  const shared=new WebAssembly.Module(build(2,"count-shared"));
  function run({body=counted,cost=11n,mask=0n,conflict=0,saturated=false,budget=33n,lease=true,alias=false,sampleAlias=false,readOnly=false,
    limit=3,missing=false,step=8n,shift=0n,offset=0n,revoke=false,ctrl=0x1fa0n,scale=0x38000000n,entry=0n}={}) {
    const label=[budget,lease,alias,sampleAlias,readOnly,missing,step,shift,offset,revoke,ctrl,scale].join("/");
    const frames=new Map([[object,8192n],[source,sampleAlias?8192n:12288n],[output,alias?8192n:16384n]]);
    if(step<0n)frames.set(object+step,20480n);
    regs.fill(0n);
    tags.fill(0n);
    bytes.fill(0);
    const stamps=new BigUint64Array(memory.buffer,Number(lock),64);
    stamps.fill(0n);
    if(saturated)stamps[0]=0xfffffffffffffffen;
    data.setBigUint64(20480,1n<<32n,true);
    ref.data.set(new Uint8Array(memory.buffer,20480,8),20480);
    data.setBigUint64(8200,1n<<32n,true);
    for (const [i,s] of [-32768,0,32767,-125,4097,-32768,13,-19,27].entries()) data.setInt16(12290+2*i,s,true);
    ref.data.set(bytes,8192);
    for (const [va,host] of frames) {
      if(missing && va===source) {
        ref.space.unmap(va);
        continue;
      }
      const rights=readOnly && va===object?1:3;
      ref.space.map(va,host,rights);
      if(revoke && va===source)continue;
      const at=Number(((va>>12n)^(va>>18n))&63n);
      tags[at]=va|BigInt(rights);
      tags[at+64]=host;
    }
    let dropped=false;
    page=(addr,kind)=>{
      const base=addr&-4096n;
      if(base===source && missing)return -1n;
      if(base===source && revoke) {
        dropped=true;
        env.leaseTags.value=0;
        tags.fill(0n);
      }
      if(base===object && readOnly && kind===2)return -1n;
      return frames.get(base)??-1n;
    };
    // A writer publishes after the first reads and before commit.
    // Change the data too, so replaying stale operands would be visible.
    let interrupted=false,probes=0;
    env.probe=(f,tag)=>{
      ++probes;
      if(conflict && !interrupted && (tag&-4096n)===source) {
        interrupted=true;
        const at=conflict===2?16384:conflict===3?20480:8192;
        if(conflict!==2) {
          data.setBigUint64(at,2n<<32n,true);
          ref.data.set(new Uint8Array(memory.buffer,at,8),at);
        }
        const hash=((at>>>6)^(at>>>14))&Number(mask);
        stamps[hash/8]+=2n;
      }
      return engine.cpuProbe(f,tag);
    };
    env.leaseTags.value=lease?2048:0;
    regs[PC]=pc+entry;
    regs[LOCK]=lock;
    regs[LOCK_MASK]=mask;
    regs[7]=object;
    regs[6]=object+step;
    regs[10]=source+shift;
    regs[3]=output+offset;
    regs[5]=BigInt(limit);
    regs[XMM]=regs[XMM+1]=0xffffffffffffffffn;
    regs[XMM+2]=0x1234567800000000n|scale;
    regs[XMM+3]=0x8877665544332211n;
    regs[MXCSR]=ctrl;
    writeFlags(regs,0xad7n);
    ref.cpu.frame.set(regs);
    const {f,q}=new WebAssembly.Instance(body,{env}).exports;
    const n=f(frame,pc,1n,0n,budget);
    if(regs[STOP]===26n) {
      // A short access returns the block owner, then Tier 0 resumes
      // at the actual store. Compare the prefix before the page fault.
      assert.equal(regs[FAULT],pc);
      regs[STOP]=regs[FAULT]=0n;
      assert.equal(ref.run(n),n);
      assert.deepEqual(regs,ref.cpu.frame,label);
      assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
      const next=paged(mod,current,{tier:0,longMode:true,lock,versionedLocks:true});
      for(const [va,host] of frames)next.space.map(va,host,3);
      next.data.set(new Uint8Array(memory.buffer,8192,16384),8192);
      next.cpu.frame.set(regs);
      assert.equal(next.run(budget-n),ref.run(budget-n));
      assert.equal(next.stop(),8);
      assert.equal(next.cpu.frame[FAULT],regs[3]);
      regs.set(next.cpu.frame);
      bytes.set(next.data.subarray(8192,20480));
    } else if(regs[STOP]===24n) {
      assert.equal(n,budget/cost*cost,label);
      assert.equal(regs[PC],pc,label);
      regs[STOP]=0n;
      if(n)assert.equal(ref.run(n),n,label);
    } else if(regs[STOP]===1n) {
      assert(n<budget,label);
      // The terminal INT3 is outside the single compiled header.
      regs[STOP]=0n;
      assert.equal(n,cost*BigInt(limit),label);
      assert.equal(regs[PC],pc+BigInt(current.bytes.length-1),label);
      assert.equal(ref.run(n),n,label);
    } else assert.equal(n,ref.run(budget),label);
    assert.deepEqual(regs,ref.cpu.frame,label);
    assert.deepEqual(bytes,ref.data.subarray(8192,20480),label);
    if(revoke)assert(dropped,label);
    assert.equal(interrupted,!!conflict);
    assert(stamps.every(v=>(v&1n)===0n));
    return {n,trips:q?.value,probes,stamps:Array.from(stamps)};
  }
  const striped={body:shared,lease:false,mask:448n,step:-4096n};
  for(const mask of [0n,64n,128n,448n])for(let budget=1n;budget<=33n;budget++)
    assert.equal(run({...striped,budget,mask}).trips,budget/11n);
  assert.equal(run({...striped,lease:true}).trips,3n);
  for(const conflict of [1,2,3]) {
    const first=run({...striped,budget:11n,conflict});
    assert.equal(first.trips,0n);
    assert.equal(run({...striped,conflict}).trips,2n);
    // Losing the second lock or a read-only generation must also
    // restore the first stamp, without a phantom write.
    assert.deepEqual(first.stamps,run({...striped,budget:11n}).stamps.map((v,i)=>
      v+(i===[0,16,32,40][conflict]?2n:0n)));
  }
  assert.equal(run({...striped,mask:0n,saturated:true}).trips,0n);
  // With step on a different page only the first two output words overlap the accumulator.
  assert.equal(run({...striped,alias:true}).trips,1n);
  for(const options of [{sampleAlias:true},{missing:true},{readOnly:true},{revoke:true},
      {ctrl:0x3fa0n},{scale:0x7f800001n}])assert.equal(run({...striped,...options}).trips,0n,Object.keys(options).join());
  assert.equal(run({...striped,offset:4092n}).trips,1n);
  assert.equal(run({...striped,shift:4092n}).trips,1n);
  const windowed=new WebAssembly.Module(build(2,"count-window"));
  const tiled={...striped,body:windowed};
  // A public label can also enter after the first load or at the
  // scalar store. Start with that suffix, then run two whole trips.
  for(const starts of [[0,3,25],[25,0,3]]) {
    const body=new WebAssembly.Module(build(2,"count-window",0,starts));
    for(const lease of [false,true]) {
      const split={...tiled,body,lease};
      for(let budget=1n;budget<=33n;budget++)
        assert.equal(run({...split,budget}).trips,budget/11n);
      for(const [entry,suffix] of [[3n,10n],[25n,4n]]) {
        const budget=suffix+22n;
        const {n,trips}=run({...split,entry,budget});
        assert.equal(n,budget);
        assert.equal(trips,2n);
      }
      assert.equal(run({...split,offset:4092n}).trips,1n);
      assert.equal(run({...split,shift:4090n}).trips,2n);
    }
    for(const conflict of [1,2,3])
      assert.equal(run({...tiled,body,conflict}).trips,2n);
  }
  // The first trip validates four pages. Reuse only their verified
  // byte intervals, even when every page shares the same lock.
  for(const mask of [0n,64n,128n,448n])for(let budget=1n;budget<=33n;budget++){
    const {trips,probes}=run({...tiled,budget,mask});
    assert.equal(trips,budget/11n);
    assert.equal(probes,budget<11n?0:4);
  }
  const once=run(tiled),regular=run(striped);
  assert.equal(once.probes,4);
  assert.equal(regular.probes,12);
  assert.equal(once.stamps[16],2n);
  assert.equal(once.stamps[32],2n);
  assert.equal(regular.stamps[16],6n);
  for(const conflict of [1,2,3]) {
    const resumed=run({...tiled,conflict});
    assert.equal(resumed.trips,2n);
    assert.equal(resumed.probes,8);
  }
  // A newly aliased moving output can hit a fixed span on the next
  // lap. It is never legal to extrapolate disjointness on this page.
  assert.equal(run({...tiled,alias:true}).trips,1n);
  assert.equal(run({...tiled,alias:true,step:16n,offset:12n}).trips,1n);
  for(const fault of [{offset:4092n},{shift:4092n}]) assert.equal(run({...tiled,...fault}).trips,1n);
  assert.equal(run({...tiled,shift:4090n}).trips,2n);
  assert.equal(run({...tiled,offset:4088n}).trips,2n);
  for(const limit of [92,93,94,185,186,187]) {
    const span={...tiled,limit,budget:11n*BigInt(limit)};
    const {trips,probes,stamps}=run(span);
    assert.equal(trips,BigInt(limit));
    assert.equal(probes,4*Math.ceil(limit/93));
    assert.equal(stamps[16],2n*BigInt(Math.ceil(limit/93)));
    const privateRun=run({...span,lease:true});
    assert.equal(privateRun.probes,4);
    assert.equal(privateRun.stamps[16],0n);
  }
  assert.equal(run({body:timed}).n,33n);
  for(let budget=1n;budget<=33n;budget++)
    assert.equal(run({budget}).trips,budget/11n);
  for(const options of [{lease:false},{alias:true},{sampleAlias:true},{step:4n},{readOnly:true},
    {missing:true},{revoke:true},{ctrl:0x3fa0n},{ctrl:0x1f80n},{ctrl:0x1f00n,scale:0x7f800001n},
    {scale:1n},{scale:0x80000000n},{scale:0x7f800000n},{scale:0x40800001n},{scale:0x2dffffffn}])
    assert.equal(run(options).trips,0n,JSON.stringify(options,(_,x)=>typeof x==="bigint"?String(x):x));
  for(const scale of [0x2e000000n,0x40800000n,0xc0800000n])
    assert.equal(run({scale}).trips,3n);
  assert.equal(run({offset:4092n}).trips,1n);
  assert.equal(run({shift:4092n}).trips,1n);
  // Keep the original step and forward the updated accumulator
  // only inside the lifetime of the checked pages and versions.
  for(const variant of ["fields","carry"]){
    const body=new WebAssembly.Module(build(2,"count-"+variant));
    for(const lease of [false,true]){
      const withCells={...tiled,body,lease};
      for(let budget=1n;budget<=34n;budget++)
        assert.equal(run({...withCells,budget}).trips,budget/11n);
      for(const fault of [{offset:4092n},{shift:4092n},{alias:true}])
        assert.equal(run({...withCells,...fault}).trips,1n);
      for(const limit of [92,93,94,187])
        assert.equal(run({...withCells,limit,budget:11n*BigInt(limit)}).trips,BigInt(limit));
    }
    for(const conflict of [1,2,3])
      assert.equal(run({...tiled,body,conflict}).trips,2n);
    assert.equal(run({...tiled,body,step:4n}).trips,0n);
  }
  // The same proof must stop at byte zero on a reverse walk. Use
  // the actual flag-setting SUB, including its effect on flags.
  const backwards=snippet("488b06 480107 8b4f04 410fbf044a 0f57c0 f30f2ac0 f30f59c1 f30f1103 4883eb04 83ed01 75da cc");
  current=backwards;
  ref=paged(mod,backwards,{reference:true,longMode:true,lock,versionedLocks:true});
  compiler.load(backwards.bytes,pc,true);
  const reverse=new WebAssembly.Module(build(2,"count-window"));
  for(const lease of [false,true])for(const offset of [0n,1n,3n,4n,5n,8n,4092n]) {
    const res=run({...tiled,body:reverse,lease,offset});
    assert.equal(res.trips,offset<8n?1n+offset/4n:3n);
  }
  // Each lane uses its own checked signed sample and a shared scale.
  // Only a complete group may widen its stores. The final XMM0 lane
  // is visible after the trip, even when its store was vectorized.
  const byte=x=>(x&255).toString(16).padStart(2,"0");
  for(const lanes of [3,4,5]){
    let hex="488b06"+"480107"+"8b4f04";
    for(let i=0;i<lanes;i++)
      hex+="410fbf444a"+byte(2*i)+"0f57c0f30f2ac0f30f59c1f30f1143"+byte(4*i);
    hex+="4883c3"+byte(4*lanes)+"83ed01";
    assert(hex.length/2+2<=128);
    current=snippet(hex+"75"+byte(-hex.length/2-2)+"cc");
    ref=paged(mod,current,{reference:true,longMode:true,lock,versionedLocks:true});
    compiler.load(current.bytes,pc,true);
    const cost=BigInt(6+5*lanes);
    const packs=Number(lanes>=4);
    const plain=build(2,"count-window");
    const vector=build(2,"count-slp",packs);
    if(!packs)assert.deepEqual(vector,plain);
    for(const code of [vector,build(2,"count-slp-carry",packs)]){
      for(const lease of [false,true]){
        const opts={...tiled,body:new WebAssembly.Module(code),cost,budget:cost*3n,lease};
        for(let budget=1n;budget<=3n*cost+1n;budget++)
          assert.equal(run({...opts,budget}).trips,budget/cost);
        for(const scale of [0xc0800000n,0x3f000001n,0x2e000000n])
          assert.equal(run({...opts,scale,offset:1n}).trips,3n);
        for(const fail of [{sampleAlias:true},{ctrl:0x1f80n},{scale:0x7fc00000n},
            {scale:0x7f800000n},{scale:0x80000000n},{scale:1n}])
          assert.equal(run({...opts,...fail}).trips,0n);
        assert.equal(run({...opts,offset:4096n-4n*BigInt(lanes)}).trips,1n);
        assert.equal(run({...opts,shift:4094n-2n*BigInt(lanes)}).trips,1n);
        if(!lease)for(const conflict of [1,2,3])
          assert.equal(run({...opts,conflict}).trips,2n);
      }
    }
  }
});

test("private array walks retain a completed store before a trapping SSE instruction",()=>{
  const mod=modules[1][1],compiler=new Compiler(mod);
  const input=snippet("8b06 ffc0 8906 f30f5803 4883c604 ebf0");
  compiler.load(input.bytes,input.start);
  const frame=4096n,lock=32768n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const tags=new BigUint64Array(memory.buffer,Number(frame)+2048,192);
  const data=new Uint32Array(memory.buffer,8192,2048);
  const p=0x21000n,q=0x31000n;
  const ref=paged(mod,input,{reference:true,lock,versionedLocks:true});
  ref.space.map(p,8192n,3);
  ref.space.map(q,12288n,1);
  const calls=[];
  let revoke=false;
  const env={memory,version:()=>1n,tagOffset:2048,page:(a,access)=>{
    calls.push([a,access]);
    if(revoke)return -1n;
    return a===p?(access===2?8193n:8192n):12288n;
  }};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  // Revoke after the final memory operation without changing the
  // numeric result. The next backedge cannot reuse the old pointer.
  env.fp=(...args)=>{
    const result=engine.fp(...args);
    if(revoke) {
      env.leaseTags.value=0;
      tags.fill(0n); // Unmapping also invalidates ordinary translations.
    }
    return result;
  };
  for(const tier of [1,2,3]) {
    const measured=compiler.measureNext();
    const module=new WebAssembly.Module(compiler.compile([input.entry],2n,{tier,paged:true,
      arrayWalks:true,relocate:true,deopt:true,shared:2,follow:false,hints:Uint32Array.of(0)}));
    assert.equal(measured(performance.now()).arrayLoops,1);
    const {f}=new WebAssembly.Instance(module,{env}).exports;
    for(const [readable,drop] of [[true,false],[false,false],[true,true]]) {
      revoke=drop;
      calls.length=0;
      regs.fill(0n);
      regs[PC]=input.entry;
      regs[LOCK]=lock;
      regs[MXCSR]=drop?0x1f80n:0x1f00n;
      regs[3]=q;
      regs[6]=p;
      writeFlags(regs,0xad7n);
      data.fill(0);
      data[0]=41;
      data[1024]=0x7f800001;
      tags[33]=p|(readable?3n:2n);
      tags[49]=q|1n;
      tags[33+64]=readable?8192n:8193n;
      tags[49+64]=12288n;
      env.leaseTags.value=2048;
      ref.cpu.frame.set(regs);
      const reference=new Uint32Array(ref.data.buffer,8192,2048);
      reference.set(data);
      const count=f(frame,input.start,1n,0n,12n);
      assert.equal(data[0],42);
      if(drop) {
        assert.equal(count,6n);
        assert.equal(regs[PC],input.entry);
        assert.equal(regs[STOP],7n);
        assert.equal(env.leaseTags.value,0);
        assert.equal(ref.run(6n),6n);
        ref.space.unmap(p);
        assert.equal(ref.run(6n),0n);
        assert.deepEqual(regs,ref.cpu.frame);
        assert.deepEqual(data,reference);
        ref.space.map(p,8192n,3);
        continue;
      }
      assert.equal(count,3n);
      assert.equal(regs[PC],input.entry+6n);
      if(readable) {
        assert.deepEqual(calls,[]);
        assert.equal(regs[STOP],19n);
        assert.equal(count,ref.run(12n));
        assert.deepEqual(regs,ref.cpu.frame);
        assert.deepEqual(data,reference);
      } else {
        // A write-only tag cannot certify the first read. The regular
        // translation reports an executable alias on the store.
        assert.ok(calls.length);
        assert.equal(regs[STOP],9n);
      }
    }
  }
});

test("private array walks release an incoming store before using shared moves",()=>{
  // Two forward edges into a self loop. The middle block can leave
  // the source page locked after initializing its first word.
  const input=snippet("eb00 8907 eb0a "+"cc".repeat(10)+" 8b0416 0303 8906 4883c604 483b7308 72ef cc");
  const mod=modules[1][1],compiler=new Compiler(mod);
  const frame=4096n,lock=32768n,src=0x21000n,dst=0x31000n,base=0x12000n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const data=new DataView(memory.buffer),stamp=new BigUint64Array(memory.buffer,Number(lock),1);
  const frames=new Map([[src,8192n],[dst,12288n],[base,16384n]]);
  let fail=false;
  const env={memory,version:()=>1n,tagOffset:2048,page:(a,access)=>{
    if(fail && a>=dst && access===2)return -1n;
    return frames.get(a&-4096n)??-1n;
  }};
  const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  let calls=0;
  for(const name of ["m2","m3","m6"])env[name]=(...args)=>{
    assert.equal(stamp[0]&1n,0n,"stripe is public at "+name);
    ++calls;
    return engine[name](...args);
  };
  const ref=paged(mod,input,{reference:true,lock,versionedLocks:true});
  compiler.load(input.bytes,input.start);
  for(const tier of [1,2,3]) {
    const starts=[0,2,16],measure=compiler.measureNext();
    const module=new WebAssembly.Module(compiler.compile(starts.map(v=>input.entry+BigInt(v)),2n,
      {paged:true,tier,deopt:true,shared:2,follow:false,arrayWalks:true,relocate:true,hints:Uint32Array.from(starts)}));
    assert.equal(measure(performance.now()).arrayLoops,1);
    const {f}=new WebAssembly.Instance(module,{env}).exports;
    for(fail of [false,true]) {
      for(const [va,host] of frames)ref.space.map(va,host,fail && va===dst?1:3);
      new Uint8Array(memory.buffer,8192,12288).fill(0);
      data.setUint32(8196,31,true);
      data.setUint32(16384,7,true);
      data.setBigUint64(16392,dst+8n,true);
      regs.fill(0n);
      regs[PC]=input.entry;
      regs[LOCK]=lock;
      regs[0]=19n;
      regs[2]=BigInt.asUintN(64,src-dst);
      regs[3]=base;
      regs[6]=dst;
      regs[7]=src;
      env.leaseTags.value=0;
      ref.cpu.frame.set(regs);
      const bytes=new Uint8Array(memory.buffer,8192,12288);
      ref.data.set(bytes,8192);
      calls=0;
      const n=f(frame,input.start,1n,0n,15n);
      assert.equal(stamp[0]&1n,0n);
      assert(calls>0);
      assert.equal(n,fail?5n:15n);
      assert.equal(n,ref.run(15n));
      assert.deepEqual(regs,ref.cpu.frame);
      assert.deepEqual(bytes,ref.data.subarray(8192,20480));
    }
  }
});

test("PE32 x87 windows validate all ranges without reordering reads, stores or a late exit",()=>{
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,64,96,128], code=Buffer.alloc(160,0xcc);
  // D[0]=A[0]+B[1], D[1]=A[1]+B[0], D[2]=D[0]-D[1].
  // D may overlap A under another virtual address.
  code.write("d903d84604d91fd94304d806d95f04d907d86704d95f08eb02",0,"hex");
  for(const pos of starts.slice(1))code.write("90eb02",pos,"hex");
  compiler.load(code,pc,false);
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,shared:true,address:"i64"});
  const table=new Uint32Array(memory.buffer,65536,1<<20), data=new DataView(memory.buffer);
  const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const env={memory,version:()=>1n,tagOffset:2048,lowPages:65536n,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const a=0x20000n, b=0x35000n, out=0x45000n;
  for(const tier of [1,2]){
    const report=compiler.measureNext();
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),66n,{
      paged:true,tier,relocate:true,shared:2,deopt:true,follow:false,hints:Uint32Array.from(starts),
    }));
    const metrics=report(performance.now());
    assert.equal(metrics.singleSteps,9);
    assert.equal(metrics.singleReadsSaved,3);
    preparePulmuEntry(module);
    function run({src=a,delta=4,alias=true,lease=true,miss=0n,drop=false,fault=0n,
        codeWrite=0n,denormal=false,budget=10n}={}) {
      const dest=out+BigInt(delta), calls=[];
      const page=addr=>Number(addr>>12n);
      const second=(src+4n)&0xffffffffn;
      const frames=new Map([[page(src),2],[page(b),5],[page(out),alias?2:7]]);
      if(page(second)!==page(src))frames.set(page(second),6);
      const pos=addr=>frames.get(page(addr))*4096+Number(addr&4095n);
      for(const [n,f] of frames)table[n]=f;
      if(miss)table[page(miss)]=0;
      new Uint8Array(memory.buffer,8192,24576).fill(0);
      data.setFloat32(pos(src),1.25,true);
      if(denormal)data.setUint32(pos(src),1,true);
      data.setFloat32(pos(second),1,true);
      data.setFloat32(pos(b),3.5,true);
      data.setFloat32(pos(b+4n),2.5,true);
      env.m2=(_frame,addr)=>{
        calls.push(["r",addr]);
        if(drop)env.leaseTags.value=0;
        return addr===fault && fault!==0n ? [addr,7n] : [BigInt(data.getUint32(pos(addr),true)),0n];
      };
      env.m6=(_frame,addr,value)=>{
        calls.push(["w",addr]);
        if(addr===fault && fault!==0n)return [addr,8n];
        data.setUint32(pos(addr),Number(value&0xffffffffn),true);
        return [addr===codeWrite?1n:0n,0n];
      };
      const {f}=new WebAssembly.Instance(module,{env}).exports;
      regs.fill(0n);
      regs[PC]=pc;
      regs[LOCK]=32768n;
      regs[3]=src;
      regs[6]=b;
      regs[7]=dest;
      regs[FCW]=0x7fn;
      regs[FSW]=32n;
      regs[FTW]=65535n;
      env.leaseTags.value=lease?2048:0;
      const retired=f(frame,pc,1n,0n,budget);
      const words=[0n,4n,8n].map(d=>data.getFloat32(pos(dest+d),true));
      return {retired,regs:regs.slice(),words,calls};
    }
    for(const options of [{},{alias:false},{delta:2},{delta:0},{budget:4n},{denormal:true}]){
      const cold=run({...options,lease:false}), hot=run(options);
      assert.deepEqual(hot.calls,[]);
      assert.deepEqual(hot.regs,cold.regs);
      assert.deepEqual(hot.words,cold.words);
      assert.equal(hot.retired,cold.retired);
    }
    const ok=run();
    assert.equal(ok.retired,10n);
    assert.equal(ok.regs[FDP],out+12n);
    assert.deepEqual(ok.words,[3.75,7.25,-3.5]);
    const denied=run({miss:out,drop:true,fault:out+8n});
    assert.equal(denied.retired,3n);
    assert.equal(denied.regs[STOP],26n);
    assert.equal(denied.regs[PC],pc+7n);
    assert.equal(denied.regs[FIP],pc+5n);
    assert.equal(denied.regs[FDP],out+4n);
    assert.deepEqual(denied.calls,[["r",a],["r",b+4n],["w",out+4n],["r",a+4n],["r",b],["w",out+8n]]);
    assert.deepEqual(denied.words,[3.75,0,0]);
    const changed=run({miss:out,codeWrite:out+4n});
    assert.equal(changed.regs[STOP],9n);
    assert.equal(changed.retired,3n);
    assert.equal(changed.calls.length,3);
    const early=run({miss:b,denormal:true,fault:b+4n});
    assert.equal(early.retired,0n);
    assert.equal(early.regs[STOP],27n);
    assert.deepEqual(early.calls,[["r",a]]);
    for(const src of [a+4092n,0xfffffffcn]){
      const r=run({src,alias:false});
      assert.equal(r.retired,10n);
      assert.deepEqual(r.calls[3],["r",(src+4n)&0xffffffffn]);
      assert.deepEqual(r.words,[3.75,4.5,-0.75]);
    }
  }
});

test("successive PE32 x87 blocks prove their own stack even when the second probe fails",()=>{
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const bytes=Buffer.alloc(256,0xcc), starts=[0,48,80,128];
  function branch(offset,code,dst) {
    const n=bytes.write(code,offset,"hex");
    bytes[offset+n]=0xeb;
    bytes.writeInt8(dst-offset-n-2,offset+n+1);
  }
  // Reserve 16 bytes, store abs(A), use that slot in B-abs(A), undo
  // the reservation. A new incoming stack may split before A.
  const compute="83ec10d9442410d9e1d95c240cd9442414d864240cd95c240883c410";
  branch(0,compute,48);
  branch(48,"89f4",80);  // mov esp,esi
  branch(80,compute,128);
  branch(128,"90",160);
  compiler.load(bytes,pc,false);
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,shared:true,address:"i64"});
  const table=new Uint32Array(memory.buffer,65536,1<<20),view=new DataView(memory.buffer);
  const base=0x20000n, first=base+96n, frame=4096n, regs=new BigUint64Array(memory.buffer,4096,128);
  const env={memory,version:()=>1n,tagOffset:2048,lowPages:65536n,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const data=new Uint8Array(memory.buffer,8192,8192);
  for(const tier of [1,2]) {
    const report=compiler.measureNext();
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),66n,{
      paged:true,tier,relocate:true,shared:2,deopt:true,follow:false,hints:Uint32Array.from(starts),
    }));
    assert.equal(report(performance.now()).singleSteps,12);
    preparePulmuEntry(module);
    function run(sp,lease,missing,budget=20n,start=0){
      const pos=a=>8192+Number(a-base);
      data.fill(0);
      table[32]=2;
      table[33]=missing?0:3;
      view.setFloat32(pos(first),-2.5,true);
      view.setFloat32(pos(first+4n),3.5,true);
      view.setFloat32(pos(sp),-1,true);
      view.setFloat32(pos(sp+4n),7,true);
      const calls=[];
      env.m2=(_frame,addr)=>{
        calls.push(["r",addr]);
        return [BigInt(view.getUint32(pos(addr),true)),0n];
      };
      env.m6=(_frame,addr,value)=>{
        calls.push(["w",addr]);
        view.setUint32(pos(addr),Number(value&0xffffffffn),true);
        return [0n,0n];
      };
      const {f}=new WebAssembly.Instance(module,{env}).exports;
      regs.fill(0n);
      regs[PC]=pc+BigInt(start);
      regs[LOCK]=32768n;
      regs[4]=start?sp:first;
      regs[6]=sp;
      regs[FCW]=0x7fn;
      regs[FSW]=(3n<<11n)|32n;
      regs[FTW]=65535n;
      env.leaseTags.value=lease?2048:0;
      const retired=f(frame,pc,1n,0n,budget);
      const answer=p=>[view.getFloat32(pos(p)-4,true),view.getFloat32(pos(p)-8,true)];
      return {retired,regs:regs.slice(),data:data.slice(),calls,left:answer(first),right:answer(sp)};
    }
    for(const [sp,missing] of [[base+4232n,false],[base+4232n,true],[base+4096n,false]]){
      for(const [budget,start] of [[8n,0],[11n,0],[13n,0],[20n,0],[9n,80]]) {
        const cold=run(sp,false,missing,budget,start), hot=run(sp,true,missing,budget,start);
        const key=[tier,sp,missing,budget,start].join("/");
        assert.equal(hot.retired,cold.retired,key);
        assert.deepEqual(hot.regs,cold.regs,key);
        assert.deepEqual(hot.data,cold.data,key);
        if(budget===20n){
          assert.deepEqual(hot.left,[2.5,1],key);
          assert.deepEqual(hot.right,[1,6],key);
          assert.equal(hot.regs[4],sp,key);
          if(missing)assert(hot.calls.some(([,addr])=>addr===sp),key);
          else if(sp>base+4096n)assert.equal(hot.calls.length,0,key);
        }
      }
    }
  }
});

test("PE32 fields and stack words revalidate the incoming address and lease at joins", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const code=Buffer.alloc(256,0xcc),starts=[0,6,32,64,96,128,160,192,224];
  // The fallthrough replaces EBX. The other edge keeps its incoming
  // value. Both then store at +4 and read at +8 on the selected page.
  code.write("8b0385f6741a",0,"hex");
  code.write("89fbeb16",6,"hex");
  code.write("8943048b5308eb18",32,"hex");
  code.write("8b4b0ceb1b",64,"hex");
  code.write("894b10eb1b",96,"hex");
  // A missing page in the middle can enter the host and relinquish
  // the mapping lease before a store to the original object.
  code.write("8b03eb1c",128,"hex");
  code.write("8b16eb1c",160,"hex");
  code.write("894304eb1b",192,"hex");
  // The first and the last dword need independent range proofs.
  code.write("8b04248b54240489542408eb00",224,"hex");
  compiler.load(code,pc,false);
  const wasm=compiler.compile(starts.map(n=>pc+BigInt(n)),66n,{tier:1,paged:true,relocate:true,
    deopt:true,shared:2,follow:false,hints:Uint32Array.from(starts)});
  const module=new WebAssembly.Module(wasm);
  preparePulmuEntry(module);
  assert(WebAssembly.Module.imports(module).some(i=>i.name==="lowPages"));
  const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
  const frame=4096n,regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const index=new Uint32Array(memory.buffer,65536,1<<20),data=new DataView(memory.buffer);
  const env={memory,version:()=>1n,tagOffset:2048,lowPages:65536n,page:()=>-1n};
  bindEngine(Compiler.execution(mod),env,{shared:2,frame});
  const calls=[],a=0x20000n,b=0x35000n;
  env.m2=(_f,address)=>{
    calls.push(["read",address]);
    if (address===0x70000n) {
      env.leaseTags.value=0;
      return [99n,0n];
    }
    return [address,7n];
  };
  env.m6=(_f,address)=>{calls.push(["write",address]);return [address,8n]};
  const {f}=new WebAssembly.Instance(module,{env}).exports;
  const base=8192,dest=20480;
  function start(offset=0,src=a) {
    calls.length=0;
    env.leaseTags.value=2048;
    regs.fill(0n);
    regs[PC]=pc+BigInt(offset);
    regs[LOCK]=12288n;
    regs[3]=src;
    regs[4]=src;
    regs[7]=b;
    index[0]=index[0xfffff]=index[Number(a>>12n)]=2;
    index[Number(b>>12n)]=5;
    for(const p of [base,dest]) {
      data.setUint32(p,p+42,true);
      for(const v of [4,8,12,16])data.setUint32(p+v,p+v,true);
    }
  }
  const run=n=>f(frame,pc,1n,0n,BigInt(n));
  for(const alternate of [false,true]) {
    start();
    regs[6]=BigInt(alternate);
    const n=alternate?12:10;
    assert.equal(run(n),BigInt(n));
    assert.equal(regs[PC],pc+128n);
    assert.deepEqual(calls,[]);
    const owner=alternate?dest:base,other=alternate?base:dest;
    assert.equal(data.getUint32(owner+4,true),base+42);
    assert.equal(data.getUint32(other+4,true),other+4);
    assert.equal(regs[2],BigInt(owner+8));
    assert.equal(data.getUint32(owner+16,true),owner+12);
  }
  // A different mapping at the same address on a later entry must win.
  start(32);
  index[Number(a>>12n)]=5;
  regs[0]=123n;
  assert.equal(run(3),3n);
  assert.equal(regs[2],BigInt(dest+8));
  assert.equal(data.getUint32(dest+4,true),123);
  start(128);
  regs[6]=0x70000n;
  assert.equal(run(6),4n);
  assert.equal(regs[PC],pc+192n);
  assert.equal(regs[STOP],8n);
  assert.equal(data.getUint32(base+4,true),base+4);
  assert.deepEqual(calls,[["read",0x70000n],["write",a+4n]]);
  for (const p of [0n,a,0xfffff000n]) {
    start(224,p+4086n);
    assert.equal(run(4),2n);
    assert.equal(regs[PC],pc+231n);
    assert.deepEqual(calls,[["write",p+4094n]]);
    start(224,p+4088n);
    index[Number((p+4096n)>>12n)&0xfffff]=5;
    assert.equal(run(4),4n);
    assert.equal(data.getUint32(dest,true),data.getUint32(base+4092,true));
    assert.deepEqual(calls,[]);
  }
});

test("PE32 invariant stack and object ranges preserve split and individual mapping decisions", () => {
  const mod=modules[1][1], pc=0x410000n;
  for(const reg of [3,4]) {
    const compiler=new Compiler(mod);
    const input=Buffer.alloc(224,0xcc),labels=[0,32,64,96,128,160,192];
    const operand=(dest,d)=>Buffer.from([0x40|(dest<<3)|reg,...reg===4?[0x24]:[],d&255]);
    function item(at,op,index,d) {
      const bytes=Buffer.from([op,...operand(index,d)]);
      bytes.copy(input,at);
      input[at+bytes.length]=0xeb;
      input[at+bytes.length+1]=30-bytes.length;
    }
    // Reads and writes use the same unchanged base but can also be
    // entered independently. The first displacement is negative.
    item(0,0x8b,0,-4);
    item(32,0x89,0,4);
    item(64,0x8b,2,8);
    item(96,0x89,2,12);
    item(128,0x8b,1,0);
    input.write("8b16eb1c",160,"hex");
    item(192,0x89,1,16);
    compiler.load(input,pc,false);
    const blob=compiler.compile(labels.map(k=>pc+BigInt(k)),66n,{
      tier:1,paged:true,relocate:true,deopt:true,shared:2,follow:false,hints:Uint32Array.from(labels),
    });
    const body=new WebAssembly.Module(blob);
    preparePulmuEntry(body);
    assert(WebAssembly.Module.imports(body).some(x=>x.name==="lowPages"));
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n, slots=new BigUint64Array(memory.buffer,Number(frame),128);
    const pages=new Uint32Array(memory.buffer,65536,1<<20);
    const data=new DataView(memory.buffer), calls=[];
    const env={memory,version:()=>1n,lowPages:65536n,tagOffset:2048,page:()=>-1n};
    bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    env.m2=(_frame,addr)=>{
      calls.push(["read",addr]);
      if (addr===0x70000n) {
        env.leaseTags.value=0;
        return [7n,0n];
      }
      return [addr,7n];
    };
    env.m6=(_frame,addr)=>{calls.push(["write",addr]);return [addr,8n]};
    const {f}=new WebAssembly.Instance(body,{env}).exports;
    const va=0x28000n;
    function start(at,base) {
      calls.length=0;
      slots.fill(0n);
      slots[PC]=pc+BigInt(at);
      slots[LOCK]=12288n;
      slots[reg]=base;
      slots[6]=0x70000n;
      env.leaseTags.value=2048;
      pages[0x28]=pages[0xfffff]=2;
      pages[0x29]=pages[0]=5;
      for(const p of [8192,20480]) {
        for(let i=0;i<48;i+=4) data.setUint32(p+i,p+i,true);
        for(let i=4072;i<4096;i+=4) data.setUint32(p+i,p+i,true);
      }
    }
    const run=n=>f(frame,pc,1n,0n,BigInt(n));
    start(0,va+8n);
    assert.equal(run(14),12n);
    assert.equal(slots[PC],pc+192n);
    assert.equal(slots[STOP],8n);
    assert.equal(slots[1],8200n);
    assert.equal(data.getUint32(8204,true),8196);
    assert.equal(data.getUint32(8212,true),8208);
    assert.equal(data.getUint32(8216,true),8216);
    assert.deepEqual(calls,[["read",0x70000n],["write",va+24n]]);
    start(64,va+8n);
    pages[0x28]=5;
    assert.equal(run(4),4n);
    assert.equal(data.getUint32(20500,true),20496);
    assert.equal(data.getUint32(8212,true),8212);
    assert.deepEqual(calls,[]);
    // The 32-bit address wraps even when an independent entry is
    // invoked with nonzero high bits in the incoming base register.
    start(32,0x100000000n+va+8n);
    slots[0]=19n;
    assert.equal(run(6),6n);
    assert.equal(slots[PC],pc+128n);
    assert.equal(data.getUint32(8204,true),19);
    assert.equal(data.getUint32(8212,true),8208);
    assert.deepEqual(calls,[]);
    for(const page of [va,0xfffff000n]) {
      // The range crosses a page and may wrap. Each dword still fits.
      start(0,page+4088n);
      assert.equal(run(10),10n);
      assert.equal(slots[PC],pc+160n);
      assert.equal(slots[2],20480n);
      assert.equal(data.getUint32(12284,true),12276);
      assert.equal(data.getUint32(20484,true),20480);
      assert.deepEqual(calls,[]);
      // This time the very first store crosses. Preserve the load.
      start(0,page+4090n);
      assert.equal(run(10),2n);
      assert.equal(slots[PC],pc+32n);
      assert.equal(slots[STOP],8n);
      assert.equal(slots[0],BigInt(data.getUint32(12278,true)));
      assert.deepEqual(calls,[["write",page+4094n]]);
      start(0,page+4088n);
      pages[0x29]=pages[0]=0;
      assert.equal(run(10),4n);
      assert.equal(slots[PC],pc+64n);
      assert.equal(slots[STOP],7n);
      assert.equal(data.getUint32(12284,true),12276);
      assert.deepEqual(calls,[["read",BigInt.asUintN(32,page+4096n)]]);
    }
  }
});

test("the PE32 low page index is exclusive, full-address checked and optional", () => {
  const mod=modules[1][1], compiler=new Compiler(mod), pc=0x400000n;
  const starts=[0,32,64,96], code=Buffer.alloc(128,0xcc);
  // Two dword copies, two x87 transfers, then a segmented load.
  for (const [i,hex] of ["8b0389078b4304894704eb16","d903d91fd94304d95f04eb14",
      "648b038907eb19","8b038907eb1a"].entries()) code.write(hex,starts[i],"hex");
  for (const wide of [false,true]) for (const repair of [false,true]) {
    compiler.load(code,pc,wide);
    const module=new WebAssembly.Module(compiler.compile(starts.map(i=>pc+BigInt(i)),66n,{
      tier:1,paged:true,relocate:true,deopt:!repair,shared:2,follow:false,
      splitRepair:repair,hints:repair ? undefined : Uint32Array.from(starts),
    }));
    preparePulmuEntry(module);
    const indexed=WebAssembly.Module.imports(module).some(i=>i.name==="lowPages");
    assert.equal(indexed,!wide);
    if (wide) continue;
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n, regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const words=new BigUint64Array(memory.buffer), data=new DataView(memory.buffer);
    const index=new Uint32Array(memory.buffer,65536,1<<20);
    const src=0xfffff000n, dest=0x35000n, lock=12288n;
    const table=Number(frame+2048n)/8;
    const calls=[];
    const env={memory,version:()=>1n,tagOffset:2048,lowPages:65536n,
      page(va,access) { calls.push([va,access]); return -1n; }};
    const engine=bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    for (const name of ["m2","m6"]) env[name]=(...args)=>{
      calls.push(name);
      return engine[name](...args);
    };
    const {f}=new WebAssembly.Instance(module,{env}).exports;
    const other=new WebAssembly.Instance(module,{env:{...env,lowPages:0n}}).exports.f;
    const dst=Number(dest>>12n);
    index[0xfffff]=2;
    index[dst]=5;
    function run(at=0,lease=true,out=dest+5n,base=0n,entry=f) {
      env.leaseTags.value=lease?2048:0;
      regs[PC]=pc+BigInt(starts[at]);
      regs[STOP]=0n;
      regs[LOCK]=lock;
      regs[127]=0n;
      regs[3]=src+3n;
      regs[7]=out;
      regs[24]=base;
      regs[59]=0x7fn;
      regs[60]=0x20n;
      regs[61]=0xffffn;
      data.setFloat32(8195,1.125,true);
      data.setFloat32(8199,-2.5,true);
      data.setFloat32(20485,99,true);
      data.setFloat32(20489,99,true);
      calls.length=0;
      return entry(frame,pc,1n,0n,at<2?5n:3n);
    }
    const values=()=>[20485,20489].map(i=>data.getFloat32(i,true));
    // A split-repaired integer transfer keeps its full page handler.
    for (const i of repair ? [1] : [0,1]) {
      assert.equal(run(i),5n);
      assert.deepEqual(values(),[1.125,-2.5]);
      assert.deepEqual(calls,[]);
      assert.equal(run(i,false),0n);
      assert.deepEqual(values(),[99,99]);
      assert.ok(calls.length);
      assert.equal(run(i,true,dest+5n,0n,other),0n);
      assert.deepEqual(values(),[99,99]);
      index[dst]=0;
      assert.equal(run(i),BigInt(1-i));
      assert.deepEqual(values(),[99,99]);
      assert.ok(calls.length);
      index[dst]=5;
      data.setUint16(24574,0xa55a,true);
      assert.equal(run(i,true,dest+4094n),BigInt(1-i));
      assert.equal(data.getUint16(24574,true),0xa55a);
    }
    if (repair) continue;
    assert.equal(run(2),3n);
    assert.equal(run(2,true,dest+5n,1n<<32n),0n);
    assert.deepEqual(values(),[99,99]);
    // The final dword below 4 GiB is valid. Moving one byte higher
    // must leave the destination untouched and report the original PC.
    data.setUint32(12284,0xfedcba98,true);
    assert.equal(run(2,true,dest+4092n,4089n),3n);
    assert.equal(data.getUint32(24572,true),0xfedcba98);
    assert.deepEqual(calls,[]);
    assert.equal(run(2,true,dest+5n,4090n),0n);
    assert.equal(regs[PC],pc+64n);
    assert.deepEqual(values(),[99,99]);
    // Remapping a page between leases must change the very next
    // access. Neither a previous load nor a store pins its old frame.
    data.setFloat32(24579,3.125,true);
    index[0xfffff]=6;
    index[dst]=7;
    assert.equal(run(3),3n);
    assert.equal(data.getFloat32(28677,true),3.125);
    assert.deepEqual(values(),[99,99]);
    assert.deepEqual(calls,[]);
    index[0xfffff]=2;
    index[dst]=5;
    // The same block can use frame-local translations in an address
    // space without an index.
    cacheTranslation(words,table,src,8192n,3,lock,0n);
    cacheTranslation(words,table,dest,20480n,3,lock,0n);
    assert.equal(run(3,true,dest+5n,0n,other),3n);
    assert.deepEqual(values(),[1.125,99]);
    assert.deepEqual(calls,[]);
  }
});

test("PE32 cross-page loops check the lease, epochs and short slices before the next block", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  const base=0x11000000n, origin=0x411000n;
  const offsets=[0,4096,16,4112,32,4128];
  const code=Buffer.alloc(128,0xcc);
  for (let i=0;i<offsets.length;i++) {
    const pc=offsets[i], at=(pc>>12)*64+(pc&4095);
    // MOV EAX,[EBX] / INC EAX / MOV [EBX],EAX / JMP to the next page.
    code.write("8b03408903e9",at,"hex");
    code.writeInt32LE(offsets[(i+1)%offsets.length]-pc-10,at+6);
  }
  const windows=[{base,length:64},{base:base+4096n,length:64}];
  for (const atomicEpoch of [true,false]) {
    const module=new WebAssembly.Module(compiler.compileRegion(code,windows,[],
      offsets.map(d=>base+BigInt(d)),66n,{tier:1,shared:2,longMode:false,atomicEpoch,advice:true}));
    preparePulmuEntry(module);
    assert(WebAssembly.Module.imports(module).some(i=>i.name==="lowPages"));
    const memory=new WebAssembly.Memory({initial:66n,maximum:66n,address:"i64",shared:true});
    const frame=4096n, words=new BigUint64Array(memory.buffer);
    const regs=new BigUint64Array(memory.buffer,Number(frame),128);
    const va=0x27000n, index=new Uint32Array(memory.buffer,65536,1<<20);
    const data=new DataView(memory.buffer);
    let revoke=false,services=0;
    const env={memory,epochAddress:256n,tagOffset:2048,lowPages:65536n,
      version() {
        if (revoke) env.leaseTags.value=0;
        return words[32];
      },
      page() { ++services; return -1n; }};
    bindEngine(Compiler.execution(mod),env,{shared:2,frame});
    const {f,p}=new WebAssembly.Instance(module,{env}).exports;
    index[Number(va>>12n)]=2;
    function run(n,epoch=42n) {
      env.leaseTags.value=2048;
      words[32]=epoch;
      regs[PC]=origin;
      regs[STOP]=0n;
      regs[LOCK]=12288n;
      regs[127]=0n;
      regs[3]=va+4092n;
      data.setUint32(12284,0xfffffffc,true);
      services=0;
      return f(frame,origin,42n,0n,BigInt(n));
    }
    assert.equal(typeof p,"function");
    const observed=()=>offsets.reduce((n,_,i)=>n+p(i),0n);
    let retired=0n;
    for (let n=0;n<77;n++) {
      const count=n>>2;
      assert.equal(run(n),BigInt(count*4));
      assert.equal(data.getUint32(12284,true),(count-4)>>>0);
      assert.equal(regs[PC],origin+BigInt(offsets[count%6]));
      assert.equal(services,0);
      retired+=BigInt(count);
      assert.equal(observed(),retired);
    }
    assert.equal(run(48,43n),4n);
    assert.equal(observed(),retired+1n);
    assert.equal(regs[STOP],9n);
    assert.equal(regs[PC],origin+4096n);
    if (!atomicEpoch) {
      revoke=true;
      assert.equal(run(48),4n);
      assert.equal(regs[PC],origin+4096n);
      assert(services>0);
      assert.equal(data.getUint32(12284,true),0xfffffffd);
    }
  }
});

test("a split repair keeps x87 expressions across pages, budgets and subsequent numeric guards", () => {
  const mod=modules[1][1], compiler=new Compiler(mod);
  for (const longMode of [false,true]) for (const shared of [false,true,2]) {
    // FLD [BX], FST [DI], FADD [SI], FSTP [DI+8], JMP +16.
    // The second block is a separate expression on the same code page.
    const input=snippet("d903 d917 d806 d95f08 eb05 cccccccccc dd03 dd1f eb00");
    const program=input.bytes;
    input.bytes=Buffer.alloc(64,0xcc);
    input.bytes.set(program);
    for (const at of [32,48]) input.bytes.set([0xeb,0xfe],at);
    if (!longMode) {
      input.start=input.entry=0x401000n;
      input.dataBase=0x700000n;
    }
    input.data=Buffer.alloc(4096*4,0xcc);
    const base=input.dataBase;
    input.sp=base+16376n;
    input.data.writeFloatLE(1.25,0);
    input.data.writeFloatLE(2.5,4094);
    input.data.writeDoubleLE(-1.125,8189);
    const starts=[0,16,32,48], pcs=starts.map(d=>input.entry+BigInt(d));
    const config={longMode,...(shared && {lock:1024n,lockMask:192n,versionedLocks:shared===2})};
    function compile(repair) {
      compiler.load(input.bytes,input.start,longMode);
      const measure=compiler.measureNext();
      const wasm=compiler.compile(pcs,2n,{tier:1,paged:true,relocate:true,shared,
        deopt:!repair,splitRepair:repair,follow:false});
      const metrics=measure(performance.now());
      assert.equal(metrics.singleSteps,6);
      return {tier:1,starts,deopt:!repair,module:new WebAssembly.Module(wasm)};
    }
    const artifact=compile(false);
    compile(true);
    const pages={observe(_code,_mode,_maximum,offer) {
      offer(artifact);
      return {close(){},publish(){assert.fail("a repair must stay local");}};
    }};
    const ref=paged(mod,input,{...config,reference:true});
    const jit=paged(mod,input,{...config,tier:1,warmup:2,trace:true,deopt:true,follow:"observed",pages});
    function compare(first=0,n=5n,cw=0x7fn) {
      const f=ref.cpu.frame;
      f[PC]=pcs[first];
      f[3]=first ? base+8189n : base;
      f[6]=base+4094n;
      f[7]=first ? base+12283n : base+12278n;
      f[59]=cw;
      f[60]=0x20n;
      f[61]=0xffffn;
      jit.cpu.frame.set(f);
      const label=[longMode,shared,first,n,cw].join("/");
      assert.equal(jit.run(n),ref.run(n),label);
      assert.deepEqual(jit.cpu.frame,f,label);
      for (let i=0; i<4; ++i) {
        const addr=98304-i*8192;
        assert.deepEqual(jit.data.slice(addr,addr+4096),ref.data.slice(addr,addr+4096),label);
      }
    }
    compare();
    compare();
    assert.equal(jit.cpu.transfers().splitRecompiled,1);
    const misses=jit.cpu.transfers().splitExits;
    for (const n of [1n,2n,3n,4n,5n,8n]) compare(0,n);
    for (const n of [1n,2n,3n]) compare(1,n);
    assert.equal(jit.cpu.transfers().splitExits,misses);
    // Only the first store commits when the next read loses its tail.
    for (const vm of [jit,ref]) vm.space.unmap(base+4096n);
    compare();
    assert.equal(jit.cpu.frame[STOP],7n);
    assert.equal(jit.cpu.frame[PC],input.entry+4n);
    for (const vm of [jit,ref]) vm.space.map(base+4096n,90112n,3);
    for (const vm of [jit,ref]) vm.space.unmap(base+12288n);
    compare();
    assert.equal(jit.cpu.frame[STOP],8n);
    assert.equal(jit.cpu.frame[PC],input.entry+6n);
    for (const vm of [jit,ref]) vm.space.map(base+12288n,73728n,3);
    // Wide arithmetic should now leave the expression. Recompiling it
    // must keep the split memory path for the next run.
    compare(0,5n,0x37fn);
    assert.equal(jit.cpu.transfers().x87Exits,1);
    compare(0,5n,0x37fn);
    assert.equal(jit.cpu.transfers().x87Recompiled,1);
    const after=jit.cpu.transfers();
    compare();
    compare(1,3n);
    assert.equal(jit.cpu.transfers().splitExits,after.splitExits);
    assert.equal(jit.cpu.transfers().x87Exits,after.x87Exits);
    // The last three bytes of the binary64 store alias the code.
    // They must be visible exactly once before refetching the jump.
    for (const vm of [jit,ref]) vm.space.map(base+12288n,4096n,3);
    compare(1,3n);
    assert.deepEqual(jit.data.slice(4096,8192),ref.data.slice(4096,8192));
    assert.deepEqual([...jit.data.slice(4096,4099)],[0,0xf2,0xbf]);
  }
});

test("an x87 miss repairs the failed expression and keeps neighboring fast paths", () => {
  const mod = modules[1][1], compiler = new Compiler(mod);
  const input = snippet("d903 d84b04 d95b08 d9430c d95b10 9b cc");
  input.data.writeFloatLE(2);
  input.data.writeFloatLE(1.25, 4);
  input.data.writeUInt32LE(0x7fc00001, 12);
  compiler.load(input.bytes, input.start);
  const wasm = compiler.compile([input.start], 2n, {tier:1, paged:true, deopt:true,
    shared:2, relocate:true, hints:Uint32Array.of(0)});
  const artifact = {module:new WebAssembly.Module(wasm), tier:1, deopt:true, starts:[0]};
  const pages = {observe(_code, _mode, _maximum, offer) {
    offer(artifact);
    return {close(){}, publish(){assert.fail("private repair must stay local");}};
  }};
  const config = {lock:1024n, lockMask:192n, versionedLocks:true};
  const ref = paged(mod, input, {...config, tier:0, reference:true});
  const jit = paged(mod, input, {...config, tier:1, warmup:2, trace:true, deopt:true, follow:"observed", pages});
  for (const [cw, misses] of [[0x7f,1],[0x7f,2],[0x7f,2],[0x37f,3]]) {
    const f = ref.cpu.frame;
    f[PC] = input.start;
    f[3] = input.dataBase;
    f[59] = BigInt(cw);
    f[60] = 0x20n;
    f[61] = 0xffffn;
    jit.cpu.frame.set(f);
    assert.equal(jit.run(7n), ref.run(7n));
    assert.deepEqual(jit.cpu.frame, f);
    assert.deepEqual(jit.data.slice(98304), ref.data.slice(98304));
    assert.equal(jit.cpu.transfers().x87Exits, misses);
    assert.equal(jit.cpu.transfers().splitExits, 0);
  }
  assert.equal(jit.cpu.transfers().x87Recompiled, 1);
  assert.equal(jit.cpu.counters().repairs, 1n);
  if (WebAssembly.Module.exports(mod).some(e => e.name === "traceX87")) {
    const {operations, pairs, guards} = jit.cpu.x87();
    assert(operations.some(row => row.path === 13 && row.status === null));
    assert(pairs.some(row => row.fromSingle && row.toSingle && row.adjacent));
    assert(guards.some(row => row.reason === "binary32" && row.count === 2));
    assert(guards.some(row => row.reason === "control" && row.count === 1));
    assert.equal(operations.reduce((n, row) => n + row.count, 0), 4 * 5);
  }
});

test("FWAIT reports pending unmasked x87 exceptions before changing state", () => {
  for (const opcode of ["9b", "d9e8", "d92b"]) {
    const input = snippet(opcode);
    for (const vm of [initialize(modules[0][1],input),translated(modules[1][1],input),translated(modules[1][1],input,{tier:2})]) {
      vm.put(59,0x037bn);
      vm.put(60,0x8084n);
      assert.equal(vm.run(1n),0n,opcode);
      assert.equal(vm.stop(),21);
      assert.equal(vm.get(PC),input.entry);
      assert.equal(vm.get(60),0x8084n);
    }
  }
  const input = snippet("dbe2 9b");
  for (const vm of [initialize(modules[0][1],input),translated(modules[1][1],input,{tier:2})]) {
    vm.put(59,0x037bn);
    vm.put(60,0x8084n);
    assert.equal(vm.run(2n),2n);
    assert.equal(vm.get(60),0n);
  }
});

test("POP memory uses the incremented SP only for the destination and rolls back on a fault", () => {
  const input = snippet("8f0424 8f0424");
  input.sp -= 8n;
  input.data.writeBigUInt64LE(0x1122334455667788n,4080);
  const mod=modules[1][1];
  for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
    assert.equal(vm.run(2n),1n);
    assert.equal(vm.stop(),8);
    assert.equal(vm.get(4),input.sp+8n);
    assert.equal(vm.get(PC),input.entry+3n);
    assert.equal(vm.fault(),input.dataBase+4096n);
    for(let i=0;i<8;++i) assert.equal(vm.getData(4088+i),input.data[4080+i]);
  }
});

test("exact signed dword to double conversion handles aliases and leaves MXCSR untouched", () => {
  const input=snippet("f30fe6c0 f20f2ac9 f30fe613 cc");
  const pair=0x7fffffff80000000n, other=0xffffffff00000001n;
  input.data.writeBigUInt64LE(other);
  const tail=0x5a60ba5eabcddcban;
  for(const tier of [0,1,2]) {
    const {cpu}=paged(modules[1][1],input,{tier});
    const f=cpu.frame, values=new Float64Array(f.buffer,f.byteOffset+26*8,6);
    for(const ctrl of [0n,0x6041n,0x9fe0n,0xffbfn]) {
      f[PC]=input.entry;
      f[1]=other;
      f[3]=input.dataBase;
      f[26]=pair; f[29]=tail;
      f[58]=ctrl;
      assert.equal(cpu.run(3n),3n);
      assert.deepEqual([...values.slice(0,3)],[-2147483648,2147483647,1]);
      assert.equal(f[29],tail);
      assert.deepEqual([...values.slice(4)],[1,-1]);
      assert.equal(f[58],ctrl);
    }
  }
});

test("scalar and packed SSE conversions return integer indefinite for invalid inputs and preserve destination lanes", t => {
  const check = checkpoints(t, "conversions");
  const ops = [
    "f30f2ac1","f3480f2ac1","f20f2ac1","f2480f2ac1",
    "f30f2cc1","f3480f2cc1","f20f2cc1","f2480f2cc1",
    "f30f2dc1","f3480f2dc1","f20f2dc1","f2480f2dc1",
    "0f5ac1","f30f5ac1","660f5ac1","f20f5ac1",
    "0f5bc1","f30f5bc1","660f5bc1","f30fe6c1","660fe6c1","f20fe6c1",
  ];
  const input=snippet(ops.join(" "));
  const ref=reference(input);
  const mod=modules[1][1];
  const machines=[initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})];
  for (const bits of [0n,1n,0x405000003fc00000n,0xc0040000c0200000n,0x8000000080000000n,0x7ff000007f800000n]) {
    ref.regs[16]=input.entry;
    for(const vm of machines) vm.put(PC,input.entry);
    for (const op of ops) {
      const data=[0x8080808040404040n,0xabcdef1234567890n,bits,0x400400003fe00000n];
      ref.regs[1]=bits;
      data.forEach((x,i)=>ref.xmm[(i>>1)*4+(i&1)]=x);
      assert.equal(ref.interpret(1),1,op);
      // CVTPD2PS and CVTSD2SS quiet the signaling NaN and preserve
      // the high payload bits, as checked on the native CPU.
      const narrow = bits === 0x7ff000007f800000n && ["660f5ac1","f20f5ac1"].includes(op);
      const low = narrow ? (ref.xmm[0] & ~0xffffffffn) | 0x7fc00003n : ref.xmm[0];
      // Native CVTPS2PD preserves the high lane's 0x7ff00000
      // payload. The reference emulator canonicalizes this NaN.
      const high = op === "0f5ac1" && bits === 0x7ff000007f800000n
        ? 0x7ffe000000000000n : ref.xmm[1];
      check.words(ref.regs[0],low,high);
      for(const vm of machines) {
        vm.put(1,bits);
        data.forEach((x,i)=>vm.put(26+i,x));
        assert.equal(vm.run(1n),1n,op);
        const label=op+" "+bits.toString(16);
        assert.equal(unsigned(vm.get(0)),ref.regs[0],label);
        assert.equal(unsigned(vm.get(26)),low,label);
        assert.equal(unsigned(vm.get(27)),high,label);
      }
    }
  }
});

test("MMX pack, interleave, shuffle and shifts respect physical slots and memory widths", () => {
  const a=0x8877665544332211n, b=0xf7f6f5f4f3f2f1f0n;
  for (const wide of [false,true]) for (const tier of [-1,0,1,2,3]) {
    function execute(op, bytes=8, count=b) {
      const input=snippet(op+" cc");
      if (!wide) {
        input.start=input.entry=0x400000n;
        input.dataBase=0x500000n;
      }
      for (let i=0;i<bytes;i++) input.data[4096-bytes+i]=0xf0+i;
      const {cpu,run}=paged(modules[1][1],input,{tier,longMode:wide,reference:tier<0});
      const f=cpu.frame;
      writeFlags(f,0xad7n);
      f[0]=0xffffffffn;
      f[3]=input.dataBase+4096n-BigInt(bytes);
      f[60]=3n<<11n;
      f[FTW]=0xffffn;
      f[82]=a; f[83]=0x4002n;
      f[84]=count; f[85]=0x3fffn;
      const done=run(1n);
      assert.equal(readFlags(f),0xad7n);
      if (!done) {
        assert.equal(f[PC],input.start);
        assert.equal(f[60],3n<<11n);
        assert.equal(f[FTW],0xffffn);
        assert.equal(f[82],a);
        return null;
      }
      assert.equal(f[60],0n);
      assert.equal(f[FTW],0n);
      assert.equal(f[74],count);
      assert.equal(f[75],0x3fffn);
      return f;
    }
    // At a protected page boundary only PUNPCKL reads a dword.
    for (const [op,result] of [
      ["6003",0xf344f233f122f011n],["6103",0xf3f24433f1f02211n],["6203",0xf3f2f1f044332211n],
      ["6803",0xf788f677f566f455n],["6903",0xf7f68877f5f46655n],["6a03",0xf7f6f5f488776655n],
      ["6303",0x80808080807f7f7fn],["6703",0x0000000000ffffffn],["6b03",0x8000800080007fffn],
      ["70031b",0xf1f0f3f2f5f4f7f6n],["d303",0n],
    ]) {
      const size=["60","61","62"].includes(op.slice(0,2))?4:8;
      assert.equal(execute("0f"+op,size-1),null,op);
      for (const code of [op,op.slice(0,2)+"c1"+op.slice(4)]) {
        const f=execute("0f"+code,size);
        assert.equal(f[72],result,[code,wide,tier].join("/"));
        assert.equal(f[73],0xffffn);
      }
    }
    for (const [op,result] of [
      ["71d004",0x0887066504430221n],["72e020",0xffffffff00000000n],
      ["73f040",0n],["d1c1",0n],["e1c1",0xffff000000000000n],["f2c1",0n],
    ]) assert.equal(execute("0f"+op,8,0x100000000n)[72],result,op);
    const mask=execute((wide?"45":"")+"0fd7c0");
    assert.equal(mask[wide?8:0],0x80n);
    assert.equal(mask[73],0x4002n);
  }
});

test("MMX refers to physical x87 slots and EMMS frees the tags without losing values", t => {
  const check = checkpoints(t, "mmx");
  const ops=["dbe3","d9e8","0fefc0","480f6eca","0ffdc1","0f7f4330","0fae03","0f77","0fae8300020000"];
  const input=snippet(ops.join(" "));
  const ref=reference(input);
  const mod=modules[1][1];
  const cpus=[initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})];
  const word=0xfffd000700050003n;
  ref.regs[3]=input.dataBase;
  ref.regs[2]=word;
  for(const vm of cpus) {vm.put(3,input.dataBase);vm.put(2,word)}
  for (const op of ops) {
    assert.equal(ref.interpret(1),1,op);
    for (const vm of cpus) assert.equal(vm.run(1n),1n,op);
  }
  for (const start of [0,512]) {
    check.bytes(ref.pages[0].subarray(start,start+5));
    for (let i=start+32;i<start+160;i+=16) check.bytes(ref.pages[0].subarray(i,i+10));
  }
  for(const vm of cpus) {
    assert.equal(vm.get(61),65535n);
    assert.equal(unsigned(vm.get(72)),word);
    assert.equal(unsigned(vm.get(86)),0x8000000000000000n);
    for(const start of [0,512]) {
      for(const i of [0,1,2,3,4]) assert.equal(vm.getData(start+i),ref.pages[0][start+i],String(i));
      for(let reg=0;reg<8;++reg) for(let j=0;j<10;++j) {
        const i=start+32+reg*16+j;
        assert.equal(vm.getData(i),ref.pages[0][i],"offset "+i);
      }
    }
  }
});

test("x87 results keep extended precision, physical tags and the last data pointer", () => {
  const input=snippet("dbe3 d9e8 d9e8 dec1 d9fa db3b d97310");
  const mod=modules[1][1];
  for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(3,input.dataBase);
    assert.equal(vm.run(4n),4n);
    assert.equal(vm.get(60),0x3800n);
    assert.equal(vm.get(61),0x3fffn);
    assert.equal(unsigned(vm.get(72)),0x8000000000000000n);
    assert.equal(vm.get(73),0x4000n);
    assert.equal(vm.run(3n),3n);
    assert.equal(vm.get(61),0xffffn);
    const bytes=Buffer.from(Array.from({length:44},(_,i)=>vm.getData(i)));
    assert.equal(bytes.readBigUInt64LE(0),0xb504f333f9de6484n);
    assert.equal(bytes.readUInt16LE(8),0x3fff);
    assert.equal(bytes.readUInt16LE(20),0x20);
    assert.equal(bytes.readUInt16LE(24),0xffff);
    assert.equal(bytes.readUInt32LE(36),Number(input.dataBase&0xffffffffn));
    assert.equal(vm.get(69),input.dataBase);
  }
});

test("FXSAVE and FXRSTOR check the whole split state and restore TOP-relative registers", () => {
  const input=snippet("dbe3 d9e8 d9ee 480fae01 dbe3 660fefc0 480fae09 0f0b");
  for(const tier of [0,1,2]) {
    const {cpu,space,data}=paged(modules[1][1],input,{tier,lock:1024n});
    const f=cpu.frame;
    f[1]=input.dataBase+4096n-128n;
    f[58]=0x3f80n;
    f[26]=0xfedcba9876543210n;
    f[27]=0x0123456789abcdefn;
    data.fill(0x77,98304+4096-128,98304+4096);
    assert.equal(cpu.run(9n),3n);
    assert.equal(f[STOP],8n);
    assert.equal(f[FAULT],input.dataBase+4096n);
    assert(data.subarray(98304+4096-128,98304+4096).every(v=>v===0x77));
    space.map(input.dataBase+4096n,65536n,3);
    assert.equal(cpu.run(3n),3n);
    assert.equal(f[61],65535n);
    assert.equal(f[26],0n);
    space.unmap(input.dataBase+4096n);
    assert.equal(cpu.run(1n),0n);
    assert.equal(f[STOP],7n);
    assert.equal(f[61],65535n);
    space.map(input.dataBase+4096n,65536n,3);
    assert.equal(cpu.run(1n),1n);
    assert.equal(f[60],0x3000n);
    assert.equal(f[61],0x1fffn);
    assert.equal(f[72],0n);
    assert.equal(f[74],0x8000000000000000n);
    assert.equal(f[75],0x3fffn);
    assert.equal(f[26],0xfedcba9876543210n);
    assert.equal(f[27],0x0123456789abcdefn);
  }
});

test("packed binary64 checks both lanes before updating MXCSR, including high-register and memory forms", () => {
  const mod=modules[1][1], lo=0x0010000000000000n, inf=0x7ff0000000000000n;
  const one=0x3ff0000000000000n, two=0x4000000000000000n, neg=1n<<63n;
  const max=inf-1n, three=0x4008000000000000n;
  const pairs=[[one,three],[two,one],[one,one+1n],[one,0n],[0n,0n],[neg,inf],
    [one,neg],[one,one|neg],[neg|one,neg|two],[neg|one,neg|one],[inf,one],[inf,inf],
    [1n,one],[neg|1n,one],[lo-1n,one],[lo,one],[lo+1n,two],[lo+1n,max],
    [max,max],[lo+1n,lo+1n],[inf+1n,one],[one,inf+1n],[one,0xfff8000000000001n]];
  const controls=[0x1f80n,0x1fa0n,0x1020n,0x0fa0n,0x9fe0n,0x3fa0n,0x5fa0n,0x7fa0n];
  for(const op of ["58","5c","59","5e","51"]) for(const [prefix,rm,dst,src] of [
    ["66","c1",0,1],["6645","fe",15,14],["66","c0",0,0],["66","03",0,-1],
  ]) {
    const input=snippet(prefix+"0f"+op+rm+" ffc0 cc");
    const opts={lock:1024n,versionedLocks:true};
    const ref=paged(mod,input,{...opts,tier:0,reference:true});
    const vms=[ref,...[0,1,2].map(tier=>paged(mod,input,{...opts,tier,trace:true}))];
    const initial=ref.cpu.frame.slice();
    function compare(a,b,lane,ctrl,n=2n,delta=0n) {
      const label=[op,rm,dst,src,a,b,lane,ctrl,n,delta].join("/");
      for (const {cpu,data} of vms) {
        const f=cpu.frame;
        f.set(initial);
        f[MXCSR]=ctrl;
        f[3]=input.dataBase+delta;
        const out=f.subarray(26+dst*2,28+dst*2);
        const rhs=src<0?new BigUint64Array(data.buffer,98304,2):f.subarray(26+src*2,28+src*2);
        out.fill(three);
        rhs.fill(two);
        out[lane]=a;
        rhs[lane]=b;
      }
      const retired=ref.run(n);
      for (const vm of vms.slice(1)) {
        assert.equal(vm.run(n),retired,label);
        assert.deepEqual(vm.cpu.frame,ref.cpu.frame,label);
      }
    }
    for (let i=0;i<5;++i) compare(three,two,i&1,0x1fa0n);
    for (const [a,b] of pairs) for (const lane of [0,1]) for (const ctrl of controls)
      compare(a,b,lane,ctrl);
    for (const n of [0n,1n,2n,3n]) compare(one,three,1,0x1fa0n,n);
    if(src<0) for (const delta of [1n,4088n,4096n]) compare(one,two,0,0x1fa0n,2n,delta);
  }
});

test("packed SSE checks the union of new lane exceptions before committing either result", () => {
  const input=snippet("48ffc2 660f5ec1 48ffc0 cc");
  const one=0x3ff0000000000000n, three=0x4008000000000000n;
  for(const tier of [0,1,2]) {
    const {cpu}=paged(modules[1][1],input,{tier});
    const f=cpu.frame, initial=f.slice();
    // The low lane rounds 1/3, the high lane divides by zero. An old
    // invalid flag is sticky even when invalid is unmasked for this step.
    for(const [ctrl,trap] of [[0x1f80n,false],[0x1f01n,false],[0x1d80n,true],
                             [0x0f80n,true],[0x0d80n,true],[0x1da4n,true]]) {
      for(const budget of [1n,2n,3n]) {
        f.set(initial);
        f[58]=ctrl;
        f[26]=one; f[27]=one;
        f[28]=three; f[29]=0n;
        const failed=budget>1n&&trap, committed=budget>1n&&!trap;
        assert.equal(cpu.run(budget),failed?1n:budget);
        assert.equal(f[STOP],failed?19n:0n);
        assert.equal(f[PC],input.entry+(committed?(budget===2n?7n:10n):3n));
        assert.equal(f[2],initial[2]+1n);
        assert.equal(f[0],initial[0]+(committed&&budget===3n?1n:0n));
        assert.equal(f[26],committed?0x3fd5555555555555n:one);
        assert.equal(f[27],committed?0x7ff0000000000000n:one);
        assert.equal(f[58],committed?ctrl|0x24n:ctrl);
      }
    }
  }
});

test("direct SSE narrowing accepts exact words and defers exceptional lanes to the evaluator",()=>{
  const mod=modules[1][1],compiler=new Compiler(mod),frame=4096n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const regs=new BigUint64Array(memory.buffer,Number(frame),128);
  const env={memory,version:()=>1n,page:()=>assert.fail("no memory operands")};
  const engine=bindEngine(Compiler.execution(mod),env,{frame,shared:2});
  let calls=0;
  env.fp=(...args)=>{ calls++; return engine.fp(...args); };
  for(const code of ["f20f5ac1","660f5ac1"]) {
    const input=snippet(code+" cc");
    compiler.load(input.bytes,input.entry);
    for (const tier of [1,2,3]) {
      const module=new WebAssembly.Module(compiler.compile([input.entry],2n,
        {tier,paged:true,relocate:true,deopt:true,shared:2,follow:false}));
      const {f}=new WebAssembly.Instance(module,{env}).exports;
      // A packed input's other lane is always exactly negative zero.
      for (const [ctrl,x,expected] of [
        [0n,0x3810000000000000n,0],[0x7f80n,0xc7efffffe0000000n,0],
        [0x1fa0n,0x3ff0000010000000n,0],[0x1f80n,0x3ff0000010000000n,1],
        [0x1fa0n,0x380fffffffffffffn,1],[0x1fa0n,0x47efffffe0000001n,1],
        [0x1fa0n,0x7ff0000000000001n,1],[0x9fe0n,1n,1],
      ]) {
        regs.fill(0n);
        regs[PC]=input.entry;
        regs[MXCSR]=ctrl;
        regs[XMM+2]=x;
        regs[XMM+3]=0x8000000000000000n;
        calls=0;
        const n=f(frame,input.entry,1n,0n,2n);
        assert(n>0n);
        assert.equal(calls,expected,[code,tier,ctrl,x].join("/"));
      }
    }
  }
});

test("single and packed narrowing preserve sticky flags and stop before a faulting lane",()=>{
  const mod=modules[1][1];
  const halfway=0x3ff0000010000000n,one=0x3ff0000000000000n;
  // A scalar alias and a fault in the second lane of a packed input
  // must preserve the original destination, including its YMM tail.
  for(const code of ["f20f5ac0","660f5ac1"]) {
    const input=snippet(code+" 0f0b");
    const ref=paged(mod,input,{reference:true});
    const candidates=[0,1,2,3].map(tier=>paged(mod,input,{tier}));
    const initial=ref.cpu.frame.slice();
    for(const ctrl of [0n,0x1fa0n,0x0fa0n,0x0f80n,0x1b80n,0x1780n,0x1e80n,0x1e00n])
      for(const x of [0n,one,halfway,halfway+1n,0x3810000000000000n,0x380fffffffffffffn,
        0x47efffffe0000000n,0x47f0000000000000n,1n,0x7ff0000000000001n]) {
        initial[MXCSR]=ctrl;
        initial[XMM]=code==="f20f5ac0"?x:0x1122334455667788n;
        initial[XMM+1]=0x8877665544332211n;
        initial[XMM+2]=one;
        initial[XMM+3]=x;
        initial[YMM_HIGH]=0x8877665544332211n;
        initial[YMM_HIGH+1]=0x1122334455667788n;
        initial[YMM_HIGH+2]=one;
        initial[YMM_HIGH+3]=x;
        const run=vm=>{
          vm.cpu.frame.set(initial);
          return vm.cpu.run(1n);
        };
        const n=run(ref);
        if (x===halfway && ctrl===0x0fa0n) {
          assert.equal(n,0n);
          assert.equal(ref.get(PC),input.entry);
          assert.equal(ref.get(STOP),19n,code);
        }
        for(const [tier,vm] of candidates.entries()) {
          const label=[code,tier,ctrl,x].join("/");
          assert.equal(run(vm),n,label);
          assert.deepEqual(vm.cpu.frame,ref.cpu.frame,label);
        }
      }
  }
});

test("signed SSE single conversions preserve halfway rounding, sticky status and precise faults",()=>{
  const mod=modules[1][1];
  // Just above the binary32 midpoint, but still on it if the integer is
  // first converted to binary64. Rounding through double is incorrect.
  const midpoint=(1n<<62n)+(1n<<38n);
  const integers=[0n,1n,-1n,16777217n,-16777217n,0x7fffffffn,-0x80000000n,
    0x7fffffffffffffffn,-(1n<<63n),midpoint-1n,midpoint,midpoint+1n,-midpoint-1n];
  for (const code of ["f30f2ac0","f3480f2ac0","0f5bc1"]) {
    const input=snippet(code+" 0f0b");
    const ref=paged(mod,input,{reference:true});
    const candidates=[0,1,2,3].map(tier=>paged(mod,input,{tier}));
    const initial=ref.cpu.frame.slice();
    for (const rc of [0n,0x2000n,0x4000n,0x6000n])
      for (const status of [0x1f80n,0x1fa0n,0x9fe1n,0x0f80n,0x0fa0n])
        for (const x of integers) {
          initial[0]=unsigned(x);
          initial[MXCSR]=rc|status;
          initial[26]=0xabcdffff00001234n;
          initial[27]=0x123456789abcdef0n;
          initial[28]=0x0100000100000000n|BigInt.asUintN(32,x);
          initial[29]=0x800000007fffffffn;
          const run=vm=>{
            vm.cpu.frame.set(initial);
            return vm.cpu.run(1n);
          };
          const count=run(ref);
          if (code==="f3480f2ac0" && !rc && status===0x1fa0n && x===midpoint+1n)
            assert.equal(ref.get(26),0xabcdffff5e800001n);
          for (const [tier,vm] of candidates.entries()) {
            const note=[code,tier,x,rc|status].join("/");
            assert.equal(run(vm),count,note);
            assert.deepEqual(vm.cpu.frame,ref.cpu.frame,note);
          }
        }
  }
});

test("packed arithmetic accumulates MXCSR across lanes and honors directed rounding", () => {
  const mod = modules[1][1];
  const input=snippet("0f59c0 0f58c1 0f0b");
  const lo=0x7f7fffff3f800001n, hi=0x3f8000003f800000n;
  for(const tier of [0,1,2]) {
    const {cpu}=paged(mod,input,{tier});
    for(const ctrl of [0x1f80n,0x5f80n]) {
      const f=cpu.frame;
      f[PC]=input.entry;
      f[58]=ctrl;
      f[26]=lo; f[27]=hi;
      f[28]=0n; f[29]=0x3380000000000000n;
      assert.equal(cpu.run(2n),2n);
      assert.equal(f[58],ctrl|0x28n);
      const up=ctrl===0x5f80n;
      assert.equal(f[26],up ? 0x7f8000003f800003n : 0x7f8000003f800002n);
      assert.equal(f[27],up ? 0x3f8000013f800000n : hi);
    }
    const f=cpu.frame;
    f[PC]=input.entry;
    f[58]=0x0f80n;
    f[26]=lo; f[27]=hi;
    assert.equal(cpu.run(2n),0n);
    assert.equal(f[STOP],19n);
    assert.equal(f[PC],input.entry);
    assert.equal(f[26],lo);
    assert.equal(f[27],hi);
  }
});

test("i386 PUSHA and POPA preserve the original SP, ignore its saved slot and restart on faults", () => {
  for (const bytes of [2, 4]) {
    const input = snippet(bytes === 2 ? "6660 6661" : "60 61");
    input.start = input.entry = 0x401000n;
    input.dataBase = 0x6000n;
    const width = BigInt(bytes);
    const mask = (1n << (width * 8n)) - 1n;
    const pop = input.entry + BigInt(input.bytes.length / 2);
    for (const tier of [-1, 0, 1, 2]) {
      const vm = paged(modules[1][1], input, { reference: tier < 0, tier: Math.max(tier, 0),
        longMode: false, trace: true, deopt: false, versionedLocks: true, lock: 1024n });
      const f = vm.cpu.frame;
      for (let i = 0; i < 8; ++i) f[i] = 0x11223344n + BigInt(i);
      f[122] = 0x4000n; // SS base
      f[4] = 0x2100n;
      const old = f.slice(0, 8);
      const stack = Buffer.from(vm.data.buffer, 98304, 4096);
      assert.equal(vm.run(1n), 1n);
      assert.equal(f[PC], pop);
      assert.equal(f[4], old[4] - 8n * width);
      for (let i = 0; i < 8; ++i) {
        assert.equal(BigInt(stack.readUIntLE(256 - (i + 1) * bytes, bytes)), old[i] & mask);
        if (i !== 4) f[i] = 0xdeadbeefn;
      }
      stack.fill(0xff, 256 - 5 * bytes, 256 - 4 * bytes);
      assert.equal(vm.run(1n), 1n);
      for (let i = 0; i < 8; ++i)
        assert.equal(f[i], i === 4 ? old[4] : (0xdeadbeefn & ~mask) | (old[i] & mask));
      assert.equal(vm.flags(), 0x202n);
      if (tier > 0) assert.equal(vm.cpu.counters().retired, 2n);
      for (const load of [false, true]) {
        stack.fill(0x57);
        f[PC] = load ? pop : input.entry;
        f[4] = load ? 0x3000n - width * 5n : 0x2000n + width * 5n;
        const before = f.slice(0, 8);
        assert.equal(vm.run(1n), 0n);
        assert.equal(vm.stop(), load ? 7 : 8);
        assert.equal(f[PC], load ? pop : input.entry);
        assert.equal(f[FAULT], load ? 0x7000n : 0x6000n - width);
        assert.deepEqual(f.slice(0, 8), before);
        assert(stack.every(byte => byte === 0x57));
      }
    }
  }
});

test("XLAT wraps BX + unsigned AL before segmentation and faults before writing AL", () => {
  const mod = modules[1][1];
  for (const [longMode, hex, base, segment] of [
    [false, "d7", 0xffffff80n, 123],
    [false, "6467d7", 0x1234ff80n, 24],
    [true, "d7", 0x400000000n - 128n, null],
    [true, "656749d7", 0x1ffffff80n, 25],
    [true, "66d7", 0x400000000n - 128n, null],
  ]) {
    const input = snippet(hex);
    if (!longMode) input.start = input.entry = 0x401000n;
    if (segment !== null) input.dataBase = 0x5000n;
    input.data[0x30] = 0x45;
    for (const tier of [-1, 0, 1, 2]) {
      const vm = paged(mod, input, { reference: tier < 0, tier: Math.max(tier, 0),
        longMode, trace: true, deopt: false, versionedLocks: true, lock: 1024n });
      const f = vm.cpu.frame;
      const high = longMode ? 0x123456789abcde00n : 0x9abcde00n;
      f[0] = high | 0xb0n;
      f[3] = base;
      if (segment !== null) f[segment] = input.dataBase;
      writeFlags(f, 0xad7n);
      assert.equal(vm.run(1n), 1n, hex);
      assert.equal(f[0], high | 0x45n);
      assert.equal(f[3], base);
      assert.equal(f[PC], input.entry + BigInt(input.bytes.length));
      assert.equal(vm.flags(), 0xad7n);
      if (tier > 0) assert.equal(vm.cpu.counters().retired, 1n);
      f[PC] = input.entry;
      f[0] = high | 0xb0n;
      f[3] += 4096n;
      assert.equal(vm.run(1n), 0n);
      assert.equal(vm.stop(), 7);
      assert.equal(f[FAULT], input.dataBase + 0x1030n);
      assert.equal(f[PC], input.entry);
      assert.equal(f[0], high | 0xb0n);
      assert.equal(vm.flags(), 0xad7n);
    }
  }
});

test("i386 DS, SS and explicit overrides use the live descriptor bases", () => {
  const input=snippet("8b02 8b4d00 3e8b5d00 648b32 8d7d00");
  Object.assign(input,{longMode:false,start:0x1000n,entry:0x1000n,dataBase:0x4000n});
  input.data.writeUInt32LE(11,16);
  input.data.writeUInt32LE(22,32);
  input.data.writeUInt32LE(33,48);
  const mod=modules[1][1];
  for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]){
    vm.put(24,0x4020n);
    vm.put(122,0x4010n);
    vm.put(123,0x4000n);
    vm.put(2,16n);
    vm.put(5,16n);
    assert.equal(vm.run(5n),5n);
    assert.equal(vm.get(0),11n);
    assert.equal(vm.get(1),22n);
    assert.equal(vm.get(3),11n);
    assert.equal(vm.get(6),33n);
    assert.equal(vm.get(7),16n);
    vm.put(PC,input.start);
    vm.put(123,0x4020n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(0),33n);
  }
});

test("paired compare-exchange checks alignment and commits both words atomically", () => {
  for (const width of [4,8]) {
    const op = width === 4 ? "f00fc70f" : "f0480fc70f";
    const input = snippet(op+" "+op);
    const mod = modules[1][1];
    const offset = width === 4 ? 7 : 16;
    const initial = [0x10203040n, 0x56789abcn];
    const desired = [0x4142434445464748n,0x5051525354555657n];
    for (let i=0;i<2*width;i++) input.data[offset+i] = Number((initial[Math.floor(i/width)] >> BigInt(8*(i%width))) & 255n);
    for(const vm of [initialize(mod,input),translated(mod,input,{lock:1024n}),translated(mod,input,{tier:2,lock:1024n})]) {
      vm.put(0,-1n); vm.put(2,-1n);
      vm.put(3,desired[0]); vm.put(1,desired[1]);
      if(width===8) {
        vm.put(7,input.dataBase+1n);
        assert.equal(vm.run(1n),0n);
        assert.equal(vm.stop(),6);
        assert.equal(vm.get(PC),input.entry);
      }
      vm.put(7,input.dataBase+BigInt(offset));
      for (const zf of [0n,64n]) {
        assert.equal(vm.run(1n),1n);
        assert.equal(vm.flags()&64n,zf);
        assert.equal(vm.get(0),initial[0]);
        assert.equal(vm.get(2),initial[1]);
        const result = zf ? desired : initial;
        for (let i=0;i<2*width;++i)
          assert.equal(vm.getData(offset+i), Number((result[Math.floor(i/width)]>>BigInt(8*(i%width)))&255n));
      }
    }
  }
});

test("far transfers terminate the region before changing decode mode", () => {
  const mod=modules[1][1];
  for (const longMode of [true,false]) for (const cs of [0x23,0x33,0,0x17]) {
    const input=snippet(longMode ? "41ff2e 48ffc0" : "ff2d00200000 40");
    Object.assign(input,{longMode, start:0x1000n,entry:0x1000n,dataBase:0x2000n,sp:0x2fe0n});
    input.data.writeUInt32LE(0x87654321);
    input.data.writeUInt16LE(cs,4);
    const valid=cs===0x23 || cs===0x33;
    for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
      const initial=longMode ? 0x33n : 0x23n;
      vm.put(63,initial);
      vm.put(71,0x00330023n);
      vm.put(14,input.dataBase);
      assert.equal(vm.run(3n),valid ? 1n : 0n);
      assert.equal(vm.stop(),valid ? 20 : 18);
      assert.equal(vm.get(63),valid ? BigInt(cs) : initial);
      assert.equal(vm.get(PC),valid ? 0x87654321n : input.entry);
      assert.equal(vm.get(0),0n);
    }
  }
});

test("IRETQ reads a complete frame and restores user flags, PC and stack together", () => {
  const input=snippet("48cf");
  input.sp=input.dataBase+4096n-40n;
  [0x221010n,0x23n,0x6d7n,0x40006000n,0x2bn].forEach((v,i)=>input.data.writeBigUInt64LE(v,4096-40+8*i));
  for(const [,mod] of modules) for (const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]) {
    vm.put(63,0x33n);
    vm.put(71,0x00330023n);
    vm.put(4,input.sp+1n);
    assert.equal(vm.run(1n),0n);
    assert.equal(vm.stop(),7);
    assert.equal(vm.get(63),0x33n);
    assert.equal(vm.get(PC),input.entry);
    vm.put(4,input.sp);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.stop(),20);
    assert.equal(vm.get(4),0x40006000n);
    assert.equal(vm.get(PC),0x221010n);
    assert.equal(vm.get(63),0x23n);
    assert.equal(vm.get(64),0x2bn);
    assert.equal(vm.flags(),0x6d7n);
  }
});

test("scalar and packed floating-point preserve upper lanes, unordered flags and signed zero", t => {
  const check = checkpoints(t, "floating");
  const ops=["0f2ec1","0f2fc1","660f2ec1","660f2fc1"];
  for (const prefix of ["","66","f3","f2"]) {
    for (const op of ["51","58","59","5c","5d","5e","5f"]) ops.push(prefix+"0f"+op+"c1");
    for (let i=0;i<8;++i) ops.push(prefix+"0fc2c10"+i);
  }
  const input=snippet(ops.join(" "));
  const ref=reference(input);
  const mod=modules[1][1];
  const cpus=[initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})];
  const numbers=[0n,0x8000000080000000n,0x4004000040100000n,0x3ff000003f800000n,
    0xc0000000c0000000n,1n,0x7ff000007f800000n,0x7ff800017fc12345n];
  for (let t=0;t<numbers.length;++t) {
    ref.regs[PC]=input.entry;
    for (const vm of cpus) vm.put(PC,input.entry);
    for (const op of ops) {
      for (let i=0;i<4;++i) {
        const n=numbers[(t+i)%numbers.length];
        ref.xmm[(i>>1)*4+(i&1)]=n;
        for (const vm of cpus) vm.put(26+i,n);
      }
      assert.equal(ref.interpret(1),1,op);
      check.words(ref.regs[17],ref.xmm[0],ref.xmm[1]);
      for (const vm of cpus) {
        const label = op+" case "+t;
        assert.equal(vm.run(1n),1n,label);
        assert.equal(vm.flags(),ref.regs[17],label+" flags");
        for (let i=0;i<2;++i) assert.equal(unsigned(vm.get(26+i)),ref.xmm[i],label+" half "+i);
      }
    }
  }
});

test("DIV and IDIV agree with BigInt for double-width dividends and precise #DE", () => {
  let state = 0x5eb17eaaa9402ddbn;
  const random = () => state = unsigned(state * 6364136223846793005n + 1442695040888963407n);
  const mod = modules[1][1];
  for (const [bits, prefix] of [[8,"f6"],[16,"66f7"],[32,"f7"],[64,"48f7"]])
    for (const signed of [false,true]) {
      const input = snippet("49ffc0 " + prefix + (signed ? "f9" : "f1"));
      const engines = [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})];
      const width = BigInt(bits), top = 1n << (width-1n), mask=2n*top-1n;
      const narrow = signed ? BigInt.asIntN : BigInt.asUintN;
      const cases = [[0n,0n],[1n,0n],[-1n,1n],[-top,-1n],[-top,1n],[top,1n],
        [-top-1n,1n],[-31n,7n],[31n,-7n],[(mask<<width)-1n,mask],[mask<<width,mask],
        [-top*top,-top],[top*top,-top],[0n,-top],[mask,mask]];
      for (let i=0;i<125;++i) cases.push([(random()<<width)|random(),random()]);
      for (let [n,d] of cases) {
        n = narrow(2*bits,n);
        d = narrow(bits,d);
        const q = d ? n/d : 0n;
        const r = d ? n%d : 0n;
        const trap = !d || narrow(bits,q) !== q;
        const high = bits < 32 ? 0x1617161700000000n : 0n;
        const ax = high | (n & (bits === 8 ? 65535n : mask));
        const dx = high | ((n>>width) & mask);
        for (const vm of engines) {
          vm.put(PC,input.entry);
          vm.put(0,ax); vm.put(1,d); vm.put(2,dx); vm.put(8,0n);
          const label = (signed ? "i" : "") + bits + " " + n + "/" + d;
          assert.equal(vm.run(2n),trap ? 1n : 2n,label);
          assert.equal(vm.get(8),1n);
          assert.equal(vm.stop(),trap ? 17 : 0,label);
          if (trap) {
            assert.equal(vm.fault(),input.entry+3n);
            assert.equal(vm.get(PC),input.entry+3n);
          }
          assert.equal(unsigned(vm.get(0)),trap ? ax : high | (q & mask) | (bits===8 ? (r&mask)<<8n : 0n),label);
          assert.equal(unsigned(vm.get(2)),trap || bits === 8 ? dx : high | (r&mask),label);
        }
      }
    }
});

test("REP resumes at the first uncommitted element after a fault or time slice", () => {
  for (const tier of [0,1,2]) {
    const input = snippet("f3a4 0f0b");
    input.data.set([11,22,33,44]);
    const {cpu,space,data} = paged(modules[1][1],input,{tier,lock:1024n});
    const f=cpu.frame;
    f[6]=input.dataBase;
    f[7]=input.dataBase + 4094n;
    f[1]=4n;
    assert.equal(cpu.run(1n),1n);
    assert.equal(f[PC],input.entry);
    assert.equal(cpu.run(20n),1n);
    assert.equal(f[STOP],8n);
    assert.equal(f[FAULT],input.dataBase+4096n);
    assert.equal(f[PC],input.entry);
    assert.equal(f[1],2n);
    assert.equal(f[6],input.dataBase+2n);
    assert.equal(f[7],f[FAULT]);
    assert.deepEqual([...data.subarray(98304+4094,98304+4096)],[11,22]);
    space.map(f[FAULT],65536n,3);
    assert.equal(cpu.run(2n),2n);
    assert.equal(f[PC],input.entry+2n);
    assert.deepEqual([...data.subarray(65536,65538)],[33,44]);
    assert.equal(f[1],0n);
    f[PC]=input.entry;
    f[6]=f[7]=0n;
    assert.equal(cpu.run(1n),1n);
    assert.equal(f[PC],input.entry+2n);
  }
});

test("string primitives obey DF, element width, REPZ and REPNZ", () => {
  const input=snippet("fd f366a5 fc f3a6 f2ae f348ab 48ad");
  input.data.set([1,2,3,4,5,6,7,8,9,10,11,12]);
  const base=input.dataBase;
  const mod=modules[1][1];
  for(const vm of [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})]){
    vm.put(1,4n);
    vm.put(6,base+6n);
    vm.put(7,base+8n);
    assert.equal(vm.run(6n),6n);
    for (let i=0;i<8;++i) assert.equal(vm.getData(i+2),i+1);
    assert.equal(vm.get(6),base-2n);
    assert.equal(vm.get(7),base);
    assert.equal(vm.flags() & 1024n,0n);
    vm.put(1,8n);
    vm.put(6,base+2n);
    assert.equal(vm.run(3n),3n);
    assert.equal(vm.get(1),5n);
    assert.equal(vm.flags() & 64n,0n);
    vm.put(0,4n);
    assert.equal(vm.run(3n),3n);
    assert.equal(vm.get(1),2n);
    assert.equal(vm.flags() & 64n,64n);
    vm.put(0,0x123456789abcdefn);
    vm.put(6,vm.get(7)+8n);
    assert.equal(vm.run(2n),2n);
    vm.put(0,0n);
    assert.equal(vm.run(1n),1n);
    assert.equal(vm.get(0),0x123456789abcdefn);
  }
});

test("SSE and x87 control words are per CPU and trap before invalid writes", () => {
  const input = snippet("0fae13 d96b04 0fae5b08 d97b0c 48ffc0 0fae5310");
  input.data.writeUInt32LE(0x3f80,0);
  input.data.writeUInt16LE(0xb7f,4);
  input.data.writeUInt32LE(0x10000,16);
  for (const [,mod] of modules) {
    const cpus = [initialize(mod,input), translated(mod,input), translated(mod,input,{tier:2})];
    for (const vm of cpus) {
      vm.put(3,input.dataBase);
      assert.equal(vm.get(58),0x1f80n);
      assert.equal(vm.get(59),0x37fn);
      assert.equal(vm.run(6n),5n);
      assert.equal(vm.stop(),18);
      assert.equal(vm.fault(),input.entry + 16n);
      assert.equal(vm.get(PC),input.entry + 16n);
      assert.equal(vm.get(0),1n);
      assert.equal(vm.get(58),0x3f80n);
      assert.equal(vm.get(59),0xb7fn);
      for (let i=0;i<6;++i) assert.equal(vm.getData(i+8),input.data[i]);
    }
  }
});

test("bit strings use signed element offsets and mask immediate indices", t => {
  const check = checkpoints(t, "bits");
  const ops = ["f0480fab0b","480fa30b","f0480fbb0b","480fa30b","660fab0b","0fb30b","480fba2bff","480fba233f","480fba333f","480fbbc8","0fabc8","660fb3c8"];
  for (const index of [-129,-65,-1,0,31,63,64,129]) {
    const input = snippet(ops.join(" "));
    const mod = modules[1][1];
    const engines = [initialize(mod, input), translated(mod, input, {lock:1024n}),
      translated(mod, input, {lock:1024n, tier:2})];
    const ref = reference(input);
    const regs = [0x80040010ffffffffn, unsigned(BigInt(index)), 0n, input.dataBase + 512n];
    ref.regs.set(regs);
    for (const vm of engines) regs.forEach((v, i) => vm.put(i, v));
    for (const op of ops) {
      assert.equal(ref.interpret(1), 1, op);
      check.words(ref.regs[0],ref.regs[17]&1n);
      check.bytes(ref.pages[0].subarray(488,536));
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        assert.equal(unsigned(vm.get(0)), ref.regs[0], op);
        assert.equal(vm.flags() & 1n, ref.regs[17] & 1n, op);
        for (let i = 488; i < 536; ++i)
          assert.equal(vm.getData(i), ref.pages[0][i], op + " index " + index + " address " + i);
      }
    }
  }
});

test("scan and count instructions use operand width for zero and flags", () => {
  for (const [width,prefix] of [[16,"66"],[32,""],[64,"48"]]) {
    const input = snippet(["bc","bd","b8","bc","bd"].map((op, i) =>
      (i >= 2 ? "f3" : "") + prefix + "0f" + op + "c1").join(" "));
    const mod = modules[1][1];
    const engines = [initialize(mod,input),translated(mod,input),translated(mod,input,{tier:2})];
    for (const n of [0n,1n,0x10000n,0x8080400020000010n,0xf00ff00f00000000n,-1n]) {
      const x = BigInt.asUintN(width,n);
      const number = x.toString(2);
      const high = x ? number.length - 1 : -1;
      const low = x ? number.length - number.lastIndexOf("1") - 1 : width;
      for (const vm of engines) {
        vm.put(PC,input.entry);
        vm.put(1,n);
        for (const [i, value] of [low,high,number.replaceAll("0","").length,low,width-1-high].entries()) {
          vm.setFlags(0xad7n);
          vm.put(0,0x1200000034560000n);
          assert.equal(vm.run(1n),1n);
          if (x || i >= 2)
            assert.equal(vm.get(0),BigInt(value) | (width === 16 ? 0x1200000034560000n : 0n));
          const mask = i < 2 ? 64n : i === 2 ? 0x8d5n : 65n;
          assert.equal(vm.flags() & mask, i < 3 ? (!x ? 64n : 0n) : (!x ? 1n : value ? 0n : 64n));
        }
      }
    }
  }
});

test("legacy SSE lanes and scalar move upper halves agree across tiers", t => {
  const check = checkpoints(t, "vector");
  const ops = [
    "660f54c1", "660fdbc1", "660f55c1", "660fdfc1", "660f56c1", "660febc1",
    "660f57c1", "660fefc1", "660ffcc1", "660ffdc1", "660ffec1", "660fd4c1",
    "660ff8c1", "660ff9c1", "660ffac1", "660ffbc1", "660fd5c1", "660f3840c1",
    "660f74c1", "660f75c1", "660f76c1", "660f3829c1", "660f64c1", "660f65c1",
    "660f66c1", "660f3837c1", "660fdac1", "660fdec1", "660feac1", "660feec1",
    "660fe0c1", "660fe3c1", "660fdcc1", "660fddc1", "660fd8c1", "660fd9c1",
    "660fecc1", "660fedc1", "660fe8c1", "660fe9c1",
    "0f57c1", "f30f10c1", "f20f11c8", "f30f7ec1", "660fd6c8",
    "660fd7c1", "660f50c1", "0f50c1", "660f60c1", "660f61c1", "660f62c1", "660f6cc1",
    "660f68c1", "660f69c1", "660f6ac1", "660f6dc1", "0f14c1", "0f15c1", "660f14c1", "660f15c1",
    "660f70c11b", "f20f70c139", "f30f70c14e", "0fc6c1ce", "660fc6c102",
    "660f71f005", "660f71e017", "660f71d003", "660f72f020", "660f72e01f", "660f72d00f",
    "660f73f038", "660f73d040", "660f73d803", "660f73f809", "660f73d810", "660f73f8ff",
    "660fd1c1", "660fd2c1", "660fd3c1", "660fe1c1", "660fe2c1", "660ff1c1", "660ff2c1", "660ff3c1",
    "660f63c1", "660f67c1", "660f6bc1", "660f382bc1",
    "660fe4c1", "660fe5c1", "660ff5c1",
    "0f16c1", "0f12c1", "0f1603", "0f1203", "0f1303", "0f1703", "660f1603", "660f1203", "660f1303", "660f1703", "f20f12c1", "f30f12c1", "f30f16c1",
    "660fc5c104", "660fc4c18f", "660fc40307", "660f3a14c10f", "660f3a150304", "660f3a16c103",
    "66480f3a1603ff", "660f3a170302", "660f3a20c706", "660f3a220303", "66480f3a22c101",
    "660ff4c1", "660f3828c1", "660ff403", "660f382803",
    "660f3810c1", "660f3814c1", "660f3815c1", "660f3817c1", "660f3820c1", "660f3821c1",
    "660f3822c1", "660f3823c1", "660f3824c1", "660f3825c1", "660f3830c1", "660f3831c1",
    "660f3832c1", "660f3833c1", "660f3834c1", "660f3835c1", "660f3838c1", "660f3839c1",
    "660f383ac1", "660f383bc1", "660f383cc1", "660f383dc1", "660f383ec1", "660f383fc1",
    "660f3841c1", "660f3a0cc106", "660f3a0dc101", "660f3a0ec174", "660f3a0fc109", "660f3a0fc118",
    "660f3a0fc123", "660f3a21c1b2",
    "660f3800c1", "660f3800c0", "660f380003",
    "660f3801c1", "660f3802c1", "660f3803c1", "660f3804c1", "660f3805c1", "660f3806c1",
    "660f3807c1", "660f3808c1", "660f3809c1", "660f380ac1", "660f380bc1", "660f381cc1",
    "660f381dc1", "660f381ec1", "660f3a42c102", "660f3a42c107",
    "660ff6c1", "f20ff003",
    "0f1003", "0f2803", "660f2903", "f30f1003", "f20f1103", "660ffe03",
  ];
  const input = snippet(ops.join(" "));
  const oracle = reference(input);
  const mod = modules[1][1];
  const engines = [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })];
  let state = 0xeec54903cfeda44en;
  const random = () => state = unsigned(state * 6364136223846793005n + 1n);
  oracle.regs[3] = input.dataBase;
  for (const vm of engines) vm.put(3, input.dataBase);
  for (let trial = 0; trial < 12; ++trial) {
    oracle.regs[16] = input.entry;
    for (const vm of engines) vm.put(16, input.entry);
    for (const op of ops) {
      for (let i = 0; i < 4; ++i) {
        const value = trial ? random() : 0x80ff00017fff0000n;
        oracle.xmm[(i >> 1) * 4 + (i & 1)] = value;
        for (const vm of engines) vm.put(26 + i, value);
      }
      assert.equal(oracle.interpret(1), 1, op);
      check.state(oracle);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, oracle, op + " trial " + trial);
      }
    }
  }
});

function paged(mod, input, options) {
  const memory = new WebAssembly.Memory({ initial: 2n, maximum: 2n, address: "i64", shared: true });
  const space = new PageSpace(mod, memory);
  const {reference: useReference, tagOffset, ...settings} = options ?? {};
  if (tagOffset) space.tagOffset=tagOffset;
  if (settings.pages?.autoPasses) {
    space.epochAddress=2048n;
    const epoch=new BigUint64Array(memory.buffer,2048,1);
    const map=space.map.bind(space);
    space.map=(...args)=>{map(...args);Atomics.store(epoch,0,space.epoch());};
  }
  const config = { space, maximum: 2n, ...settings };
  const cpu = useReference ? new ReferenceCpu(config) : new PagedCpu(mod, config);
  const data = new Uint8Array(memory.buffer);
  for (let i = 0; i < input.bytes.length; i += 4096) {
    data.set(input.bytes.subarray(i, i + 4096), 4096 + i * 2);
    space.map(input.start + BigInt(i), BigInt(4096 + i * 2), 5);
  }
  for (let i = 0; i < input.data.length; i += 4096) {
    data.set(input.data.subarray(i, i + 4096), 98304 - i * 2);
    space.map(input.dataBase + BigInt(i), BigInt(98304 - i * 2), 3);
  }
  writeFlags(cpu.frame, 0x202n);
  cpu.frame[4] = input.sp;
  cpu.frame[PC] = input.entry;
  return { cpu, space, data, get: i => cpu.frame[i], flags: () => readFlags(cpu.frame),
    stop: () => Number(cpu.frame[STOP]), run: n => cpu.run(n),
    getData: i => data[98304 - (i & ~4095) * 2 + (i & 4095)] };
}

// Run the public caller, leaf and consumer separately in the same
// instance. Reconstruct independent entry from the reference prefix.
// Every cut compares the exact retired prefix, then resumes through T0.
function privateCallCase(longMode,body,sites,{policy="live",seed=()=>{},lease=false,observe,split=false,cacheRights=3,remap=false}={}) {
  const mod=modules[1][1],compile=createPulmuOptimizer(mod);
  const start=longMode?0x140001000n:0x401000n,origin=start+4096n;
  const dataBase=longMode?0x400000000n:0x300000n;
  const input={start,entry:start,bytes:Buffer.alloc(12288,0xcc),dataBase,sp:dataBase+256n,data:Buffer.alloc(split?8192:4096)};
  input.bytes.set(snippet(body.join(" ")).bytes,4096);
  const entries=sites.map(({before,after},i)=>{
    const at=i*8192,pre=snippet(before.join(" ")).bytes;
    const next=at+pre.length+5;
    input.bytes.set(pre,at);
    input.bytes[next-5]=0xe8;
    input.bytes.writeInt32LE(4096-next,next-4);
    input.bytes.set(snippet(after.join(" ")).bytes,next);
    return [start+BigInt(at),start+BigInt(next)];
  });
  const pages=[origin,start,start+8192n].slice(0,sites.length+1);
  const group=compile({tier:"tier2",shared:2,longMode,maximum:2n,atomicEpoch:true,measure:true,
    entries:[0n,...entries.map(([pc])=>pc-origin)],edges:[],directCalls:policy,countPasses:true,
    windows:pages.map(p=>({delta:p-origin,length:4096})),
    bytes:Buffer.concat(pages.map(p=>input.bytes.subarray(Number(p-start),Number(p-start)+4096)))});
  assert(group.module,policy);
  const lock=32768n,mask=448n,epochAddress=50000n;
  const options={longMode,lock,lockMask:mask,versionedLocks:true};
  const vm=paged(mod,input,{...options,tier:0,tagOffset:2048});
  const ref=paged(mod,input,{...options,reference:true});
  const frame=vm.cpu.frame,space=vm.space;
  const env={memory:space.memory,version:space.codeVersion,page:space.page,epochAddress,tagOffset:2048};
  bindEngine(Compiler.execution(mod),env,{frame:0n,shared:2});
  const memory=new BigUint64Array(vm.data.buffer),epoch=space.epoch();
  memory[Number(epochAddress/8n)]=epoch;
  const initial=frame.slice(),host=98304,words=new DataView(ref.data.buffer,host,4096);
  const api=new WebAssembly.Instance(group.module,{env}).exports;
  const forwarded=()=>[
    api.m?.value??0n,api.n?.value??0n,api.r?.value??0n,api.s?.value??0n,
  ];
  const page=side=>side.data.subarray(split?host-8192:host,host+4096);
  const match=label=>{
    assert.deepEqual(frame,ref.cpu.frame,label);
    assert.deepEqual(page(vm),page(ref),label);
  };
  for(const [i,{before,steps,after,check,fault,faultDelta=8192n,faultStop=7n,numeric,changed}] of sites.entries()) {
    const [pc,ret]=entries[i],pre=before.length+1,total=pre+steps+(changed?0:after.length);
    let guarded=false,splitCall=false;
    for(const [entry,offset,count] of [[pc,0,total],[origin,pre,steps],[ret,pre+steps,after.length]]) {
      if((changed && entry===ret) || (fault!==undefined && fault<offset))continue;
      for(let cut=0;cut<=count+1;++cut) {
        const label=[policy,longMode,i,offset,cut].join("/");
        const f=ref.cpu.frame;
        f.set(initial);
        f[PC]=pc;
        f[LOCK]=lock;
        f[LOCK_MASK]=mask;
        f[MXCSR]=0x1f80n;
        f[FCW]=0x37fn;
        f[FTW]=0xffffn;
        page(ref).fill(0xa5);
        seed(f,words,i,dataBase);
        if(offset)assert.equal(ref.run(BigInt(offset)),BigInt(offset),label);
        assert.equal(f[PC],entry,label);
        frame.set(f);
        page(vm).set(page(ref));
        cacheTranslation(memory,256,dataBase,BigInt(host),cacheRights,lock,mask);
        if(split)cacheTranslation(memory,256,dataBase+4096n,BigInt(host-8192),3,lock,mask);
        env.leaseTags.value=lease?2048:0;
        const prev=observe && forwarded();
        const n=api.f(0n,origin,epoch,0n,BigInt(cut));
        if(observe)observe(prev,forwarded(),offset,n,label,i,api);
        assert(n>=0n && n<=BigInt(Math.min(count,cut)),label);
        // A checked access can deopt just before the fault. Compare its
        // committed prefix first, then reproduce the fault through T0.
        if(fault!==undefined && offset+Math.min(cut,count)>fault && frame[STOP]===faultStop) {
          const done=BigInt(fault-offset);
          assert.equal(n,done,label+" fault count");
          assert.equal(ref.run(BigInt(cut)),done,label);
          assert.equal(f[FAULT],dataBase+faultDelta,label);
          match(label+" fault");
          continue;
        }
        if((fault!==undefined || split) && frame[STOP]===26n) {
          if(split && !offset && cut>count) {
            splitCall=n<BigInt(pre);
            guarded=n<BigInt(pre+steps);
          }
          frame[STOP]=frame[FAULT]=0n;
        } else if(numeric && frame[STOP]===27n) {
          numeric();
          assert(n<BigInt(cut),label);
          assert.equal(frame[FAULT],origin,label+" guard owner");
          assert(frame[PC]===origin || frame[PC]===origin+2n,label+" numeric restart");
          assert.equal(n+BigInt(offset),BigInt(pre)+BigInt(frame[PC]!==origin),label);
          frame[STOP]=frame[FAULT]=0n;
          if(!offset && cut>count)guarded=true;
        } else if(fault!==undefined)assert(n<=BigInt(fault-offset),label);
        else if(cut>count)assert.equal(n,BigInt(count),label);
        assert([0n,1n,24n].includes(frame[STOP]),label+" stop "+frame[STOP]);
        frame[STOP]=0n;
        if(n)assert.equal(ref.run(n),n,label);
        match(label+" exit");
        const left=BigInt(total-offset)-n;
        if(left) {
          const expected=fault===undefined?left:BigInt(fault-offset)-n;
          assert.equal(vm.run(left),expected,label);
          assert.equal(ref.run(left),expected,label);
          if(fault!==undefined) {
            assert.equal(f[STOP],faultStop,label+" precise fault");
            assert.equal(f[FAULT],dataBase+faultDelta,label);
          }
          match(label+" resume");
        }
        check?.(frame,label);
      }
    }
    assert.equal(api[String.fromCharCode(65+2*i)].value>0n,!splitCall && (fault===undefined || fault>=pre));
    assert.equal(api[String.fromCharCode(66+2*i)].value>0n,!guarded && !changed && (fault===undefined || fault>=pre+steps));
  }
  if(remap) {
    // First commit CALL or RET through this very instance. On re-entry
    // preserve the virtual SP but replace its frame and saved value.
    const word=longMode?8:4,alternate=host-8192;
    const [pc,ret]=entries[0];
    for(const [budget,next,slot] of [[2n,origin,0],[4n,ret,3]]) {
      const f=ref.cpu.frame;
      for(const side of [vm,ref])side.space.map(dataBase,BigInt(host),3);
      f.set(initial);
      f[PC]=pc;
      f[LOCK]=lock;
      f[LOCK_MASK]=mask;
      f[1]=0x11223344n;
      frame.set(f);
      cacheTranslation(memory,256,dataBase,BigInt(host),3,lock,mask);
      env.leaseTags.value=2048;
      function run(n) {
        const current=space.epoch();
        Atomics.store(memory,Number(epochAddress/8n),current);
        assert.equal(api.f(0n,origin,current,0n,n),n);
        frame[STOP]=0n;
        assert.equal(ref.run(n),n);
        match("remap "+n);
      }
      run(budget);
      assert.equal(frame[PC],next);
      for(const side of [vm,ref]) {
        side.space.map(dataBase,BigInt(alternate),3);
        side.data.copyWithin(alternate,host,host+4096);
        new DataView(side.data.buffer).setUint32(alternate+256-word,0x44332211,true);
      }
      cacheTranslation(memory,256,dataBase,BigInt(alternate),3,lock,mask);
      const before=forwarded();
      run(2n);
      assert.deepEqual(forwarded(),before);
      assert.equal(frame[slot],0x44332211n);
      assert.deepEqual(vm.data.subarray(alternate,alternate+4096),ref.data.subarray(alternate,alternate+4096));
    }
  }
  const [contract]=WebAssembly.Module.customSections(group.module,"pulmu:abi");
  return new Uint8Array(contract);
}

test("private flag transfers preserve carry, zero-count shifts and flags exposed by an interrupted RET",()=>{
  for(const wide of [false,true]) {
    const policy="flags";
    for(const [op,carry,result] of [
      ["83d000",1,0n], // ADC EAX, 0 consumes CF
      ["83d800",0,0xffffffffn], // SBB EAX, 0
    ]) {
      const contract=privateCallCase(wide,[op,"c3"],[{
        before:["b8ffffffff",carry?"f9":"f8"],steps:2,after:["7400"],
        check(f,label){
          assert.equal(f[0],result,label);
          assert.equal(f[20],BigInt(carry),label);
        },
      }],{policy});
      // The only live flag on entry is CF. Only ZF is tested after RET.
      assert.equal(contract[3],1);
      assert.equal(contract[6],8);
    }
    for(const [op,carry] of [["ffc2",true],["ffca",false]]) {
      privateCallCase(wide,[op,"c3"],[{
        before:["ba01000000","b805000000",carry?"f9":"f8"],steps:2,after:["83d000","eb00"],
        check(f,label){assert.equal(f[0],carry?6n:5n,label);},
      }],{policy});
    }
    for(const amount of [0,1,31,32]) {
      privateCallCase(wide,["d3e2","c3"],[{
        before:["ba01000000","b9"+amount.toString(16).padStart(2,"0")+"000000","39c0","f9"],
        steps:2,after:["0f92c0","7400"],
        check(f,label){
          assert.equal(f[0]&255n,amount%32?0n:1n,label);
          assert.equal(f[20],amount%32?0n:1n,label);
        },
      }],{policy});
    }
    // Both return arms reach a different last arithmetic definition.
    // A short consumer or its independent entry must not borrow a
    // previous capture, even across calls in the same Wasm instance.
    const distinct=privateCallCase(wide,["85d2","7504","83c001","c3","83e802","c3"],
      [0,1].map(i=>({before:["b8ffffffff",i?"ba01000000":"ba00000000"],steps:4,
        after:["89c1","85c0","eb00"]})),{policy});
    assert.equal(distinct.at(-1),2);
    // INC replaces five bits. CF must still feed the following ADC.
    const partial=privateCallCase(wide,["83c001","c3"],[{
      before:["b8ffffffff","ba03000000"],steps:2,after:["ffc2","83d200","eb00"],
      check(f,label){assert.equal(f[2],5n,label);},
    }],{policy});
    assert(partial.at(-1)>0);
    const keep=privateCallCase(wide,["83c001","c3"],[{
      before:["b8ffffffff","b900000000"],steps:2,after:["d3e2","0f92c0","eb00"],
      check(f,label){assert.equal(f[0]&255n,1n,label);},
    }],{policy});
    assert.equal(keep.at(-1),0);
    // Each width has a different carry and sign definition. The next
    // TEST kills all six bits only if the consumer actually retires it.
    for(const op of ["0401","6683c001","83c001",...(wide?["4883c001"]:[])]) {
      const contract=privateCallCase(wide,[op,"c3"],[{
        before:[wide?"48b8ffffffffffffffff":"b8ffffffff"],steps:2,after:["85c0","eb00"],
      }],{policy});
      assert(contract.at(-1)>0,"Missing delayed flag definition for "+op);
    }
  }
});

// Decode the private signature, including each public continuation.
// The last two bytes describe lazy flag recovery, independently of SIMD.
function typedCalls(contract,count=1) {
  assert([3,4,5,6].includes(contract[0]));
  let at=1;
  function lanes() {
    return Array.from({length:contract[at++]},()=>[contract[at++],contract[at++]]);
  }
  const signatures=Array.from({length:count+1},()=>{
    const pc=contract[at+2]&64,status=contract[at+5]&64;
    at+=6;
    const sig={args:lanes(),returns:lanes()};
    if(pc)sig.pc=true;
    if(status)sig.status=true;
    if(contract[0]>=5)sig.words=[contract[at++],contract[at++]];
    if(contract[0]>=6)sig.pages=[contract[at++],contract[at++]];
    return sig;
  });
  if(contract[0]>=4)signatures[0].kept=Array.from({length:contract[at++]},()=>contract[at++]);
  assert.equal(at,contract.length-2);
  return signatures;
}

test("private XMM edges preserve scalar payloads, live upper lanes and packed integer bits",()=>{
  const policy="simd";
  const payloads=[
    [0x7ff000007f834567n,0xfff8000000000001n], // signaling and quiet NaNs
    [0x8000000000000000n,0x8000000080000000n],
    [0x0000000000000001n,0x8000000000000001n],
    [0x7ff8123480000000n,0xfedcba9876543210n],
  ];
  for(const wide of [false,true])for(const [bits,upper] of payloads) {
    const seed=f=>{
      for(let i=0;i<32;++i)f[XMM+i]=0x13579bdf00000abcn+BigInt(i);
      f[XMM+2]=bits;
      f[XMM+3]=upper;
    };
    // XMM1 -> XMM0 -> XMM2 -> XMM3, with the call and RET between moves.
    for(const [prefix,kind] of [["f30f10",0x7d],["f20f10",0x7c],["660f6f",0x7b]]) {
      const contract=privateCallCase(wide,[prefix+"d0","c3"],[{
        before:[prefix+"c1"],steps:2,after:[prefix+"da","eb00"],
        check(f,label){
          const mask=kind===0x7d?0xffffffffn:0xffffffffffffffffn;
          assert.equal(f[XMM+6]&mask,bits&mask,label);
          if(kind===0x7b)assert.equal(f[XMM+7],upper,label);
        },
      }],{policy,seed});
      assert.deepEqual(typedCalls(contract),[
        {args:[[XMM,kind]],returns:[[XMM+4,kind]]},
        {args:[[XMM+4,kind]],returns:[]},
      ]);
    }
    // The first writer replaces the high dword. A later MOVSS alone
    // cannot prove that the original high bits are still in the frame.
    const high=privateCallCase(wide,["f30f10d0","c3"],[{
      before:["f20f10c1","f30f10c4"],steps:2,after:["660f7ed0","eb00"],
    }],{policy,seed});
    assert.deepEqual(typedCalls(high)[0],{args:[[XMM,0x7c]],returns:[[XMM+4,0x7d]]});
    // Different consumers of one result require a packed result and
    // a scalar projection. A short budget can stop before either write.
    const split=privateCallCase(wide,["660f6fd0","83c001","c3"],[
      {before:["660f6fc1"],steps:3,after:["660f6fda","85c0","eb00"]},
      {before:["660f6fc1"],steps:3,after:["660f7ed1","85c0","eb00"]},
    ],{policy,seed});
    assert.deepEqual(typedCalls(split,2),[
      {args:[[XMM,0x7b]],returns:[[XMM+4,0x7b]]},
      {args:[[XMM+4,0x7b]],returns:[]},
      {args:[[XMM+4,0x7c]],returns:[]},
    ]);
    assert(split.at(-1)>0);
    if(wide) {
      const top=privateCallCase(true,["66410f6fd7","c3"],[{
        before:["66440f6ff9"],steps:2,after:["660f6fda","eb00"],
      }],{policy,seed});
      assert.deepEqual(typedCalls(top)[0].args,[[XMM+30,0x7b]]);
    }
  }
});

test("private XMM edges use the active MXCSR at the arithmetic instruction",()=>{
  for(const wide of [false,true])for(const control of [0x1f80n,0x3f80n,0x9fc0n,0x7f80n]) {
    for(const bits of [1n,0x7f812345n,0x80000000n,0x3f800001n]) {
      const contract=privateCallCase(wide,["f30f58d0","c3"],[{
        before:["f30f10c1"],steps:2,after:["660f7ed0","eb00"],
      }],{policy:"simd",seed(f){
        f[MXCSR]=control;
        f[XMM]=0xabcdef0123456789n;
        f[XMM+2]=bits;
        f[XMM+4]=0xdeadbeef33000000n;
        f[XMM+5]=0x8000ffff76543210n;
      }});
      assert.deepEqual(typedCalls(contract)[0],{args:[[XMM,0x7d]],returns:[[XMM+4,0x7d]]});
    }
  }
});

test("private XMM state survives a fault before RET and before the first consumer",()=>{
  for(const wide of [false,true])for(const leaf of [false,true]) {
    const body=leaf?["660f6fd0","8b03","c3"]:["660f6fd0","c3"];
    const policy="simd";
    const contract=privateCallCase(wide,body,[{
      before:["660f6fc1"],steps:body.length,
      after:[...(leaf?[]:["8b03"]),"660f6fda","eb00"],fault:leaf?3:4,
    }],{policy,seed(f,words,i,base) {
      f[3]=base+8192n;
      f[XMM+2]=0x7ff8123480000000n;
      f[XMM+3]=0xf0e1d2c3b4a59687n;
    }});
    assert.deepEqual(typedCalls(contract)[0].returns,[[XMM+4,0x7b]]);
  }
});

test("private x87 calls retain exact extended payloads, logical TOP and physical tags",()=>{
  const policy="x87";
  const kinds=[
    [0x8000000000000001n,0x3fff],
    [0x8000000000000042n,0x7ffe],
    [0xc000000000000055n,0x7fff],
    [0x0000000000000001n,0x0000],
    [0n,0x8000],
  ];
  for(const wide of [false,true])for(const top of [0,3,7])for(const [bits,sign] of kinds) {
    const before=["db2b"],after=["db7b10","dfe0","eb00"];
    const seed=(f,w,index,base)=>{
      f[3]=base;
      f[FSW]=BigInt(top<<11)|0x20n;
      for(let i=0;i<8;++i){
        f[ST+2*i]=0x813456789abcde00n+BigInt(i);
        f[ST+2*i+1]=0x3ffen;
      }
      w.setBigUint64(0,bits,true);
      w.setUint16(8,sign,true);
    };
    // Both RETs and both external consumers can observe a different
    // result. A transfer rotates neither the payload nor the tag word.
    const contract=privateCallCase(wide,["85d2","7503","d9e0","c3","d9e1","c3"],
      [0,1].map(i=>({before:[...before,i?"ba01000000":"31d2"],steps:4,after,
        check(f,label){
          assert.equal((Number(f[FSW])>>11)&7,top,label);
          assert.equal(f[FTW],0xffffn,label);
        },
      })),{policy,seed});
    const [callee]=typedCalls(contract,2);
    assert(callee.args.some(([s,k])=>s===ST && k===0x7b));
    assert(callee.args.some(([s,k])=>s===FSW && k===0x7b));
    assert(callee.returns.some(([s,k])=>s===ST && k===0x7b));
    assert(!callee.args.some(([s])=>s>ST));
  }
});

test("private x87 calls respect the precision word and propagate stack rotations",()=>{
  let guards=0;
  for(const wide of [false,true])for(const cw of [0x007f,0x027f,0x037f,0x077f,0x0b7f,0x0f7f]) {
    const policy="x87";
    const seed=(f,w,i,base)=>{
      f[3]=base;
      f[FSW]=5n<<11n;
      w.setUint16(32,cw,true);
      w.setBigUint64(0,0x8000000000000000n,true);
      w.setUint16(8,0x3fc9,true); // 2^-54
    };
    // FLDCW / FLD1 / FLD m80. FXCH / FADDP in the callee.
    const contract=privateCallCase(wide,["d9c9","dec1","c3"],[{
      before:["d96b20","d9e8","db2b"],steps:3,numeric(){++guards;},after:["db7b10","dfe0","eb00"],
      check(f,label){
        assert.equal(f[FCW],BigInt(cw),label);
        assert.equal(f[FTW],0xffffn,label);
      },
    }],{policy,seed});
    const [callee]=typedCalls(contract);
    assert(callee.args.some(([s,k])=>s===FCW && k===0x7e));
    assert(callee.args.some(([s,k])=>s===ST && k===0x7b));
    assert(callee.args.some(([s,k])=>s===ST+2 && k===0x7b));
    assert(!callee.args.some(([s])=>s>ST+2));
    assert(callee.returns.some(([s])=>s===ST));
  }
  assert(guards>0,"Expected a precise restart for the guarded x87 arithmetic");
});

test("private x87 calls expose the precise register image to FXSAVE",()=>{
  for(const wide of [false,true])for(const top of [0,5]) {
    const contract=privateCallCase(wide,["d9e0","c3"],[{
      before:["db2b"],steps:2,after:["0fae8300020000","eb00"],
    }],{policy:"x87",seed(f,w,i,base){
      f[3]=base;
      f[FSW]=BigInt(top<<11)|0x20n;
      f[FTW]=0xffffn ^ (3n<<BigInt(((top+1)&7)*2));
      f[ST+2]=0x8200000000000003n;
      f[ST+3]=0x3fffn;
      w.setBigUint64(0,0x8000000000000001n,true);
      w.setUint16(8,0x3fff,true);
    }});
    assert(typedCalls(contract)[0].returns.some(([s,k])=>s===ST && k===0x7b));
  }
});

test("private x87 recovery keeps an unconsumed ST result at either side of RET",()=>{
  for(const wide of [false,true])for(const leaf of [false,true]) {
    const body=leaf?["d9e0","8b03","c3"]:["d9e0","c3"];
    privateCallCase(wide,body,[{
      before:["d9e8"],steps:body.length,
      after:[...(leaf?[]:["8b03"]),"ddd8","eb00"],fault:leaf?3:4,
    }],{policy:"x87",seed(f,words,i,base){f[3]=base+8192n;}});
  }
});

test("private calls keep GPRs and individual flags with the sender until the correct return",()=>{
  const policy="hold";
  for(const wide of [false,true]) {
    // ESI is also read in the leaf, EDI is only read on the second
    // continuation. INC preserves CF for the first ADC.
    const contract=privateCallCase(wide,["89f0","ffc0","c3"],[
      {before:["be37000000","f9"],steps:3,after:["11f0","eb00"],
        check(f,label){assert.equal(f[0],112n,label);}},
      {before:["bf09000000","be01000000","f8"],steps:3,after:["01f8","eb00"],
        check(f,label){assert.equal(f[0],11n,label);}},
    ],{policy});
    const [callee]=typedCalls(contract,2);
    assert.deepEqual(callee.kept,[6,7,17]);
    assert.equal(contract[1]&0xc0,0x40,"Only ESI is a callee input");
    // Only one RET changes ESI, but an exit after its byte merge must
    // still commit that result. A union of preserved sets would be wrong.
    const two=privateCallCase(wide,["85d2","7501","c3","66be0900","c3"],
      [0,1].map(i=>({before:["be11000100",i?"ba01000000":"31d2"],steps:3+i,after:["89f0","eb00"],
        check(f,label){assert.equal(f[0],i?65545n:65553n,label);}})),{policy});
    assert(!typedCalls(two,2)[0].kept?.includes(6));
    assert.equal(two[4]&0x40,0x40);
    const fault=privateCallCase(wide,["8b03","c3"],[{
      before:["be23000000"],steps:2,after:["89f0","eb00"],fault:2,
    }],{policy,seed(f,words,i,base){f[3]=base+8192n;}});
    assert.deepEqual(typedCalls(fault)[0].kept,[6]);
  }
});

test("private calls distinguish kept vector halves, x87 images and values changed by the callee",()=>{
  const policy="hold";
  for(const wide of [false,true]) {
    // Return the changed low half, keep the original high half.
    const contract=privateCallCase(wide,["f20f10c2","c3"],[{
      before:["660f6fc1"],steps:2,after:["660f6fd8","eb00"],
      check(f,label){
        assert.equal(f[XMM+6],0x8000000000000000n,label);
        assert.equal(f[XMM+7],0x7ff81234ff813333n,label);
      },
    }],{policy,seed(f) {
      f[XMM+2]=0x12345678n;
      f[XMM+3]=0x7ff81234ff813333n;
      f[XMM+4]=0x8000000000000000n;
    }});
    const [leaf,consumer]=typedCalls(contract);
    assert.deepEqual(leaf.kept,[XMM+1]);
    assert.deepEqual(leaf.returns,[[XMM,0x7c]]);
    assert.deepEqual(consumer.args,[[XMM,0x7b]]);
    const stack=privateCallCase(wide,["31c0","c3"],[{
      before:["d9e8"],steps:2,after:["db7b10","dfe0","eb00"],
      check(f,label){assert.equal(f[FTW],0xffffn,label);},
    }],{policy,seed(f,w,i,base){f[3]=base;}});
    const held=typedCalls(stack)[0].kept;
    assert(held.includes(ST)&&held.includes(ST+1)&&held.includes(FTW)&&held.includes(FSW));
    assert(!held.includes(ST+2));
  }
});

test("private stack words cross CALL and RET only on a checked private mapping",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    const policy="stack";
    const width=wide?8:4,offset=wide?"08":"04",prefix=wide?"48":"";
    const load=prefix+"8b4424"+offset,write=prefix+"895424"+offset;
    const input=wide?0x8020100088776655n:0x88776655n;
    const output=wide?0x1122334400000000n:0x11220000n;
    let seen=0;
    // PUSH RCX. The callee reads that argument, then writes an output
    // to the same slot. A public invocation must fetch the actual bytes.
    const abi=privateCallCase(wide,[load,write,"c3"],[{
      before:["51"],steps:3,after:[prefix+"8b1c24","eb00"],
      check(f,label){assert.equal(f[0],input,label);assert.equal(f[3],output,label);},
    }],{policy,lease,seed(f){f[1]=input;f[2]=output;},
      observe(before,after,offset,done,label) {
        assert.deepEqual(after.map((v,i)=>Number(v-before[i])),
          [+(lease&&!offset&&done>=3n),+(lease&&!offset&&done>=6n),0,0],label);
        ++seen;
      }});
    assert(seen>0);
    assert.equal(abi[0],5);
    const [leaf,next]=typedCalls(abi);
    assert.deepEqual(leaf.words,[width,width]);
    assert.deepEqual(next.words,[width,0]);
  }
});

test("private stack arguments track SP deltas, multiple callers and RET cleanup",()=>{
  for(const wide of [false,true]) {
    const width=wide?8:4,prefix=wide?"48":"";
    const body=[prefix+"83ec10",prefix+"8b4424"+(wide?"18":"14"),prefix+"83c410",wide?"c20800":"c20400"];
    let hits=0;
    const abi=privateCallCase(wide,body,[
      {before:["55","8d4c2414","51","8d4e04"],steps:4,after:["89c1","eb00"],
        check(f,label){assert.equal(f[0],(wide?0n:0x300000n)+256n-BigInt(width)+20n,label);}},
      // This caller already has a stack argument in memory.
      {before:["31c9"],steps:4,after:["89c2","eb00"],
        check(f,label){assert.equal(f[0],91n,label);}},
    ],{policy:"stack",lease:true,seed(f,w){
      w.setBigUint64(256,91n,true);
    },observe(before,after,offset,n,label,site){
      const moved=after[0]-before[0];
      if(offset || site===1)assert.equal(moved,0n,label);
      hits+=Number(moved);
    }});
    assert.equal(typedCalls(abi,2)[0].words[0],width);
    assert(hits>0);
  }
});

test("private stack arguments reject unknown writes, overlaps, unproved SP and escaped aliases",()=>{
  for(const wide of [false,true]) {
    const prefix=wide?"48":"",read=prefix+"8b4424"+(wide?"08":"04");
    for(const extra of [["88542401"],[prefix+"8913"],[prefix+"89dc"],["64891424"]]) {
      const abi=privateCallCase(wide,[read,"c3"],[{
        before:["51",...extra],steps:2,after:["89c2","eb00"],
      }],{policy:"stack",lease:true,seed(f,w,i,base){
        f[1]=0x12345678n;f[2]=0x88n;f[3]=base+256n-(wide?8n:4n);
      }});
      assert(abi[0]<5);
    }
  }
});

test("private stack words never bypass a split, a failed CALL or an intervening alias",()=>{
  for(const wide of [false,true]) {
    const width=wide?8n:4n,prefix=wide?"48":"",read=prefix+"8b4424"+(wide?"08":"04");
    const policy="stack";
    const noHit=(before,after,offset,n,label)=>assert.deepEqual(after,before,label);
    // Slot crosses two nonadjacent host pages, or CALL pushes on
    // the page immediately below the one holding the argument.
    for(const shift of [2n,0n]) {
      privateCallCase(wide,[read,"c3"],[{
        before:["51"],steps:2,after:["89c2","eb00"],
      }],{policy,lease:true,split:true,observe:noHit,seed(f,w,i,base){
        f[4]=base+4096n+width-shift;f[1]=0x55667788n;
      }});
    }
    // The PUSH commits first. The CALL faults just below the page.
    privateCallCase(wide,[read,"c3"],[{
      before:["51"],steps:2,after:["89c2","eb00"],fault:1,faultDelta:-width,faultStop:8n,
    }],{policy,lease:true,observe:noHit,seed(f,w,i,base){
      f[4]=base+width;f[1]=0x55667788n;
    }});
    // A byte alias in the leaf changes a previously pushed argument.
    const abi=privateCallCase(wide,["885301",read,"c3"],[{
      before:["51"],steps:3,after:["89c2","eb00"],
      check(f,label){assert.equal(f[0],0x55661288n,label);},
    }],{policy,lease:true,observe:noHit,seed(f,w,i,base){
      f[1]=0x55667788n;f[2]=0x12n;f[3]=base+256n-width;
    }});
    assert(abi[0]<5);
  }
});

test("private stack results cannot arm the predicted consumer after the saved RET address changes",()=>{
  for(const wide of [false,true]) {
    const prefix=wide?"48":"",d=wide?"08":"04";
    const destination=wide?0x140001100n:0x401100n;
    const body=[prefix+"8b4424"+d,"c70424"+(wide?"00110040":"00114000"),prefix+"895424"+d,"c3"];
    let args=0n;
    const abi=privateCallCase(wide,body,[{
      before:["51"],steps:4,after:[prefix+"8b1c24","eb00"],changed:true,
      check(f,label){
        assert.equal(f[PC],destination,label);
        assert.equal(f[0],77n,label);
        assert.notEqual(f[3],11n,label);
      },
    }],{policy:"stack",lease:true,seed(f){f[1]=77n;f[2]=11n;},
      observe(before,after,offset,n,label){
        args+=after[0]-before[0];
        assert.equal(after[1],before[1],label);
      }});
    assert(args>0n);
    assert.equal(typedCalls(abi)[0].words[1],wide?8:4);
  }
});

test("private mapping proofs cross CALL and RET for the first eligible access only",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    const prefix=wide?"48":"",d=wide?"08":"04",width=wide?8:4;
    const read=prefix+"8b4424"+d,write=prefix+"895424"+d,receive=prefix+"8b1c24";
    const args=wide?0x8877665544332211n:0x44332211n;
    const output=wide?0xdeadbeef01234567n:0x81234567n;
    for(const readFirst of [false,true]) {
      // A write can consume a mapping and produce a word for the
      // continuation without trusting any unverified store operand.
      const body=readFirst?[read,write,"c3"]:[write,"c3"];
      let incoming=0,returned=0;
      const abi=privateCallCase(wide,body,[{
        before:["51"],steps:body.length,after:[receive,"eb00"],
        check(f,label){
          if(readFirst)assert.equal(f[0],args,label);
          assert.equal(f[3],output,label);
        },
      }],{policy:"pages",lease,seed(f){f[1]=args;f[2]=output;},
        observe(before,after,offset,n,label){
          const [argument,result,fromCall,fromRet]=after.map((v,i)=>Number(v-before[i]));
          const first=+(lease&&!offset&&n>2n),last=+(lease&&!offset&&n>BigInt(2+body.length));
          assert.deepEqual([argument,result,fromCall,fromRet],[readFirst?first:0,last,first,last],label);
          incoming+=fromCall;
          returned+=fromRet;
        }});
      const [leaf,next]=typedCalls(abi);
      assert.deepEqual(leaf.pages,[readFirst?1:2,1]);
      assert.deepEqual(next.pages,[1,0]);
      assert.deepEqual(leaf.words,[readFirst?width:0,width]);
      assert.equal(incoming>0,lease);
      assert.equal(returned>0,lease);
    }
  }
});

test("private mapping proofs never cross an address boundary or confer missing write permission",()=>{
  for(const wide of [false,true]) {
    const prefix=wide?"48":"",d=wide?"08":"04",read=prefix+"8b4424"+d;
    for(const mode of ["adjacent","split","read-tag","write-tag","same"]) {
      const same=mode==="same",split=mode==="split" || mode==="adjacent";
      let inputs=0,outputs=0;
      const abi=privateCallCase(wide,[read,"c3"],[{
        before:["31c0"],steps:2,after:[prefix+"891424","eb00"],
      }],{policy:"pages",lease:true,split,cacheRights:mode==="read-tag"?1:mode==="write-tag"?2:3,
        seed(f,w,i,base){
          f[4]=base+(mode==="adjacent"?4096n:mode==="split"?4094n:128n);
          f[2]=55n;
        },observe(before,after,offset,n,label){
          const hits=after.map((v,i)=>Number(v-before[i]));
          if(offset || !same)assert.deepEqual(hits,[0,0,0,0],label+" "+mode);
          inputs+=hits[2];outputs+=hits[3];
        }});
      const [leaf,next]=typedCalls(abi);
      assert.deepEqual(leaf.pages,[1,1]);
      assert.deepEqual(next.pages,[2,0]);
      assert.equal(inputs>0,same);
      assert.equal(outputs>0,same);
    }
  }
});

test("private mappings cannot follow a RET adjustment of a page or more",()=>{
  for(const wide of [false,true]) {
    const read=wide?"488b442408":"8b442404";
    const abi=privateCallCase(wide,[read,"c20010"],[{
      before:["31c0"],steps:2,after:[wide?"48891c24":"891c24","eb00"],
    }],{policy:"pages",lease:true,split:true,seed(f){f[3]=55n;},
      observe(before,after,offset,n,label){
        assert.equal(before[3],after[3],label);
      }});
    const [leaf,next]=typedCalls(abi);
    assert.deepEqual(leaf.pages,[1,0]);
    assert.deepEqual(next.pages,[0,0]);
  }
});

test("private mappings and values expire when a suspended stack is remapped",()=>{
  for(const wide of [false,true])
    privateCallCase(wide,[wide?"488b442408":"8b442404","c3"],[{
      before:["51"],steps:2,after:[wide?"488b1c24":"8b1c24","eb00"],
    }],{policy:"pages",lease:true,remap:true});
});

test("private mapping inputs stop at an unknown alias or a fault before the first stack use",()=>{
  for(const wide of [false,true])for(const fault of [true,false]) {
    const read=wide?"488b442408":"8b442404";
    const body=[fault?"8b03":"885301",read,"c3"];
    const abi=privateCallCase(wide,body,[{
      before:["51"],steps:3,after:["89c2","eb00"],fault:fault?2:undefined,
    }],{policy:"pages",lease:true,seed(f,w,i,base){
      f[1]=0x55667788n;f[2]=0x12n;f[3]=base+(fault?8192n:wide?248n:252n);
    }});
    assert(abi[0]<5);
  }
});

test("private budget clips only whole pieces of a fixed chain",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    const read=wide?"488b442408":"8b442404";
    let short=0;
    privateCallCase(wide,[read,"c3"],[{
      before:["51"],steps:2,after:["89c3","eb00"],
      check(f,label){assert.equal(f[3],0xf12566n,label);},
    }],{policy:"budget",lease,seed(f){f[1]=0xf12566n;},
      observe(before,after,offset,n,label,i,api){
        const cut=Number(label.split("/").at(-1)),end=offset?2:6;
        if(!offset) {
          // There is no reason to enter a body that cannot retire
          // even its first block. Count the actual direct crossings.
          assert.equal(api.A.value,BigInt(Math.max(0,cut-3)),label+" call count");
          assert.equal(api.B.value,BigInt(Math.max(0,cut-5)),label+" return count");
        }
        assert.equal(n,BigInt(Math.min(cut&~1,end)),label);
        if(!offset&&cut%2===1&&cut<end)++short;
      }});
    assert.equal(short,3);
  }
});

test("private budget preserves an early fault and both lengths of a conditional callee",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    privateCallCase(wide,["8b03","c3"],[{
      before:["31c0"],steps:2,after:["89c3","eb00"],fault:2,
    }],{policy:"budget",lease,seed(f,w,i,base){f[3]=base+8192n;}});
    privateCallCase(wide,["85c9","7403","83c001","c3"],
      [0,1].map(i=>({before:["31c0"],steps:3+i,after:["89c3","eb00"],
        check(f,label){assert.equal(f[3],BigInt(i),label);}})),
      {policy:"budget",lease,seed(f,w,i){f[1]=BigInt(i);}});
  }
});

test("private budget terminates the current chain when RET reenters its own body",()=>{
  for(const wide of [false,true]) {
    // A changed RET can target the very same callee. Reusing the
    // wrapper's proof on this back edge could underflow FUEL.
    privateCallCase(wide,["890c24","c3"],[{
      before:["31c0"],steps:2,after:["89c3","eb00"],changed:true,
      check(f,label){assert.equal(f[PC],wide?0x140002000n:0x402000n,label);},
    }],{policy:"budget",lease:true,seed(f){f[1]=wide?0x40002000n:0x402000n;}});
  }
});

test("private exits pass the resume PC only to unobservable continuations",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    const read=wide?"488b442408":"8b442404";
    const body=[read,"83c002","c3"];
    const abi=privateCallCase(wide,body,[
      {before:["51"],steps:3,after:["89c3","eb00"],check(f,label){assert.equal(f[3],57n,label);}},
      {before:["51"],steps:3,after:["8b1c24","eb00"],check(f,label){assert.equal(f[3],77n,label);}},
    ],{policy:"exit",lease,seed(f,w,i){f[1]=i?77n:55n;}});
    const [leaf,local,visible]=typedCalls(abi,2);
    assert(leaf.status);
    assert(!leaf.pc);
    assert(local.pc && !local.status);
    assert(!visible.pc && !visible.status);
  }
});

test("private exits keep precise faults, delayed flags and interrupted consumers",()=>{
  for(const wide of [false,true])for(const lease of [false,true]) {
    for(const early of [false,true]){
      const body=early?["83c001","8b03","c3"]:["83c001","c3"];
      const abi=privateCallCase(wide,body,[{
        before:["b8ffffffff"],steps:body.length,
        after:early?["85c0","eb00"]:["8b03","85c0","eb00"],
        fault:early?3:4,
      }],{policy:"exit",lease,seed(f,w,i,base){f[3]=base+8192n;}});
      assert(typedCalls(abi)[0].status);
    }
    privateCallCase(wide,["ffc9","75fc","c3"],[{
      before:["b908000000"],steps:17,after:["85c9","eb00"],
      check(f,label){assert.equal(f[1],0n,label);},
    }],{policy:"exit",lease});
  }
});

test("private call liveness follows all GPRs, partial writes and different RET arms",()=>{
  const byte=x=>x.toString(16).padStart(2,"0");
  for(const wide of [false,true]) {
    const ids=Array.from({length:wide?16:8},(_,i)=>i);
    const mask=rs=>rs.reduce((m,r)=>m|(1<<r),0);
    const pair=m=>[m&255,m>>8];
    // The fall-through reads the old AH and DX and overwrites EBX
    // completely. The taken arm updates a disjoint set of registers.
    const left=["b43c","66ba3412","bb78563412","c3"];
    const right=ids.filter(r=>r>=6).map(r=>(r>=8?"41":"")+"ff"+byte(0xc0+(r&7)));
    right.push("c3");
    const body=["f6c101","74"+byte(snippet(left.join(" ")).bytes.length),...left,...right];
    const consumers=ids.map(r=>(r>=8?"45":"")+"85"+byte(0xc0+9*(r&7)));
    const sites=[left,right].map((arm,i)=>({
      before:ids.filter(r=>r!==4).map(r=>(wide?(r>=8?"49":"48"):"")+byte(0xb8+(r&7))+
        (r===1 && i?"02000000":"01000000")+(wide?"efcdab89":"")),
      steps:2+arm.length,
      // Include an unmodified register in both sets of reads.
      after:[...consumers.filter((_,r)=>r===5 || (r&1)===i),"eb00"],
      check(f,label){
        const high=wide?0x89abcdef00000000n:0n;
        assert.equal(f[0],high+(i?1n:0x3c01n),label);
        assert.equal(f[2],high+(i?1n:0x1234n),label);
        assert.equal(f[3],i?high+1n:0x12345678n,label);
        assert.equal(f.at(wide?15:7),i?2n:high+1n,label);
      },
    }));
    const contract=privateCallCase(wide,body,sites);
    const inputs=mask(ids.filter(r=>r!==3 && r!==5));
    const outputs=mask(ids.filter(r=>r!==1 && r!==5));
    assert.deepEqual([...contract],[1,...pair(inputs),...pair(outputs),
      ...pair(outputs&0x5555),0,0,...pair(outputs&0xaaaa),0,0]);
    // A backedge carries a definition into the second trip. The first
    // trip still consumes the original counter and decrements it twice.
    const loop=privateCallCase(wide,["ffc9","75fc","c3"],[{
      before:["b902000000"],steps:5,after:["85c9","eb00"],
      check(f,label){assert.equal(f[1],0n,label);},
    }]);
    assert.deepEqual([...loop],[1,0x12,0,2,0,2,0,0,0]);
    // A fresh definition on every incoming edge eliminates an input.
    // No result is observed before the continuation kills it.
    const dead=privateCallCase(wide,["31d2","b907000000","c3"],[{
      before:["b917000000"],steps:3,after:["b90b000000","85c9","eb00"],
      check(f,label){assert.equal(f[1],11n,label);},
    }]);
    assert.deepEqual([...dead],[1,0x10,0,0,0,0,0,0,0]);
  }
});

// A private group has one implementation of the callee. Exercise
// two different return addresses through the same Wasm instance.
test("direct calls keep the callee public and return only to the matching live continuation",()=>{
  const mod=modules[1][1],compile=createPulmuOptimizer(mod);
  for(const longMode of [false,true]) {
    const start=longMode?0x140001000n:0x401000n,origin=start+4096n;
    const caller=[start+32n,start+8192n+64n],target=origin+128n;
    const dataBase=longMode?0x400000000n:0x300000n;
    const input={...snippet(""),start,entry:target,dataBase,sp:dataBase+256n,
      bytes:Buffer.alloc(12288,0xcc),data:Buffer.alloc(8192)};
    for(const [i,pc] of caller.entries()){
      const at=Number(pc-start);
      // MOV ECX, imm32 / CALL / TEST EAX, EAX / JNZ +2
      input.bytes.set(snippet(i?"b9ffffffff e800000000 85c0 7502":"b929000000 e800000000 85c0 7502").bytes,at);
      input.bytes.writeInt32LE(Number(target-pc-10n),at+6);
    }
    // Both branches can reach the callee PC. The fall-through JMP
    // must never enter the private callee through the CALL edge.
    input.bytes.set(snippet("85c0 751c e977100000").bytes,0);
    input.bytes.set(snippet("ebde").bytes,64);
    input.bytes.set(snippet("8d4101 c3").bytes,4224);
    const pages=[origin,start,start+8192n];
    const job={tier:"tier2",shared:2,longMode,maximum:2n,atomicEpoch:true,measure:true,
      entries:[target,...caller].map(pc=>pc-origin),edges:[],
      windows:pages.map(p=>({delta:p-origin,length:4096})),
      bytes:Buffer.concat(pages.map(p=>input.bytes.subarray(Number(p-start),Number(p-start)+4096)))};
    const lock=32768n,mask=448n,epochAddress=50000n;
    const options={longMode,lock,lockMask:mask,versionedLocks:true};
    const vm=paged(mod,input,{...options,tier:0,tagOffset:2048});
    const ref=paged(mod,input,{...options,reference:true});
    const frame=vm.cpu.frame,space=vm.space;
    const env={memory:space.memory,version:space.codeVersion,page:space.page,epochAddress,tagOffset:2048};
    bindEngine(Compiler.execution(mod),env,{frame:0n,shared:2});
    const memory=new BigUint64Array(vm.data.buffer),epoch=space.epoch();
    memory[Number(epochAddress/8n)]=epoch;
    const initial=frame.slice();
    function prepare(pc,sp) {
      frame.set(initial);
      frame[PC]=pc;
      frame[4]=sp;
      frame[0]=55n;
      frame[1]=11n;
      frame[LOCK]=lock;
      frame[LOCK_MASK]=mask;
      ref.cpu.frame.set(frame);
      for(let i=0;i<2;i++) {
        const at=98304-i*8192;
        cacheTranslation(memory,256,dataBase+BigInt(i*4096),BigInt(at),3,lock,mask);
        ref.data.fill(0xa5,at,at+4096);
        vm.data.fill(0xa5,at,at+4096);
      }
    }
    function match(label) {
      assert.deepEqual(frame,ref.cpu.frame,label);
      for(const at of [98304,90112])
        assert.deepEqual(vm.data.subarray(at,at+4096),ref.data.subarray(at,at+4096),label);
    }
    const policies=["dispatch","call","return","values","live","flags","simd","x87","hold","stack","pages","budget","exit"];
    for(const [index,policy] of policies.entries()) {
      const limit=Math.min(6,2+index*2);
      const group=compile({...job,directCalls:policy});
      assert(group.module,policy);
      assert.deepEqual(group.starts,[128n,...caller.flatMap(pc=>[pc-origin,pc+10n-origin])]);
      const prefixed={...job,directCalls:policy,callPrefix:true,countPasses:true,
        entries:[128n,-4096n,-4064n,-4092n]};
      const expanded=compile(prefixed);
      assert.deepEqual(expanded.starts,[128n,-4096n,-4054n]);
      assert(!compile({...prefixed,entries:[128n,-4096n,8256n]}).module);
      assert(!compile({...prefixed,entries:[128n,-4096n,-4064n,-4054n]}).module);
      assert(!compile({...prefixed,entries:[128n,-4096n,-4092n]}).module);
      const extended=new WebAssembly.Instance(expanded.module,{env}).exports;
      for (const take of [false,true])for (let budget=1;budget<=9;++budget) {
        prepare(start,input.sp);
        if(!take)frame[0]=ref.cpu.frame[0]=0n;
        const label=[longMode,"prefix",policy,take,budget].join("/");
        const n=extended.f(0n,origin,epoch,0n,BigInt(budget));
        assert(n<=BigInt(Math.min(take?limit+2:3,budget)),label);
        if(budget>=limit+2)assert.equal(n,BigInt(take?limit+2:3),label);
        if(!take)assert.equal(extended.A.value,0n,label);
        assert([0n,1n,24n].includes(frame[STOP]),label);
        frame[STOP]=0n;
        if(n)assert.equal(ref.run(n),n,label);
        match(label);
      }
      assert.equal(extended.A.value>0n,policy!=="dispatch");
      assert.equal(extended.B.value>0n,limit===6);
      // The hot call also has a second prefix and a direct entry.
      // A fourth entry JMPs to the target without executing a CALL.
      // The four counter pairs must remain independent even though
      // they all use the same sending function, callee and consumer.
      const many={...prefixed,callRoots:4,entries:[128n,-4096n,-4064n,-4032n,-4092n]};
      const grouped=compile(many);
      assert.deepEqual(grouped.starts,[128n,-4096n,-4054n,-4064n,-4032n,-4092n]);
      const receipt=WebAssembly.Module.customSections(grouped.module,"pulmu:calls");
      assert.deepEqual([...new Uint8Array(receipt[0])],[3,index+1,4,8]);
      const multi=new WebAssembly.Instance(grouped.module,{env}).exports;
      const silent=compile({...many,countPasses:false});
      const quiet=new WebAssembly.Instance(silent.module,{env}).exports;
      assert(!("A" in quiet));
      assert(silent.wasm.length<expanded.wasm.length*2);
      for (const callRoots of [0,1,2.5,5]) assert(!compile({...many,callRoots}).module);
      assert(!compile({...job,directCalls:policy,callRoots:2}).module);
      const expected=Array(8).fill(0n);
      for (const [i,[pc,extra]] of [[start,2],[caller[0],0],[start+64n,1],[start+4n,1]].entries()) {
        for (const instance of [multi,quiet]) for(let budget=0;budget<=9;++budget) {
          prepare(pc,input.sp);
          const label=[longMode,policy,"alias",i,budget].join("/");
          const n=instance.f(0n,origin,epoch,0n,BigInt(budget));
          const bound=i===3?1:extra+limit;
          assert(n<=BigInt(Math.min(bound,budget)),label);
          if(budget>=bound)assert.equal(n,BigInt(bound),label);
          assert([0n,1n,24n].includes(frame[STOP]),label);
          frame[STOP]=0n;
          if(n)assert.equal(ref.run(n),n,label);
          match(label);
          if(instance===multi && i!==3) {
            if(limit>=4 && budget>extra+2 && n>=BigInt(extra+2))expected[2*i]++;
            if(limit>=6 && budget>extra+4 && n>=BigInt(extra+4))expected[2*i+1]++;
          }
          assert.deepEqual(expected.map((_,k)=>multi[String.fromCharCode(65+k)].value),expected,label);
          if(i!==3) {
            const left=BigInt(extra+6)-n;
            if(left) {
              assert.equal(vm.run(left),left,label);
              assert.equal(ref.run(left),left,label);
              match(label+" resume");
            }
            assert.equal(frame[0],42n,label);
            assert.equal(frame[PC],caller[0]+16n,label);
          } else if(n)assert.equal(frame[PC],target,label);
        }
      }
      const {f}=new WebAssembly.Instance(group.module,{env}).exports;
      assert.equal(f.length,5);
      assert.equal(f(0xffffffffffffffffn,origin,epoch,0n,0n),0n);
      for(const [i,entry] of caller.entries())for(const sp of [input.sp,dataBase+4098n])
        for(let budget=1;budget<=7;++budget) {
          prepare(entry,sp);
          const label=[longMode,i,policy,budget,sp].join("/");
          const n=f(0n,origin,epoch,0n,BigInt(budget));
          assert(n<=BigInt(Math.min(limit,budget)),label);
          if(sp!==input.sp && budget>=2) {
            assert.equal(n,1n,label);
            assert.equal(frame[STOP],26n,label);
            assert.equal(frame[PC],entry+5n,label);
            frame[FAULT]=0n;
          } else {
            if(budget>=limit)assert.equal(n,BigInt(limit),label);
            assert([0n,1n,24n].includes(frame[STOP]),label+" stop "+frame[STOP]);
          }
          frame[STOP]=0n;
          if(n)assert.equal(ref.run(n),n,label);
          match(label);
          // The original CALL must never be repeated after a short
          // budget, a miss in the callee or a committed return.
          const remaining=6n-n;
          if(remaining){
            assert.equal(vm.run(remaining),remaining,label);
            assert.equal(ref.run(remaining),remaining,label);
            match(label);
          }
          assert.equal(frame[4],sp,label);
          assert.equal(frame[0],i?0n:42n,label);
          assert.equal(frame[PC],entry+(i?14n:16n),label);
        }
      // Interrupt at a host quantum, mutate the saved context as a
      // handler can, then resume from the published PC. Neither a private
      // argument, a result, a flag nor the predicted RET can survive it.
      for (const cut of [1n,2n,3n,4n,5n]) {
        prepare(caller[0],input.sp);
        const label=[longMode,policy,"host",cut].join("/");
        const n=quiet.f(0n,origin,epoch,0n,cut);
        assert(n<=cut,label);
        assert([0n,1n,24n].includes(frame[STOP]),label);
        frame[STOP]=0n;
        if(n<cut)assert.equal(vm.run(cut-n),cut-n,label);
        assert.equal(ref.run(cut),cut,label);
        match(label);
        for(const side of [vm,ref]) {
          const saved=side.cpu.frame;
          if(cut<=2n)saved[1]=0xffffffffn;
          else if(cut===3n) {
            const word=longMode?8:4;
            const view=new DataView(side.data.buffer),at=98304+256-word;
            assert.equal(saved[4],input.sp-BigInt(word),label);
            if(longMode)view.setBigUint64(at,caller[1]+10n,true);
            else view.setUint32(at,Number(caller[1]+10n),true);
          } else if(cut===4n)saved[0]=0n;
          else writeFlags(saved,readFlags(saved)|64n);
        }
        const left=6n-cut;
        assert.equal(vm.run(left),left,label);
        assert.equal(ref.run(left),left,label);
        match(label+" resume");
        assert.equal(frame[4],input.sp,label);
        assert.equal(frame[PC],cut===3n?caller[1]+16n:caller[0]+14n,label);
      }
      // The public callee has no implied caller. A return into the
      // group must still go through the ordinary dispatch boundary.
      prepare(target,input.sp);
      for(const side of [vm,ref])new DataView(side.data.buffer).setBigUint64(98304+256,caller[0]+10n,true);
      assert.equal(f(0n,origin,epoch,0n,7n),2n);
      assert.equal(frame[STOP],1n);
      frame[STOP]=0n;
      assert.equal(ref.run(2n),2n);
      match(policy);
      // The same target can return through the wrong caller's site.
      const changed=Buffer.from(job.bytes);
      const defer=index>=policies.indexOf("flags");
      changed.set(snippet(defer?"c70424 00000000 83c0c9 c3":"c70424 00000000 c3").bytes,128);
      changed.writeUInt32LE(Number(BigInt.asUintN(32,caller[1]+10n)),131);
      const alternate=compile({...job,bytes:changed,directCalls:policy});
      const other=new WebAssembly.Instance(alternate.module,{env}).exports;
      prepare(caller[0],input.sp);
      assert.equal(other.f(0n,origin,epoch,0n,7n),policy==="dispatch"?2n:defer?5n:4n);
      if(defer) {
        const [contract]=WebAssembly.Module.customSections(alternate.module,"pulmu:abi");
        assert(new Uint8Array(contract).at(-1)>0);
        const stream={...input,bytes:Buffer.from(input.bytes)};
        stream.bytes.set(changed.subarray(128,139),4224);
        const alt=paged(mod,stream,{...options,reference:true});
        alt.cpu.frame.set(initial);
        alt.cpu.frame[PC]=caller[0];
        alt.cpu.frame[0]=55n;
        alt.cpu.frame[1]=11n;
        alt.cpu.frame[LOCK]=lock;
        alt.cpu.frame[LOCK_MASK]=mask;
        for(const at of [98304,90112])alt.data.fill(0xa5,at,at+4096);
        assert.equal(alt.run(5n),5n);
        const saved=frame[STOP];
        frame[STOP]=0n;
        assert.deepEqual(frame,alt.cpu.frame,"delayed ADD on wrong return");
        frame[STOP]=saved;
        for(const at of [98304,90112])
          assert.deepEqual(vm.data.subarray(at,at+4096),alt.data.subarray(at,at+4096));
      }
      if(policy!=="dispatch"){
        const expected=longMode?(caller[0]&-4294967296n)|(caller[1]+10n&0xffffffffn):caller[1]+10n;
        assert.equal(frame[PC],expected);
        assert.equal(frame[4],input.sp);
        assert.equal(frame[STOP],1n);
      }
      // A generation change after entering a valid caller stops at the
      // committed CALL. The dispatcher's next version check observes it.
      prepare(caller[0],input.sp);
      Atomics.store(memory,Number(epochAddress/8n),epoch+1n);
      const stale=f(0n,origin,epoch,0n,7n);
      Atomics.store(memory,Number(epochAddress/8n),epoch);
      assert.equal(stale,2n);
      assert([1n,9n].includes(frame[STOP]));
      frame[STOP]=0n;
      assert.equal(ref.run(stale),stale);
      match(policy+" stale");
      assert.equal(frame[PC],target);
      if(policy==="budget"||policy==="exit") {
        // A quantum of three can complete CALL but cannot admit the
        // two-instruction callee. Its artificial cut must still observe
        // the new code generation before requesting a short replay.
        prepare(caller[0],input.sp);
        Atomics.store(memory,Number(epochAddress/8n),epoch+1n);
        assert.equal(f(0n,origin,epoch,0n,3n),2n);
        Atomics.store(memory,Number(epochAddress/8n),epoch);
        assert.equal(frame[STOP],9n);
        frame[STOP]=0n;
        assert.equal(ref.run(2n),2n);
        match("generation at shortened CALL");
      }
      // Leave the real stack pointer outside the mapping before RET.
      // The exception belongs to RET. Never re-execute the CALL or MOV.
      const broken=Buffer.from(job.bytes);
      const move=Buffer.from((longMode?"48bc0000000000000000":"bc00000000")+(defer?"83c0c9c3":"c3"),"hex");
      const fault=dataBase+8192n;
      if(longMode)move.writeBigUInt64LE(fault,2);
      else move.writeUInt32LE(Number(fault),1);
      broken.set(move,128);
      const failing=compile({...job,bytes:broken,directCalls:policy});
      const faulty=new WebAssembly.Instance(failing.module,{env}).exports;
      const brokenInput={...input,bytes:Buffer.from(input.bytes)};
      brokenInput.bytes.set(move,4224);
      const oracle=paged(mod,brokenInput,{...options,reference:true});
      prepare(caller[1],input.sp);
      oracle.cpu.frame.set(frame);
      for(const at of [98304,90112])oracle.data.fill(0xa5,at,at+4096);
      const done=faulty.f(0n,origin,epoch,0n,7n);
      const expectedDone=policy==="dispatch"?2n:defer?4n:3n;
      assert.equal(done,expectedDone,policy+" RET fault");
      assert.equal(oracle.run(policy==="dispatch"?2n:7n),expectedDone);
      if(policy==="dispatch")frame[STOP]=0n;
      else {
        assert.equal(frame[PC],target+BigInt(move.length-1));
        assert.equal(frame[4],fault);
        assert.equal(frame[FAULT],fault);
      }
      assert.deepEqual(frame,oracle.cpu.frame,policy+" RET fault state");
      for(const at of [98304,90112])
        assert.deepEqual(vm.data.subarray(at,at+4096),oracle.data.subarray(at,at+4096));
      // A recursive CALL may not grow the host stack in a private group.
      const recursive=Buffer.from(job.bytes);
      recursive.set(snippet("e8fbffffff c3").bytes,128);
      assert(!compile({...job,bytes:recursive,directCalls:policy}).module);
      for(const deny of [{atomicEpoch:false},{shared:1},{hotPath:true},{tier:"tier1"},
          {entries:[128n,128n]},{entries:[128n,job.entries[1]+10n]}])
        assert(!compile({...job,directCalls:policy,...deny}).module);
    }
  }
});

test("a code write during a private callee leaves the old continuation before consuming its result",()=>{
  const mod=modules[1][1],compile=createPulmuOptimizer(mod);
  for(const longMode of [false,true]){
    const start=longMode?0x140001000n:0x401000n,target=start+128n,after=start+5n;
    const dataBase=longMode?0x400000000n:0x300000n,cold=dataBase+4096n,alias=dataBase+8192n;
    const input={...snippet(""),start,entry:start,dataBase,sp:dataBase+256n,
      bytes:Buffer.alloc(4096,0xcc),data:Buffer.alloc(8192)};
    // CALL / TEST EAX,EAX / JNZ +2. The guest reads a nonzero result
    // on a cold page. Invalidate TEST through another mapping of its
    // physical page during that read, replacing TEST by XOR EAX,EAX.
    input.bytes.set(snippet("e87b000000 85c0 7502").bytes);
    input.bytes.set(snippet("8b03 c3").bytes,128);
    input.data.writeUInt32LE(42,4096);
    const lock=32768n,lockMask=448n,epochAddress=50000n;
    const options={longMode,lock,lockMask,versionedLocks:true};
    for(const policy of ["call","return","values","live","flags","simd","x87","hold","stack","pages","budget","exit"]) {
      const group=compile({tier:"tier2",shared:2,longMode,maximum:2n,atomicEpoch:true,measure:true,
        entries:[128n,0n],edges:[],windows:[{delta:0n,length:4096}],bytes:input.bytes,
        directCalls:policy,countPasses:true});
      assert(group.module,policy);
      const vm=paged(mod,input,{...options,tier:0,tagOffset:2048});
      const ref=paged(mod,input,{...options,reference:true});
      for(const side of [vm,ref]) {
        side.space.map(alias,4096n,3);
        side.cpu.frame[3]=cold;
        side.cpu.frame[LOCK]=lock;
        side.cpu.frame[LOCK_MASK]=lockMask;
      }
      const {space}=vm,words=new BigUint64Array(vm.data.buffer),epoch=space.epoch();
      const slot=Number(epochAddress/8n);
      Atomics.store(words,slot,epoch);
      cacheTranslation(words,256,dataBase,98304n,3,lock,lockMask);
      let writes=0;
      const env={memory:space.memory,version:space.codeVersion,epochAddress,tagOffset:2048,
        page:(va,access)=>{
          if((va&-4096n)===cold && !writes) {
            writes++;
            space.write(alias+5n,Uint8Array.of(0x31));
            Atomics.store(words,slot,space.epoch());
          }
          return space.page(va,access);
        }};
      bindEngine(Compiler.execution(mod),env,{frame:0n,shared:2});
      const {f,A,B}=new WebAssembly.Instance(group.module,{env}).exports;
      const n=f(0n,start,epoch,0n,8n);
      assert.equal(writes,1,policy+" cold mapping");
      assert.notEqual(Atomics.load(words,slot),epoch);
      assert.equal(A.value,1n);
      if(B)assert.equal(B.value,0n);
      assert(n>=1n && n<=3n,policy+" stale continuation");
      assert.equal(ref.run(1n),1n);
      ref.space.write(alias+5n,Uint8Array.of(0x31));
      if(n>1n)assert.equal(ref.run(n-1n),n-1n);
      assert([1n,9n].includes(vm.cpu.frame[STOP]),policy+" stop "+vm.cpu.frame[STOP]);
      vm.cpu.frame[STOP]=0n;
      assert.deepEqual(vm.cpu.frame,ref.cpu.frame,policy+" interrupted");
      if(n===3n)assert.equal(vm.cpu.frame[PC],after);
      for(const side of [vm,ref])assert.equal(side.run(5n-n),5n-n);
      assert.deepEqual(vm.cpu.frame,ref.cpu.frame,policy+" resumed");
      assert.equal(vm.cpu.frame[0],0n);
      assert.equal(vm.cpu.frame[PC],start+9n);
      assert.equal(vm.cpu.frame[4],input.sp);
      for(const at of [4096,98304,90112])
        assert.deepEqual(vm.data.subarray(at,at+4096),ref.data.subarray(at,at+4096));
    }
  }
});

test("batched DLL pages keep helper indices, lock modes and all split offsets after Wasm optimization", t => {
  const work=mkdtempSync(join(tmpdir(),"pulmu-split-"));
  t.after(()=>rmSync(work,{recursive:true,force:true}));
  const mod=modules[1][1], compiler=new Compiler(mod);
  const input=snippet("f30f7f03 f30f6f0b");
  const code=[input.bytes,Buffer.from("488903488b0b","hex"),input.bytes];
  const rows=[false,true,2].flatMap(shared=>code.map((bytes,i)=>{
    compiler.load(bytes,input.entry);
    const raw=compiler.compile([input.entry],2n,{tier:3,shared,paged:true,relocate:true,deopt:true});
    if (i!==1) {
      assert(Buffer.from(raw).includes(Buffer.from("fd0b0000","hex")),"v128.store in the one-page path");
      assert(Buffer.from(raw).includes(Buffer.from("fd000000","hex")),"v128.load in the one-page path");
    }
    return {raw,vector:i!==1,shared};
  }));
  const products=optimizePulmuPages(rows.map(r=>r.raw),work);
  assert(products.some((b,i)=>b.length<rows[i].raw.length));
  const {cpu,space,data}=paged(mod,input,{tier:0,lock:1024n});
  space.map(input.dataBase+4096n,32768n,3);
  const f=cpu.frame, env={memory:space.memory,page:space.page};
  for(const [i,bytes] of products.entries()) {
    const width=rows[i].vector ? 16 : 8;
    new BigUint64Array(data.buffer,1024,1)[0]=0n;
    const run=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
    for(let first=1;first<=width+1;++first) {
      f[PC]=input.entry;
      f[0]=f[26]=0x0807060504030201n;
      f[27]=0x100f0e0d0c0b0a09n;
      f[1]=f[28]=f[29]=0n;
      f[3]=input.dataBase+4096n-BigInt(first);
      data.fill(0,32768,32784);
      data.fill(0,98304+4079,98304+4096);
      assert.equal(run(0n,input.start,0n,0n,2n),2n);
      assert.equal(f[STOP],0n);
      assert.equal(f[rows[i].vector ? 28 : 1],f[26]);
      if (rows[i].vector) assert.equal(f[29],f[27]);
      if (rows[i].shared===2) assert.equal(new BigUint64Array(data.buffer,1024,1)[0]&1n,0n);
      for(let j=0;j<width;++j)
        assert.equal(data[(j<first ? 98304+4096 : 32768)+j-first],j+1);
    }
  }
});

test("a split locked operand is translated once before acquiring the shared lock", () => {
  const input = snippet("f048ff03");
  const compiler = new Compiler(modules[1][1]);
  compiler.load(input.bytes, input.start);
  for (const tier of [1, 2]) {
    const memory = new WebAssembly.Memory({initial:1n, maximum:1n, shared:true, address:"i64"});
    const lock = new Int32Array(memory.buffer,1024,1);
    const frame = new BigUint64Array(memory.buffer);
    frame[LOCK] = 1024n;
    frame[PC] = input.entry;
    frame[3] = input.dataBase+4092n;
    const pages = [];
    function page(address, access) {
      assert.equal(Atomics.load(lock,0),0);
      assert.equal(access,2);
      pages.push(address);
      return address < input.dataBase + 4096n ? 8192n : 16384n;
    }
    const bytes = compiler.compile([input.entry],1n,{tier,shared:true,paged:true});
    const {f} = new WebAssembly.Instance(new WebAssembly.Module(bytes), {env:{memory,page}}).exports;
    assert.equal(f(0n,0n,0n,0n,1n),1n);
    assert.equal(Atomics.load(lock,0),0);
    assert.deepEqual(pages, [input.dataBase+4092n,input.dataBase+4096n]);
    assert.equal(new DataView(memory.buffer).getUint32(8192+4092,true),1);
  }
});

test("paged JIT checks access, faults at the first inaccessible byte and resumes", () => {
  const input = snippet("488903 488b0b 488713 0f0b");
  const base = input.dataBase;
  for (const tier of [0, 1, 2]) {
    const { cpu, space, data } = paged(modules[1][1], input, { tier, lock: 1024n });
    const f = cpu.frame;
    f[0] = 0x8877665544332211n;
    f[3] = base + 4093n;
    space.map(base + 4096n, 65536n, 1);
    assert.equal(cpu.run(3n), 0n);
    assert.equal(f[STOP], 8n);
    assert.equal(f[FAULT], base + 4096n);
    assert.equal(data[98304+4093], 0);
    space.map(base + 4096n, 65536n, 3);
    assert.equal(cpu.run(2n), 2n);
    assert.equal(f[1], f[0]);
    assert.equal(data[98304+4093], 0x11);
    assert.equal(data[65536], 0x44);
    assert.equal(data[65540], 0x88);
    space.unmap(base + 4096n);
    assert.equal(cpu.run(1n), 0n);
    assert.equal(f[FAULT], base + 4096n);
    assert.equal(data[1024], 0);
    assert.equal(f[2], 0n);
    space.map(base + 4096n, 65536n, 3);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(f[2], f[0]);
    assert.equal(data[65536], 0);
    assert.throws(() => space.map(0n, 0n, 7), RangeError);
  }
});

test("paged JIT abandons stale code after an aliased store", () => {
  // Overwrite the next MOV's immediate through an RW alias of an RX page.
  const input = snippet("c6032a b801000000 90 0f0b");
  const { cpu, space } = paged(modules[0][1], input, { tier: 2 });
  space.map(0x5000n, 4096n, 3);
  cpu.frame[3] = 0x5004n;
  assert.equal(cpu.run(2n), 2n);
  assert.equal(cpu.frame[0], 42n);
  space.write(0x5004n, Uint8Array.of(23));
  cpu.frame[PC] = input.entry + 3n;
  assert.equal(cpu.run(1n), 1n);
  assert.equal(cpu.frame[0], 23n);
  space.map(input.start, 4096n, 1);
  assert.equal(cpu.run(1n), 0n);
  assert.equal(cpu.frame[STOP], 10n);
  assert.equal(cpu.frame[FAULT], input.entry + 8n);
});

for (const kind of [1,3]) test("tier "+kind+" short slices leave fused code at the right page and resume without repeating a store or a fault", () => {
  const input = snippet("e9fb0f0000");
  input.bytes = Buffer.concat([input.bytes,Buffer.alloc(4096-5),
    Buffer.from("48ff03488b034801c14889c248ffc1cc","hex")]);
  const mod = modules[1][1], sizes = [];
  const src = input.bytes.subarray(4096);
  for (const deopt of [true,false]) {
    const compiler = new Compiler(mod);
    compiler.load(src,input.entry+4096n);
    sizes.push(compiler.compile([input.entry+4096n],2n,{tier:kind,shared:true,paged:true,deopt}).length);
  }
  assert(sizes[0]<sizes[1]);
  const [ref,jit] = [0,kind].map(tier=>paged(mod,input,{tier,lock:1024n,warmup:1,deopt:true,trace:true}));
  const initial = ref.cpu.frame.slice();
  function run(n, fault=false) {
    for (const vm of [ref,jit]) {
      vm.cpu.frame.set(initial);
      vm.cpu.frame[3]=input.dataBase;
      vm.data.fill(0,98304,98312);
      if (fault) {
        vm.cpu.frame[PC]=input.start+4099n;
        vm.cpu.frame[3]=input.dataBase+4096n;
      }
    }
    assert.equal(jit.run(n),ref.run(n));
    assert.deepEqual(jit.cpu.frame,ref.cpu.frame);
    assert.deepEqual(jit.data.subarray(98304,98312),ref.data.subarray(98304,98312));
  }
  run(9n);
  run(9n);
  const counters = jit.cpu.counters();
  assert((kind===3 ? counters.precompiledRetired : counters.retired)>0n);
  for (let n=0n;n<=9n;n++) {
    jit.cpu.park();
    run(n);
  }
  assert(jit.cpu.counters().shortBudget>0n);
  for (let n=1n;n<=3n;n++) {
    run(n,true);
    assert.equal(jit.cpu.frame[STOP],7n);
    assert.equal(jit.cpu.frame[FAULT],input.dataBase+4096n);
  }
});

test("automatic page sweeps retain recently visited code for one complete interval", t => {
  let now = 0;
  t.mock.method(performance, "now", () => now);
  const input = snippet("48ffc0 ebfb");
  const {cpu, data, space} = paged(modules[1][1], input, {tier:1, warmup:32, trace:true});
  const period = 4000;
  for (let page = 1; page < 4; page++) {
    const host = 16384 * page;
    data.set(input.bytes, host);
    space.map(input.entry + BigInt(page * 4096), BigInt(host), 5);
  }
  function visit(page, at) {
    now = at;
    cpu.frame[PC] = input.entry + BigInt(page * 4096);
    assert.equal(cpu.run(2n), 2n);
    return cpu.residency();
  }
  assert.equal(visit(0, 0).images, 1);
  assert.equal(visit(1, period / 2).images, 2);
  assert.equal(visit(2, period).images, 3);
  assert.equal(visit(3, 2 * period - 1).images, 4);
  const after = visit(2, 2 * period);
  assert.equal(after.images, 2);
  assert.equal(after.steps, 4);
  assert.equal(after.visits, 4);
  assert.equal(cpu.frame[0], 5n);
  assert.equal(cpu.park(), 2);
  assert.equal(cpu.residency().steps, 0);
});

test("a running CPU ages out only inactive decoding graphs and retains promotion counts", () => {
  const input = snippet("48ffc0 ebfb");
  const {cpu, data, space} = paged(modules[1][1], input, {tier:1,warmup:3,trace:true});
  const next = input.entry+4096n;
  data.set(input.bytes,16384);
  space.map(next,16384n,5);
  assert.equal(cpu.run(4n),4n);
  cpu.trimCold();
  assert.equal(cpu.residency().steps,2);
  cpu.frame[PC]=next;
  assert.equal(cpu.run(4n),4n);
  assert.equal(cpu.residency().steps,4);
  cpu.trimCold();
  assert.equal(cpu.residency().steps,2);
  cpu.frame[PC]=input.entry;
  assert.equal(cpu.run(4n),4n);
  assert.equal(cpu.frame[0],6n);
  assert.equal(cpu.counters().retired,2n);
  cpu.trimCold();
  assert.equal(cpu.residency().steps,0);
  assert.equal(cpu.residency().entries,1);
});

test("parking discards decoded images while retaining links, warm counts and invalidation", () => {
  const input = snippet("48ffc0 ebfb");
  const compiled = [];
  const {cpu, space, data} = paged(modules[1][1], input, {tier:1, warmup:2, trace:true,
    onCompile: ({pc}) => compiled.push(pc)});
  const next = input.entry + 4096n;
  data.set(input.bytes, 16384);
  space.map(next, 16384n, 5);
  assert.equal(cpu.run(6n), 6n);
  cpu.frame[PC] = next;
  assert.equal(cpu.run(4n), 4n);
  const saved = cpu.frame.slice();
  const before = cpu.residency();
  assert.equal(before.images, 2);
  assert(before.steps > 0 && before.visits >= 2 && before.entries > 0);
  assert.equal(cpu.park(), 2);
  assert.deepEqual(cpu.residency(), {...before,images:0,steps:0});
  assert.equal(cpu.park(), 0);
  assert.deepEqual(cpu.frame, saved);
  assert.equal(cpu.run(2n), 2n);
  assert.deepEqual(compiled, [input.entry,next]);
  assert.equal(cpu.park(), 1);
  cpu.frame[PC] = input.entry;
  assert.equal(cpu.run(4n), 4n);
  assert.equal(cpu.frame[0], 8n);
  assert.equal(cpu.counters().retired, 8n);
  assert.equal(cpu.park(), 0);
  space.map(0x5000n, 4096n, 3);
  space.write(0x5002n, Uint8Array.of(0xc8));
  assert.equal(cpu.run(2n), 2n);
  assert.equal(cpu.frame[0], 7n);
  assert.equal(cpu.park(), 1);
  space.unmap(input.entry);
  assert.equal(cpu.run(2n), 0n);
  assert.equal(cpu.frame[STOP], 10n);
  assert.equal(cpu.frame[FAULT], input.entry);
});

test("paged graphs decode split instructions without entering the fetch tail", () => {
  const input = snippet("90");
  const next = input.start + 4096n;
  for (const [, mod] of modules) for (const tier of [1, 2]) {
    const found = [];
    const { space, cpu, data } = paged(mod, input, { tier, onInstall: ({base, starts}) =>
      found.push([base, starts]) });
    // Jump to +4 in the next page or fall through a split ADD. The next
    // page is non-contiguous and must acquire its own validated entry.
    data.set([0x74,0x06,0x48,0x83], 8192 - 4);
    data.set([0xc0,1,0xeb,0,0x48,0xff,0xc1,0xcc], 16384);
    space.map(next, 16384n, 5);
    cpu.frame[PC] = next - 4n;
    writeFlags(cpu.frame, 2n);
    assert.equal(cpu.run(4n), 4n);
    assert.equal(cpu.frame[0], 1n);
    assert.equal(cpu.frame[1], 1n);
    assert.equal(cpu.frame[PC], next + 7n);
    assert.deepEqual(found, [[input.start, [4092,4094]], [next,[2,4]]]);
  }
});

test("paged fetch crosses into a different host frame only with execute permission", () => {
  const input = snippet("90");
  const { space, cpu, data } = paged(modules[1][1], input);
  const next = input.start + 4096n;
  data.set([0x90, 0x48, 0x83], 8192 - 3);
  data.set([0xc0, 42, 0x0f, 0x0b], 16384);
  cpu.frame[PC] = next - 3n;
  assert.equal(cpu.run(3n), 1n);
  assert.equal(cpu.frame[PC], next - 2n);
  assert.equal(cpu.frame[STOP], 10n);
  assert.equal(cpu.frame[FAULT], next);
  space.map(next, 16384n, 5);
  assert.equal(cpu.run(1n), 1n);
  assert.equal(cpu.frame[PC], next + 2n);
  assert.equal(cpu.frame[0], 42n);
});

test("every split position of a 128-bit load and store uses the correct second frame", () => {
  const input = snippet("f30f7f03 f30f6f0b 0f0b");
  for (const tier of [0, 1, 2]) {
    const { space, cpu, data } = paged(modules[tier === 0 ? 1 : 0][1], input, { tier });
    space.map(input.dataBase + 4096n, 32768n, 3);
    const f = cpu.frame;
    f[26] = 0x0807060504030201n;
    f[27] = 0x100f0e0d0c0b0a09n;
    for (let n = 1; n < 16; ++n) {
      f[PC] = input.entry;
      f[3] = input.dataBase + 4096n - BigInt(n);
      assert.equal(cpu.run(2n), 2n);
      assert.equal(f[28], f[26]);
      assert.equal(f[29], f[27]);
      for (let i = 0; i < 16; ++i)
        assert.equal(data[(i < n ? 98304 + 4096 : 32768) + i - n], i + 1);
    }
  }
});

test("service exits commit the exact post-instruction state and never run the continuation early", t => {
  const check = checkpoints(t, "services");
  for (const [op, reason] of [["cc", 11], ["cd03", 13], ["0f05", 12]]) {
    const input = snippet("4883c107 " + op + " 31c0 0f0b");
    const oracle = reference(input);
    oracle.regs[0] = 123n;
    oracle.regs[1] = 0x7fffffffffffffffn;
    assert.equal(oracle.interpret(3), 2);
    check.state(oracle);
    for (const [, mod] of modules) {
      for (const vm of [initialize(mod, input), translated(mod, input),
        translated(mod, input, { tier: 2 }), paged(mod, input, { tier: 2 })]) {
        if (vm.cpu) vm.cpu.frame.set([123n, 0x7fffffffffffffffn]);
        else { vm.put(0, 123n); vm.put(1, 0x7fffffffffffffffn); }
        assert.equal(vm.run(3n), 2n);
        assert.equal(vm.stop(), reason);
        compare(vm, oracle, op);
        assert.equal(vm.run(1n), 1n);
        assert.equal(vm.get(0), 0n);
      }
    }
  }
});

test("UD2 is a nonretiring guest exception and terminates the graph in both modes", () => {
  for (const longMode of [false,true]) for (const tier of [0,1,2]) {
    const input=snippet("b801000000 0f0b b802000000 cc");
    input.start=input.entry=0x421000n;
    const {cpu}=paged(modules[1][1],input,{tier,longMode});
    assert.equal(cpu.run(5n),1n);
    assert.equal(cpu.frame[PC],input.entry+5n);
    assert.equal(cpu.frame[FAULT],input.entry+5n);
    assert.equal(cpu.frame[0],1n);
    assert.equal(cpu.frame[STOP],23n);
    assert.equal(cpu.run(1n),0n);
    assert.equal(cpu.frame[STOP],23n);
    cpu.frame[PC]+=2n;
    assert.equal(cpu.run(2n),2n);
    assert.equal(cpu.frame[0],2n);
    assert.equal(cpu.frame[STOP],11n);
  }
});

test("precise faults, unknown opcodes and invalidation at the same address", () => {
  for (const [target, mod] of modules) {
    for (const [code, status, address] of [
      ["660f7f0424", 6, 0x400000ff8n], // MOVDQA alignment
      ["f30f7f0424", 8, 0x400000ff8n], // MOVDQU crosses the mapping
      ["480f4403", 7, 0n], // CMOVZ always reads its operand
      ["0f", 2, 0n], ["0f32", 4, 0n], ["0f0b", 23, 0x140001003n], ["8dc0", 5, 0n],
      ["66".repeat(15) + "90", 3, 0n],
    ]) {
      const input = snippet("48ffc0 " + code);
      for (const vm of [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })]) {
        vm.put(26, -1n);
        assert.equal(vm.run(10n), 1n, target + " " + code);
        assert.equal(vm.get(0), 1n);
        assert.equal(vm.get(16), input.start + 3n);
        assert.equal(vm.stop(), status);
        assert.equal(vm.fault(), address);
        assert.equal(vm.getData(0xff8), 0);
        assert.equal(vm.run(0n), 0n);
        assert.equal(vm.stop(), 0);
        assert.equal(vm.fault(), 0n);
      }
    }
    const input = snippet("b801000000 c3");
    const cpu = translated(mod, input);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(cpu.get(0), 1n);
    cpu.load(snippet("b802000000 c3").bytes, input.start);
    cpu.put(16, input.entry);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(cpu.get(0), 2n);
  }
});

test("wide products agree with exact integer arithmetic including signed overflow", () => {
  const mod = modules[1][1];
  for (const [bits, prefix] of [[8, ""], [16, "66"], [32, ""], [64, "48"]]) {
    const width = BigInt(bits), sign = 1n << (width - 1n), mask = sign * 2n - 1n;
    const values = [0n, 1n, sign - 1n, sign, sign + 1n, mask, mask - 1n, mask & 0x70cd64fca04272c1n];
    for (const signed of [true, false]) {
      const op = prefix + (bits === 8 ? "f6" : "f7") + (signed ? "e9" : "e1");
      const input = snippet(op);
      const engines = [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })];
      const narrow = n => signed ? BigInt.asIntN(bits, n) : (n & mask);
      for (const a of values) for (const b of values) {
        const product = narrow(a) * narrow(b);
        for (const vm of engines) {
          vm.put(PC, input.entry);
          vm.put(0, a);
          vm.put(1, b);
          assert.equal(vm.run(1n), 1n);
          const lo = vm.get(0) & mask, hi = (bits === 8 ? vm.get(0) >> 8n : vm.get(2)) & mask;
          assert.equal((hi << width) | lo, BigInt.asUintN(bits * 2, product), op);
          assert.equal(vm.flags() & 0x801n, narrow(product) === product ? 0n : 0x801n, op);
        }
      }
    }
  }
  for (const op of ["480fafc1", "486bc1fd", "4869c1fdffffff"]) {
    const input = snippet(op), cpu = translated(mod, input, { tier: 2 });
    cpu.put(0, -3n);
    cpu.put(1, -14n);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(cpu.get(0), 42n);
    assert.equal(cpu.flags() & 0x801n, 0n);
  }
});

test("shifts, rotates and double shifts cover masked and zero counts at all widths", t => {
  const check = checkpoints(t, "shifts");
  const ops = [];
  for (const [bits, prefix] of [[8, ""], [16, "66"], [32, ""], [64, "48"]]) {
    for (const group of [0, 1, 2, 3, 4, 5, 7])
      ops.push([bits, group, prefix + (bits === 8 ? "d2" : "d3") + (0xc0 + group * 8).toString(16)]);
    if (bits > 8) for (const opcode of ["a5", "ad"]) ops.push([bits, 8, prefix + "0f" + opcode + "d0"]);
  }
  const input = snippet(ops.map(op => op[2]).join(" "));
  const ref = reference(input), mod = modules[1][1];
  const engines = [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })];
  for (const count of [0, 1, 2, 7, 8, 9, 15, 16, 17, 18, 27, 31, 32, 33, 63, 64, 65, 255]) {
    ref.regs[PC] = input.entry;
    for (const vm of engines) vm.put(PC, input.entry);
    for (const [bits, group, op] of ops) {
      const n = count & (bits === 64 ? 63 : 31);
      const regs = [0xc629e101bb2781f5n, BigInt(count), 0x2500abf975e82a23n];
      const flags = 0xad6n | BigInt(count & 1);
      ref.regs.set(regs);
      ref.regs[17] = flags;
      assert.equal(ref.interpret(1), 1, op);
      // A double shift with count greater than the operand width is undefined.
      const defined = group !== 8 || n <= bits;
      let mask = -1n;
      if (n > 1) mask &= ~0x800n;
      if (n && group >= 4) mask &= ~0x10n;
      if (n >= bits && (group === 4 || group === 5)) mask &= ~1n;
      if (defined) check.words(ref.regs[0],ref.regs[17]&mask);
      for (const vm of engines) {
        regs.forEach((value, i) => vm.put(i, value));
        vm.setFlags(flags);
        assert.equal(vm.run(1n), 1n, op);
        if (!defined) continue;
        const label = op + " count " + count;
        assert.equal(unsigned(vm.get(0)), ref.regs[0], label + " result");
        assert.equal(unsigned(vm.flags()) & mask, ref.regs[17] & mask, label + " defined flags");
      }
    }
  }
});

test("prepared and baseline width and carry shortcuts agree with the independent CPU at integer boundaries", t => {
  const check = checkpoints(t, "width");
  const values=[0n,1n,0x80n,0x8001n,0x7fffffffn,0x1234567880000000n,
    0x7fffffffffffffffn,0x8000000000000000n,0xffffffffffffffffn];
  for(const op of ["30e4","29c0","6631c0","4839c0","4885c0","09c0","6621c0",
    "00d0","6601d0","01d0","4801d0","4829d0","4811d0","4819d0","4839d0",
    "0400","6683f800","83c000","83e800","4883f800","4883e800","4883c000",
    "10d0","6611d0","11d0","18d0","6619d0","19d0","ffc0","48ffc8","48f7d8",
    "8b03","660fb603","0fb703","89d0"]) {
    const input=snippet(op+" eb00 cc");
    input.data.writeBigUInt64LE(0xfedcba98ffffffffn);
    const oracle=reference(input);
    const interpreter=paged(modules[1][1],input,{tier:0,trace:true});
    const jit=paged(modules[1][1],input,{tier:1,warmup:2,deopt:true,trace:true,follow:false});
    for(let j=0;j<values.length;j++) for(const carry of [0n,1n]) {
      const regs=oracle.regs;
      regs[0]=values[j];
      regs[2]=values[values.length-1-j];
      regs[3]=input.dataBase;
      regs[PC]=input.start;
      regs[17]=0xad6n|carry;
      for(const vm of [interpreter,jit]) {
        vm.cpu.frame.set(regs.subarray(0,17));
        writeFlags(vm.cpu.frame,regs[17]);
      }
      assert.equal(oracle.interpret(2),2,op);
      check.state(oracle);
      for(const vm of [interpreter,jit]) {
        assert.equal(vm.run(2n),2n,op);
        const tier=vm===interpreter?"Tier 0":"Tier 1";
        compare(vm,{...oracle,pages:[]},tier+" "+op+" input "+j+" carry "+carry);
      }
    }
    assert.equal(interpreter.cpu.counters().retired,0n,op);
    assert(jit.cpu.counters().retired>0n,op);
  }
});

test("carry masks, doubled operands and narrow carry chains agree across all tiers", t => {
  const check = checkpoints(t, "carries");
  const values=[0n,1n,0x7fn,0xffn,0x8000n,0xffffn,0xffffffffn,
    0xfedcba9880000000n,0x7fffffffffffffffn,0x8000000000000000n,0xffffffffffffffffn];
  for(const code of ["18c0","19c0","6619c0","4819c0","18e4","10c0","6611c0","11c0","4811c0",
    "481303","661b03","10e0","4815ffffffff","661d0080","14ff 1cfe","4801d0 4811c2 4819c0",
    "01d0 ffc1 11c2","83f8ff 19d2","00d0 10c0 18c2 31c9","85d2 83d000 19d2",
    "6639d0 6611d0 66ffc8","4829d0 4819c2 48ffc8 4811d0","31c9 11c2 11c0 11d2",
    "20d0 10d0 ffc1 14ff 19d2","09d0 ffc8 6619c2","4801d0 488b0b 4811c2"]) {
    const steps=code.split(" ").length+1;
    const input=snippet(code+" eb00 cc");
    input.data.writeBigUInt64LE(0xfedcba98ffffffffn);
    const oracle=reference(input);
    const vms=[0,1,2,3].map(tier=>paged(modules[1][1],input,
      {tier,warmup:2,deopt:true,trace:true,follow:false}));
    for(const [j,value] of values.entries()) for(const carry of [0n,1n]) {
      const regs=oracle.regs;
      regs[0]=value;
      regs[1]=values[(j+3)%values.length];
      regs[2]=values[values.length-1-j];
      regs[3]=input.dataBase;
      regs[PC]=input.start;
      regs[17]=0xad6n|carry;
      for(const vm of vms) {
        vm.cpu.frame.set(regs.subarray(0,17));
        writeFlags(vm.cpu.frame,regs[17]);
      }
      assert.equal(oracle.interpret(steps),steps,code);
      check.state(oracle);
      for(const [tier,vm] of vms.entries()) {
        const label="Tier "+tier+" "+code+" input "+j+" carry "+carry;
        assert.equal(vm.run(BigInt(steps)),BigInt(steps),label);
        compare(vm,{...oracle,pages:[]},label);
      }
    }
    for(const [tier,vm] of vms.entries()) assert.equal(vm.cpu.counters().retired>0n,tier>0,code);
  }
});

test("seeded register sequences agree with the independent CPU after every instruction", t => {
  const check = checkpoints(t, "seeded");
  let rng = 0x7e56a922n;
  function random() {
    rng = unsigned(rng * 6364136223846793005n + 1442695040888963407n);
    return rng;
  }
  const ops = ["4801d0", "4811d0", "4819c2", "4829c2", "10d4", "18e0", "6601c2",
    "40b4ff", "86e0", "6692", "480fca", "0fc8", "4885d2", "480f4dd0", "0f92c4",
    "6641ffc2", "49ffca", "4939c2", "4d11d1", "48f7d0", "48f7da", "4d31d1",
    "66480f6ec0", "66480f7ec2", "660f6fc8", "66410fbec1", "480fbfd0"];
  const input = snippet(ops.join(" "));
  const oracle = reference(input);
  const engines = modules.flatMap(([, mod]) => [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })]);
  const fused = modules.map(([, mod]) => translated(mod, input, { tier: 2 }));
  const interpreter = paged(modules[1][1], input, { tier: 0 });
  for (let trial = 0; trial < 32; ++trial) {
    for (let i = 0; i < 16; ++i) oracle.regs[i] = random();
    oracle.regs[16] = input.start;
    oracle.regs[17] = 0x202n | (random() & 0x8d5n);
    interpreter.cpu.frame.set(oracle.regs.subarray(0, 17));
    writeFlags(interpreter.cpu.frame, oracle.regs[17]);
    for (const vm of [...engines, ...fused]) {
      for (let i = 0; i < 17; ++i) vm.put(i, oracle.regs[i]);
      vm.setFlags(oracle.regs[17]);
    }
    for (const op of ops) {
      assert.equal(oracle.interpret(1), 1, op);
      check.state(oracle);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, { ...oracle, pages: [] }, "trial " + trial + " after " + op);
      }
    }
    for (const vm of [...fused, interpreter]) {
      assert.equal(vm.run(BigInt(ops.length)), BigInt(ops.length));
      const label = vm === interpreter ? "Tier 0" : "fused";
      compare(vm, { ...oracle, pages: [] }, label + " trial " + trial);
    }
  }
});
