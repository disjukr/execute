// SPDX-License-Identifier: MIT
// A checked entry and its own former baseline share an immutable code
// image. Freeze the repair threshold above the entire run. Measure to
// the same committed branch, including the dispatcher and JS boundary.
import assert from "node:assert/strict";
import {PC, LOCK, writeFlags} from "../runtime/js/flat.mjs";
import {PagedCpu} from "../runtime/js/paged.mjs";
import {ReferenceCpu} from "../reference/bridge/cpu.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {compareCycles,summary} from "./cycle.mjs";
import {memoryFor} from "./replay-memory.mjs";
import {sameState} from "./replay.mjs";

const cases=[
  {name:"matched",offset:7,value:42n,budget:2n,reason:"none"},
  {name:"budget",offset:7,value:42n,budget:1n,reason:"budget"},
  {name:"register",offset:7,value:1n,budget:2n,reason:"fact"},
  {name:"afterStore",offset:64,value:1n,budget:4n,reason:"fact"},
  {name:"field",offset:103,value:1n,budget:14n,reason:"fact"},
];

function setup(module,wide,mode) {
  const base=wide?0x140001000n:0xe8113000n, data=0x300000n;
  const code=Buffer.alloc(4096,0xcc);
  // MOV EAX,42 / JMP to the guarded CMP / JNE. A separate root
  // increments [EBX] and jumps through DI to that same internal PC.
  code.write("b82a000000eb0083f82a750190cc",0,"hex");
  code.write("ff03ffe7",64,"hex");
  // A second entry tests whether the transition pays for a longer
  // suffix. The value reaches a load / ADD / rotate, three stores
  // and two dependent reads, with the carry live through ADC.
  const field="89c1 030b c1c105 31ca 015304 8b5304 6bd211 01d1 114b08 8b5308 31d1 894b0c";
  const length=code.write("b82a000000eb00"+field.replaceAll(" ","")+"83f82a750190cc",96,"hex");
  const empty=Buffer.alloc(4096);
  const part={pages:[code,empty],map:new Map([
    [base,{index:0,rights:5,cache:0,immutable:true}],
    [data,{index:1,rights:3,cache:3,immutable:false}],
  ])};
  const memory=()=>memoryFor(module,part,wide,mode);
  const {config,pages}=memory();
  const ref=new ReferenceCpu(config);
  const seed=ref.frame.slice();
  seed[3]=data;
  seed[7]=base+7n;
  writeFlags(seed,0x202n);
  const optimize=createPulmuOptimizer(module);
  const compile=tier=>optimize({tier,bytes:code,entries:[0,64,96],
    hints:Uint32Array.of(0,7,12,13,64,96,103,96+length-2,96+length-1),
    longMode:wide,shared:2,maximum:config.maximum});
  const old=compile("tier1"),current=compile("tier3");
  for (const pc of [7,103]) assert(old.starts.includes(pc) && current.starts.includes(pc));
  function snapshot({offset,budget,value}) {
    const before=seed.slice(0,LOCK);
    before[0]=value;
    before[PC]=base+BigInt(offset);
    ref.frame.set(before);
    pages[0].set(code);
    pages[1].set(empty);
    const retired=ref.run(budget);
    assert.equal(retired,budget);
    return {entry:offset,before,budget,lengths:[Number(budget)],expected:{
      retired,frame:ref.frame.slice(),pages:pages.map(p=>Buffer.from(p)),
    }};
  }
  function build(resumeTier1,trace) {
    const {config,pages}=memory();
    pages[0].set(code);
    let offer,loads=0;
    const cpu=new PagedCpu(module,{...config,tier:1,trace,resumeTier1,warmup:0x40000000,
      onCompile(){assert.fail("unexpected synchronous compiler");},
      onInstall(){++loads;},
      pages:{promotions:false,observe(bytes,_wide,_maximum,receive) {
        assert.deepEqual(Buffer.from(bytes),code);
        offer=receive;
        receive(old);
        return {close(){},publish(){assert.fail("unexpected repair");}};
      }},
    });
    const frame=cpu.frame;
    frame[PC]=base;
    assert.equal(cpu.run(2n),2n);
    offer(current);
    cpu.run(0n);
    assert.equal(loads,2);
    function reset(w) {
      frame.set(w.before);
      pages[1].set(empty);
    }
    return {name:resumeTier1?"tier1":"tier0",frame,pages,reset,run:n=>cpu.run(n),
      work:()=>loads,stats:()=>cpu.transfers(),counters:()=>cpu.counters()};
  }
  return {snapshot,build,bytes:[old.wasmBytes,current.wasmBytes]};
}

export function benchRecovery(module,{wide=true,mode="exclusive",rounds=24,repeats=128,warmup=256}={}) {
  assert(["exclusive","shared"].includes(mode));
  for(const n of [rounds,repeats,warmup]) assert(Number.isSafeInteger(n) && n>=0 && n<=10000);
  assert(repeats>0 && rounds%2===0);
  const {build,snapshot,bytes}=setup(module,wide,mode);
  const rows=cases.map(test=>{
    const {name,reason}=test,w=snapshot(test);
    const audit=[false,true].map(baseline=>{
      const row=build(baseline,true);
      row.reset(w);
      const before=row.counters(),retired=row.run(w.budget);
      sameState({...row,retired},w.expected,name);
      const after=row.counters(),s=row.stats();
      assert.equal(s.factExits,Number(reason==="fact"),name);
      assert.equal(s.factRedirected,Number(name==="afterStore"),name);
      const remaining=Number(w.budget)-(name==="afterStore"?2:0);
      assert.equal(s.factRetired,baseline && reason==="fact"?remaining:0,name);
      assert.equal(after.tier3Retired-before.tier3Retired,
        name==="matched"||name==="afterStore"?2n:0n,name);
      assert.equal(s.factAttempts,Number(baseline && reason==="fact"),name);
      assert.equal(s.budgetExits,Number(reason==="budget"),name);
      assert.equal(s.factAgain+s.splitExits+s.x87Exits,0);
      assert.equal(after.repairs,0n);
      assert.equal(after.retired-before.retired+BigInt(s.budgetRetired+s.guardRetired-s.factRetired),w.budget,name);
      return {name:row.name,calls:Number(after.calls-before.calls),tier3:Number(after.tier3Retired-before.tier3Retired),
        tier1:s.factRetired,tier0:s.budgetRetired+s.guardRetired-s.factRetired};
    });
    const entries=[build(false,false),build(true,false)];
    const timing=compareCycles(entries,[w],{rounds,repeats,warmup});
    for(const row of entries) {
      const c=row.counters(),count=BigInt(1+warmup+rounds*repeats);
      assert.equal(c.misses,reason==="fact"?count:0n);
      assert.equal(c.shortBudget,reason==="budget"?count:0n);
      assert.equal(c.repairs,0n);
    }
    const [a,b]=timing.timings;
    const diff=a.ns.map((n,i)=>b.ns[i]-n);
    return {name,audit,...timing,...(rounds && {delta:summary(diff),wins:diff.filter(n=>n<0).length})};
  });
  return {wide,mode,bytes,rows};
}
