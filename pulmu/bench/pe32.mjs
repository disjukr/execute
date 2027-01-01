// SPDX-License-Identifier: MIT
// Price baseline changes on the same recorded i386 pages and execution
// order. Compiler timings and instrumented runs never enter the samples.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFileSync,statSync} from "node:fs";
import {join} from "node:path";
import {Compiler} from "../runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {describePart} from "./interval.mjs";
import {pathTraining} from "./hot-path.mjs";
import {bind,sameState} from "./replay.mjs";
import {probeSlots} from "./slots.mjs";
import {summary} from "./gap.mjs";

const sha=bytes=>createHash("sha256").update(bytes).digest("hex");

function prepare(source,part,desc,mode) {
  const {name,module,compile}=source;
  const pages=[];
  if(source.tier0) {
    // No offers or JIT training. Let both engines cache their own
    // decoded operands during the same number of untimed passes.
    const run=(_,trace)=>bind(module,part,false,0,desc,trace?"execution":false,mode);
    const id={name};
    return {cpu:run(id,false),pages,id,run,ms:[]};
  }
  let plan;
  // Each CPU sees the very same offers, including the module metadata.
  const {training}=pathTraining(module,part,false,desc,()=>job=>{
    const output=compile({...job,measure:true});
    if (output.module) {
      const {wasmBytes,compileMs,starts,wasm,metrics}=output;
      pages.push({wasmBytes,compileMs,starts,sha256:sha(wasm),metrics});
    } else pages.push({unsupported:true});
    return output;
  });
  const id={name,prepare:(...args)=>plan??=training.prepare(...args)};
  const run=(variant,trace)=>bind(module,part,false,variant,desc,trace,mode);
  const cpu=run(id,false);
  return {cpu,pages,id,run,ms:[]};
}

export function readPe32Compiler(path) {
  if(!statSync(path).isDirectory()) return readFileSync(path);
  const image=new WebAssembly.Module(readFileSync(join(path,"assets","process.wasm")));
  const sections=WebAssembly.Module.customSections(image,"execute.pulmu");
  if(sections.length!==1) throw Error("Expected one Pulmu compiler in "+path);
  return Buffer.from(sections[0]);
}

// Recreate the two-page Tier 1 fallback for the observed entry set.
// Like PagedCpu's split recovery this ignores profile hints, retains
// the original segment calculations and does not discover new roots.
function repairCompiler(module) {
  const compiler=new Compiler(module),base=0x10000000n;
  return ({bytes,entries,maximum,shared,measure})=>{
    const report=measure && compiler.measureNext();
    const start=performance.now();
    compiler.load(bytes,base,false);
    const wasm=compiler.compile(entries.map(pc=>base+BigInt(pc)),maximum,{
      tier:1,paged:true,relocate:true,shared,follow:false,splitRepair:true,
    });
    if (!wasm) return {unsupported:true};
    const emitted=performance.now(),body=new WebAssembly.Module(wasm);
    return {module:body,tier:1,starts:entries,splitRepair:true,deopt:false,wasm,
      wasmBytes:wasm.length,compileMs:performance.now()-start,metrics:report && report(emitted)};
  };
}

export function pe32Source(name,module,{splitRepair=false,tier0=false}={}) {
  if(tier0) {
    assert.ok(!splitRepair,"Tier 0 cannot use a JIT repair");
    return {name,module,tier0};
  }
  const compile=splitRepair?repairCompiler(module):createPulmuOptimizer(module,{byteFills:true});
  return {name,module,compile};
}

function checkpoints(module,part,desc,mode,rows) {
  const ref=bind(module,part,false,-1,desc,false,mode).cursor();
  const check=rows.map(r=>r.cpu.cursor());
  const ends=new Set([...part.inputs.keys(),part.pcs.length]);
  for (let i=0;i<desc.events.length;i+=Math.max(1,Math.ceil(desc.events.length/24))) {
    const [n]=desc.events[i];
    if (n) ends.add(n);
    ends.add(n+1);
  }
  for (const n of [1,2,3,7,15,31,63,64,65,127,255,511,1023]) if(n<part.pcs.length) ends.add(n);
  for (const end of [...ends].sort((a,b)=>a-b)) {
    const state=ref(end);
    for (const [i,go] of check.entries()) sameState(go(end),state,rows[i].id.name+" at "+end);
  }
  return ends.size;
}

export function comparePe32(sources,part,{mode="exclusive",warmup=32,rounds=15,repeats=8,
  slots=false,cuts=false,reverse=false}={}) {
  assert.equal(sources.length,2);
  assert.ok(!slots || !sources.some(s=>s.tier0),"Slot probes require JIT bodies");
  assert.ok(["checked","shared","exclusive"].includes(mode));
  for (const n of [warmup,rounds,repeats]) assert.ok(Number.isSafeInteger(n) && n>0);
  const desc=describePart(part,false);
  const order=reverse?[1,0]:[0,1];
  const rows=[];
  for (const i of order) rows[i]=prepare(sources[i],part,desc,mode);
  // Split budgets can introduce new roots. Do these only after timing.
  for (let n=0;n<warmup;n++) for (const row of rows) row.cpu.pass();
  const work=rows.map(row=>row.cpu.work());
  // ABBA/BAAB within each pair. pass() excludes restoring and checking
  // the recorded frame and pages, even for very short slices.
  for (let round=0;round<rounds;round++) {
    const samples=[0,0];
    for (const turn of [0,1,1,0]) {
      const i=order[turn^(round&1)];
      for (let n=0;n<repeats;n++) samples[i]+=rows[i].cpu.pass();
    }
    for (const [i,row] of rows.entries()) {
      assert.equal(row.cpu.work(),work[i],"Compilation during timed run");
      row.ms.push(samples[i]/(2*repeats));
    }
  }
  const stops=cuts?checkpoints(sources[0].module,part,desc,mode,rows):0;
  const results=rows.map(({id,run,pages,ms},i)=>{
    const trace=run(id,true);
    trace.pass();
    const first=trace.metrics();
    if(sources[i].tier0) {
      // The first pass may still be building the dispatch links that
      // admit a lease. Price one complete warm pass, never the sum of
      // the warmup runs. Keep first-use counts for cold-start analysis.
      for(let n=1;n<warmup;n++) trace.pass();
      const before=trace.metrics();
      trace.pass();
      const counters=trace.metrics();
      for(const key of Object.keys(counters)) counters[key]-=before[key];
      return {name:id.name,pages,counters,cold:first,ms};
    }
    const counters=first;
    // The diagnostic trace counts every adapter call. Probe actual
    // operations separately, keeping private mappings eligible.
    const probe=slots && counters.jit && probeSlots([id],run,null,null)[0];
    return {name:id.name,pages,counters,ms,...(probe && {probe})};
  });
  const ratios=results[1].ms.map((x,i)=>x/results[0].ms[i]);
  assert.ok(ratios.every(n=>Number.isFinite(n) && n>0),"Unresolved clock samples");
  return {mode,retired:part.retired,stops,counts:desc.counts,results,ratio:summary(ratios)};
}
