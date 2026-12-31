// SPDX-License-Identifier: MIT
// Reconstruct a multi-page baseline using its observed blocks and
// instruction counts. The test windows supply the code bytes and
// input states but no branch weights, return hints or expected answers.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {importLimit} from "../../pulmu/bench/call-loop.mjs";
import {checkedCuts,compareCycles,directMemory,snapshots} from "../../pulmu/bench/cycle.mjs";
import {callIntervals} from "../../pulmu/bench/direct-calls.mjs";
import {summary} from "../../pulmu/bench/gap.mjs";
import {decodeRecording,describePart,fetchWindow} from "../../pulmu/bench/interval.mjs";
import {bind,sameState} from "../../pulmu/bench/replay.mjs";
import {Compiler,VERSIONED_LOCKS} from "../../pulmu/runtime/js/compiler.mjs";
import {a01Calls} from "./a01-cases.mjs";

const sha=b=>createHash("sha256").update(b).digest("hex");
const page=pc=>pc&-4096n;
const {name,sites}=a01Calls.find(c=>c.name==="bounds");
const {caller:head,target:site,consumer}=sites;
const base=page(head),other=page(site);
const profile=readFileSync(process.argv[3]??"build/tiers/a01-votes-repair/pulmu.json");
const {entries}=JSON.parse(profile);
const owners=entries.filter(e=>e.tier==="tier1" && e.blockCounts?.some(b=>base+BigInt(b[0])===head) &&
  page(BigInt(e.pc))===base && e.unlinkedBlocks?.some(b=>BigInt(b[0])===site));
assert.equal(owners.length,1);
const [owner]=owners;
const live=entries.filter(e=>e.thread===owner.thread && e.bodyId===owner.bodyId);
const keys=new Set(entries.filter(e=>e.thread===owner.thread && page(BigInt(e.pc))===other).map(e=>e.pageKey));
assert.equal(keys.size,1);
const [targetKey]=keys;
const labels=owner.blockCounts.map(([offset,size])=>[base+BigInt(offset),size]);
const privateRows=owner.unlinkedBlocks.map(([pc,size])=>[BigInt(pc),size]);
assert.equal(labels.length,owner.links);
assert(privateRows.every(([pc])=>page(pc)===other));
// The final profile exposes public link indices only for entries
// with activity. Place the rest in counter order. This recovers all
// observed labels but does not imply a byte-identical subscription.
const roots=Array(owner.links).fill(undefined);
for(const e of live) {
  assert(e.linkIndex>=0 && e.linkIndex<owner.links && roots[e.linkIndex]===undefined);
  roots[e.linkIndex]=BigInt(e.pc);
}
for(const [pc] of labels)if(!roots.includes(pc))roots[roots.indexOf(undefined)]=pc;
const order=roots.concat(privateRows.map(([pc])=>pc));
assert.equal(new Set(order).size,labels.length+privateRows.length);
const sizes=new Map(labels.concat(privateRows));
const timing={rounds:31,warmup:384,repeats:128};
const sources={};
if(process.argv[2])sources.before=readFileSync(process.argv[2]);
sources.current=readFileSync("build/wasm-compare/compiler.wasm");
const current=new WebAssembly.Module(sources.current);
const report={profile:sha(profile),body:owner.bodyId,observedBytes:owner.bodyBytes,
  public:roots.length,knownOrder:live.length,labels:order.map(pc=>[pc.toString(16),sizes.get(pc)]),
  v8:process.versions.v8,timing,runs:[]};

function compile(bytes,part,mode,countPasses=false) {
  const module=new WebAssembly.Module(bytes);
  const data=directMemory(module,part,false,mode);
  const sources=[base,other].map(pc=>fetchWindow(part,pc));
  const windows=[base,other].map((base,i)=>({base,length:sources[i].length}));
  const maximum=importLimit(sources[0],false,data.maximum,owner.pageKey);
  assert.equal(importLimit(sources[1],false,data.maximum,targetKey),maximum);
  // No indirect edges survive in the profile. The stack proof must
  // establish the inner return itself, independent of the replay.
  const edges=[];
  const c=new Compiler(module);
  const image=c.compileRegion(Buffer.concat(sources),windows,edges,order,maximum,{
    tier:1,longMode:false,atomicEpoch:true,shared:VERSIONED_LOCKS,advice:"returns",byteFills:true,countPasses,
  });
  assert.deepEqual(new Set(c.blocks()),new Set(order));
  const code=new WebAssembly.Module(image);
  assert.equal(WebAssembly.Module.exports(code).some(e=>e.name==="q"),countPasses);
  const advice=new DataView(WebAssembly.Module.customSections(code,"pulmu:advice")[0]);
  assert.equal(advice.getUint8(0),2);
  const found=new Set();
  for(let i=1;i<advice.byteLength;i+=4) {
    const word=advice.getUint32(i,true);
    if(!word)continue;
    const pc=order[word&4095];
    assert.equal((word>>>12)&255,sizes.get(pc));
    found.add(pc);
  }
  assert.equal(found.size,order.length);
  const artifact={module:code,tier:1,starts:roots.map(pc=>Number(pc-base)),pcs:order,edges,deopt:true};
  return {module,data,artifact,image};
}

