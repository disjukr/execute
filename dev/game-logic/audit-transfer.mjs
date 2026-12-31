// SPDX-License-Identifier: MIT
// Hold one promoted CALL -> RET -> consumer path fixed. Derive its shape
// from a drive and re-lift all instructions from an independent interval.
// Neither the timing input nor its answer supplies branch evidence.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFileSync,writeFileSync} from "node:fs";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {compareCycles,directMemory,checkedCuts} from "../../pulmu/bench/cycle.mjs";
import {bind,sameState} from "../../pulmu/bench/replay.mjs";
import {fetchWindow,describePart} from "../../pulmu/bench/interval.mjs";
import {summary} from "../../pulmu/bench/gap.mjs";
import {createPulmuOptimizer} from "../../pulmu/runtime/js/optimize.mjs";
import {packTransfer,returnLinks} from "../../pulmu/runtime/js/paged.mjs";
import {PC} from "../../pulmu/runtime/js/flat.mjs";
import {VERSIONED_LOCKS} from "../../pulmu/runtime/js/compiler.mjs";
import {pathShape} from "../../pulmu/tier2/promotion/candidates.mjs";
import {a01Calls} from "./a01-cases.mjs";

const sha=b=>createHash("sha256").update(b).digest("hex");
const page=pc=>pc&-4096n;
const {sites,recording,name}=a01Calls.find(c=>c.name==="bounds");
const source=readFileSync("build/wasm-compare/compiler.wasm");
const profile=readFileSync(process.argv[2]??"build/tiers/a01-votes-grouped/pulmu.json");
const input=readFileSync("build/tiers/"+recording+".json");
const module=new WebAssembly.Module(source);
const compile=createPulmuOptimizer(module);
const {entries}=JSON.parse(profile);
const owners=entries.filter(e=>e.pathTiming && BigInt(e.pc)===sites.caller);
assert.equal(owners.length,1);
const {blocks,quote}=owners[0].pathTiming;
const labels=blocks.map(b=>BigInt(b[0]));
const origin=page(sites.caller);
const pages=[...new Set(labels.map(page))];
assert.deepEqual([labels[0],labels[1],labels.at(-1)],[sites.caller,sites.target,sites.consumer]);
assert.equal(pages.length,2);
const selected=blocks.map(([key,size,next])=>{
  const pc=BigInt(key);
  const samples=entries.filter(e=>e.tier==="tier1" && e.thread===owners[0].thread && page(BigInt(e.pc))===page(pc))
    .flatMap(e=>e.blockCounts??[]).filter(b=>b[0]===Number(pc-page(pc)) && b[1]===size);
  assert.equal(samples.length,1,"Expected one Tier 1 sample at "+pc.toString(16));
  // The final page totals can include later visits through other roots.
  // Cap plain transfers at the original quote. Keep conditional votes exact.
  const [,,total,taken]=samples[0];
  const visits=Math.min(quote.crossings,total);
  assert(visits>0 && (taken===-1 || taken>=0 && taken<=visits && visits===total));
  return {pc,size,visits,branch:taken<0?0:visits+taken,...(next===String(sites.consumer) && {target:sites.consumer})};
});
const scale=Math.max(1,...selected.map(row=>row.visits/16383));
const timing={rounds:31,warmup:384,repeats:128};
const result={compiler:sha(source),v8:process.versions.v8,profile:sha(profile),input:sha(input),
  blocks,quote,selected:selected.map(r=>[String(r.pc),r.size,r.visits,r.branch]),timing,runs:[]};

function pathJob(part,maximum) {
  const sources=pages.map(base=>fetchWindow(part,base));
  return {bytes:Buffer.concat(sources),windows:pages.map((base,i)=>({delta:base-origin,length:sources[i].length})),
    entries:labels.map(pc=>pc-origin),pairCount:labels.length,edges:returnLinks(selected).map(pc=>pc-origin),
    longMode:false,maximum,tier:"tier2",atomicEpoch:true,shared:VERSIONED_LOCKS,hotPath:true,measure:true,
    weights:BigUint64Array.from(selected,(row,i)=>packTransfer(i,row.size,row.visits,row.branch,scale)),
    advice:Uint32Array.from(selected,(row,i)=>i+row.size*4096)};
}

// Keep every other recorded root in the same baseline. In particular,
// a side exit still pays for the rest of the actual interval.
function installed(part,desc,maximum,seed) {
  const images=new Map(pages.map(base=>{
    const entries=Array.from(desc.roots.get(base),pc=>Number(pc-base));
    const image=compile({bytes:fetchWindow(part,base),entries,hints:Uint32Array.from(entries),
      longMode:false,tier:"tier1",maximum,shared:VERSIONED_LOCKS,measure:true});
    assert(image.module);
    return [base,image];
  }));
  return body=>({name:"region",seed,prepare:()=>({promotions:false,hotPaths:false,
    observe(_bytes,_wide,_limit,offer,_shared,base) {
      const image=images.get(base);
      if(image && base===origin) {
        const offset=Number(sites.caller-origin);
        offer({...body,starts:[offset]});
        const starts=image.starts.filter(n=>n!==offset);
        if(starts.length)offer({...image,starts});
      } else if(image)offer(image);
      return {publish(){},close(){}};
    }})});
}

