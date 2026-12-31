// SPDX-License-Identifier: MIT
import {readFileSync,writeFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {buildPulmuCompiler} from "../../pulmu/runtime/js/build.mjs";
import assert from "node:assert/strict";
import {sameState} from "../../pulmu/bench/replay.mjs";
import {benchCycles,directMemory} from "../../pulmu/bench/cycle.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {pulmuCyclePasses} from "../../pulmu/tier2/specialize/function-options.mjs";
import {recordedLoop} from "../../pulmu/bench/call-loop.mjs";
import {probeSlots} from "../../pulmu/bench/slots.mjs";
import {a01Loops} from "./a01-cases.mjs";

const bytes=process.argv.includes("--cached")?readFileSync("build/wasm-compare/compiler.wasm"):buildPulmuCompiler();
const module=new WebAssembly.Module(bytes);
const sha=b=>createHash("sha256").update(b).digest("hex");
const load=f=>readFileSync("build/tiers/"+f+".json");
const profile=load("a01-wide63tr/pulmu");
const recorded=recordedLoop(JSON.parse(profile),0x9cc130n,0x9cec2bn);
const mode=process.argv.includes("--shared")?"shared":"exclusive";
const matrix=process.argv.includes("--matrix");
const checkpoints=process.argv.includes("--checkpoints");
const slots=process.argv.includes("--slots");
const prefix="build/a01-auto-"+mode;
function inspect({part,windows,other}){
  const [body]=other.variants.find(v=>v.name==="tier2").bindings;
  const mem=directMemory(module,part,false,mode);
  const e=new WebAssembly.Instance(body.module,{env:mem.env}).exports;
  const reasons=["control","split","mapping","overlap","conversion","magnitude","path","budget","generation","epoch"];
  // Match completionCounters in paged.mjs. Missing instrumentation must not look like zero aborts.
  const sample=()=>Object.fromEntries(["q","r","s",...reasons].map((k,i)=>[k,Number(e[i<3?k:i-3].value)]));
  return [0,1].map(()=>{
    const before=sample();
    for(const w of windows){
      mem.reset(w);
      const run=()=>e.f(0n,body.base,mem.epoch,0n,w.budget);
      const retired=mem.scope?mem.scope(run):run();
      sameState({retired,frame:mem.frame,pages:mem.pages},w.expected,"auto counters");
    }
    const after=sample();
    const delta=Object.fromEntries(Object.keys(before).map(k=>[k,after[k]-before[k]]));
    assert.equal(delta.r,delta.q+reasons.reduce((n,k)=>n+delta[k],0));
    return delta;
  });
}
const timing={rounds:31,warmup:384,repeats:128};
const output={mode,matrix,timing,compiler:sha(bytes),profile:sha(profile),v8:process.versions.v8,rows:[]};
for(const {name,id,lengths,owner,control=name} of a01Loops){
  const input=load("a01-diag15-b/segments/"+id);
  const groups=owner?recorded:undefined;
  const common={groups,lengths,mode,limit:128,compare:module,autoPasses:true,extra:calculation(control),checkpoints};
  const counts=benchCycles(module,JSON.parse(input),{...common,inspect,countPasses:true,rounds:0,warmup:0,repeats:1});
  const passes={};
  console.log(name,counts.inspection);
  assert.equal(counts.inspection[1].q,counts.timings.find(t=>t.mode==="candidateTier2").trips.warm);
  if(matrix)for(const pass of pulmuCyclePasses){
    const r=benchCycles(module,JSON.parse(input),{groups,lengths,mode,limit:128,compare:module,
      fpFunctions:"count-"+pass,rounds:0,warmup:0,repeats:1});
    const {bytes,sha256,floatLeaves,leafExits,leafChecks}=r.candidate.tier2;
    passes[pass]={bytes,sha256,floatLeaves,leafExits,leafChecks,trips:r.timings.find(t=>t.mode==="candidateTier2").trips};
    console.log(name,pass,bytes,leafExits,passes[pass].trips);
  }
  const timed=benchCycles(module,JSON.parse(input),{...common,probe:slots?probeSlots:undefined,save:({candidateTier2})=>{
    if(candidateTier2)writeFileSync(prefix+"-"+name+".wasm",candidateTier2);
  },...timing});
  assert.equal(timed.fixed.sha256,timed.candidate.fixed.sha256);
  assert.equal(timed.candidate.tier2.sha256,sha(readFileSync(prefix+"-"+name+".wasm")));
  assert.deepEqual(timed.tier1.map(x=>x.sha256),timed.candidate.tier1.map(x=>x.sha256));
  if(slots) {
    const actual=mode=>timed.slots.find(s=>s.mode===mode);
    assert.deepEqual(actual("candidateTier1"),{...actual("tier1"),mode:"candidateTier1"});
    assert.deepEqual(actual("candidateFixed"),{...actual("fixed"),mode:"candidateFixed"});
    assert(actual("candidateTier2")?.loads && actual("candidateTier2").stores);
  }
  if(checkpoints){
    assert.equal(counts.cuts,timed.instructions);
    assert.equal(timed.cuts,timed.instructions);
    console.log(name,"verified instruction boundaries in both images",timed.cuts);
  }
  const {ratio:{median,mad},dispatchedRatio}=timed.gap.candidate.tier2;
  console.log(name,"paired T2 auto / direct",median.toFixed(3),"MAD",mad.toFixed(3),
    "dispatch",dispatchedRatio.median.toFixed(3),"MAD",dispatchedRatio.mad.toFixed(3));
  output.rows.push({name,control,input:sha(input),counts,timed,passes});
  console.log(timed.timings.map(t=>t.mode+" "+t.median.toFixed(1)).join(" "));
}
writeFileSync(prefix+".json",JSON.stringify(output,null,2)+"\n");