// Count completed transactions on a separately compiled diagnostic
// copy. The timed module has the ordinary baseline counters only.
function inspect(code,module,part,mode,windows) {
  const data=directMemory(module,part,false,mode);
  const {f,p,q}=new WebAssembly.Instance(code,{env:data.env}).exports;
  const votes=[];
  function pass() {
    const count=q?.value;
    for(const w of windows) {
      data.reset(w);
      const run=()=>f(0n,base,data.epoch,0n,w.budget);
      const retired=data.scope?data.scope(run):run();
      sameState({retired,frame:data.frame,pages:data.pages},w.expected,"private transfer");
      votes.push(Array.from({length:128},(_,i)=>p(i)));
    }
    if(q)return Number(q.value-count);
  }
  return {cold:pass(),warm:pass(),votes};
}

for(const [set,ids] of [["b",["021","022","023","024","025","026","031","032"]],
    ["a",["018","021","024","026","027","028","029","031","033"]]])for(const id of ids) {
  const source="a01-diag15-"+set+"/segments/"+id;
  const input=readFileSync("build/tiers/"+source+".json");
  const {parts,wide}=decodeRecording(JSON.parse(input));
  assert(!wide && parts.length===1);
  const [part]=parts,desc=describePart(part,false);
  const {ranges}=callIntervals(part,new Map(desc.events),head,undefined,site,consumer,2);
  const entered=part.pcs.filter(pc=>pc===head).length;
  for(const mode of ["exclusive","shared"]) {
    const ref=bind(current,part,false,-1,desc,false,mode);
    const windows=snapshots(ref,part,ranges,true);
    const work=windows.reduce((n,w)=>n+Number(w.budget),0);
    const programs=[],checks=[],images={};
    let baseline,control,excluded;
    try {
      [control]=calculation(name)({module:current,part,wide,mode,windows,head,site,consumer});
    } catch(error) {
      if(!/^Unproven range for radii at /.test(error.message))throw error;
      excluded=error.message;
    }
    for(const [key,bytes] of Object.entries(sources)) {
      const built=compile(bytes,part,mode);
      const {module,data,artifact,image}=built;
      const info=images[key]={compiler:sha(bytes),bytes:image.length,sha256:sha(image)};
      const {votes}=inspect(artifact.module,module,part,mode,windows);
      if(baseline)assert.deepEqual(votes,baseline);
      baseline=votes;
      info.votes=sha(Buffer.from(BigInt64Array.from(votes.flat()).buffer));
      if(key==="current") {
        const counted=compile(bytes,part,mode,true);
        const {votes:diagnostic,...counts}=inspect(counted.artifact.module,module,part,mode,windows);
        assert.deepEqual(diagnostic,votes);
        assert(counts.warm>0 && counts.warm<=windows.length && counts.cold<=windows.length);
        info.commits=counts;
      }
      const variant={name:key,seed:windows[0],prepare:()=>({promotions:false,hotPaths:false,
        observe(_bytes,_wide,_limit,offer,_shared,pc) {
          if(pc===base)offer(artifact);
          return {publish(){},close(){}};
        }})};
      const linked=trace=>bind(module,part,false,variant,desc,trace,mode);
      const cpu=linked(false),traced=linked(true);
      for(const w of windows)traced.window(w,w.budget,w.expected,1);
      info.work=traced.metrics();
      assert.equal(info.work.jit,work);
      assert.equal(info.work.tier3,0);
      assert.equal(info.work.calls,windows.length);
      checks.push({name:key,cpu});
      const {f}=new WebAssembly.Instance(artifact.module,{env:data.env}).exports;
      programs.push({...data,name:key,run:b=>f(0n,base,data.epoch,0n,b)},
        {...cpu.cycle,name:key+"Dispatch",work:cpu.work});
    }
    const cuts=checkedCuts(ref,checks,windows);
    assert.equal(cuts,work);
    const line=[set+id,mode,"calls",windows.length,"cuts",cuts,"commits",images.current.commits];
    const run={source,mode,input:sha(input),entered,calls:windows.length,cuts,images,excluded};
    if(control) {
      run.direct=sha(control.image);
      const selected=process.argv[4]??"all";
      if(selected==="all" || selected.split(",").includes(set+id)) {
        const t=compareCycles([...programs,control],windows,timing);
        Object.assign(run,t);
        const ns=k=>t.timings.find(x=>x.mode===k).ns;
        const ratio=k=>summary(ns(k).map((x,i)=>x/ns(name)[i])).median.toFixed(3);
        for(const {name:key} of programs)line.push(key,ratio(key));
      }
    }
    console.log(...line,excluded??"");
    report.runs.push(run);
  }
}
writeFileSync("build/a01-baseline.json",JSON.stringify(report)+"\n");