function inspect(body,data,windows) {
  const {f,q}=new WebAssembly.Instance(body.module,{env:data.env}).exports;
  function pass() {
    const before=q?.value;
    const exits=[];
    for(const w of windows) {
      data.reset(w);
      const run=()=>f(0n,origin,data.epoch,0n,w.budget);
      const retired=data.scope?data.scope(run):run();
      if(retired===w.budget)sameState({retired,frame:data.frame,pages:data.pages},w.expected,"transfer");
      else exits.push([Number(retired),Number(w.budget),data.frame[PC].toString(16)]);
    }
    return {exits,...(q && {completed:Number(q.value-before)})};
  }
  return {bytes:body.wasmBytes,sha256:sha(body.wasm),cold:pass(),warm:pass(),run:budget=>f(0n,origin,data.epoch,0n,budget)};
}

for(const mode of ["exclusive","shared"]) {
  let control;
  const {inspection:{part,wide,windows,head},control:direct}=benchCalls(module,JSON.parse(input),{
    ...sites,mode,abi:"adaptive",prepared:true,inspect:x=>x,
    control(ctx) {
      const rows=calculation(name)(ctx);
      [control]=rows;
      return rows;
    }});
  assert(!wide && head===sites.caller && windows.length>0);
  const desc=describePart(part,wide);
  const {maximum}=control;
  const task=pathJob(part,maximum);
  const prepare=installed(part,desc,maximum,windows[0]);
  const programs=[],checks=[],images={};
  const passPlan={version:1,budget:"extended",reason:"weighted-return"};
  for(const [key,options] of [["path",{}],["auto",{passPlan}],["diagnostic",{passPlan,countPasses:true}]]) {
    const body=compile({...task,...options});
    assert(body.module);
    if(options.passPlan)assert.equal(body.selection.applied,"function");
    const got=pathShape(body.module,labels).blocks.map(b=>[String(b.pc),b.steps,b.next===undefined?"":String(b.next),b.arm]);
    assert.deepEqual(got,blocks);
    assert.deepEqual(body.starts,[head-origin]);
    const data=directMemory(module,part,wide,mode);
    const {run,...info}=inspect(body,data,windows);
    const cpu=bind(module,part,wide,prepare(body),desc,false,mode);
    // Replay the installed version separately to check which tier
    // retired the work. No clock or trace hook changes a timed body.
    if(key!=="diagnostic") {
      const traced=bind(module,part,wide,prepare(body),desc,true,mode);
      for(const w of windows)traced.window(w,w.budget,w.expected,1);
      info.work=traced.metrics();
      assert.equal(info.work.jit,windows.reduce((n,w)=>n+Number(w.budget),0));
      if(key==="auto") {
        assert.equal(info.work.tier2,info.work.jit);
        assert.equal(info.work.calls,windows.length);
      }
    }
    for(const w of windows)cpu.window(w,w.budget,w.expected,1);
    checks.push({name:key,cpu});
    if(key==="diagnostic")assert.equal(info.warm.completed,windows.length);
    else {
      programs.push({...cpu.cycle,name:key,work:cpu.work});
      writeFileSync("build/a01-transfer-"+mode+"-"+key+".wasm",body.wasm);
      if(key==="auto") {
        assert.equal(info.warm.exits.length,0);
        programs.push({...data,run,name:"body"});
      }
    }
    images[key]=info;
  }
  const t=compareCycles([...programs,control],windows,timing);
  const ref=bind(module,part,wide,-1,desc,false,mode);
  const cuts=checkedCuts(ref,checks,windows);
  assert.equal(cuts,windows.reduce((n,w)=>n+Number(w.budget),0));
  const ns=key=>t.timings.find(t=>t.mode===key).ns;
  const median=a=>summary(a).median.toFixed(3);
  console.log(mode,"windows",windows.length,"cuts",cuts,"side exits",images.path.warm.exits.length,
    "->",images.auto.warm.exits.length,"commits",images.diagnostic.warm.completed,
    "calls",images.path.work.calls,"->",images.auto.work.calls);
  for(const {name:key} of programs) {
    const ratio=other=>median(ns(key).map((n,i)=>n/ns(other)[i]));
    console.log(key,median(ns(key)),"ns / direct",ratio(name),"/ path",ratio("path"));
  }
  result.runs.push({mode,direct,images,cuts,...t});
}
writeFileSync("build/a01-transfer.json",JSON.stringify(result)+"\n");
