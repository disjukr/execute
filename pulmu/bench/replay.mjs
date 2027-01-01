// SPDX-License-Identifier: MIT
import {Compiler, VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {createPulmuPageClient, createPulmuPageRegistry} from "../runtime/js/pages.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {PagedCpu} from "../runtime/js/paged.mjs";
import {PC, LOCK, STOP} from "../runtime/js/flat.mjs";
import {memoryFor} from "./replay-memory.mjs";
import {earlyEntry,loopVariants} from "./call-loop.mjs";
import {pathTraining} from "./hot-path.mjs";
import {ReferenceCpu} from "../reference/bridge/cpu.mjs";
import {decodeRecording, describePart, fetchWindow, boundary} from "./interval.mjs";

const hex = n => "0x"+n.toString(16);
const median = values => {
  const sorted = values.slice().sort((a,b) => a-b);
  return (sorted[sorted.length >> 1] + sorted[(sorted.length-1) >> 1]) / 2;
};

function check(condition,message) {
  if (!condition) throw Error(message);
}

// Compile the observed page entries before execution. The production page
// offer path still compares all code including the 14-byte fetch suffix.
// A missing entry must not turn the AOT measurement into a JIT benchmark.
function ahead(module, part, roots, wide, maximum) {
  const compiler = new Compiler(module);
  const prepared = new Map();
  for (const [base,entries] of roots) {
    const source = fetchWindow(part,base);
    const pending = new Set(entries);
    const artifacts = [];
    while (pending.size) {
      const batch = Array.from(pending).slice(0,64);
      compiler.load(source,base,wide);
      const bytes = compiler.compile(batch,maximum,
        {tier:3,shared:VERSIONED_LOCKS,paged:true,relocate:true,deopt:true});
      check(bytes?.length,"No AOT code for "+hex(batch[0]));
      const starts = compiler.blocks().map(pc => Number(pc-base));
      const before = pending.size;
      for (const pc of compiler.blocks()) pending.delete(pc);
      check(pending.size < before,"Missing AOT root "+hex(batch[0]));
      artifacts.push({module:new WebAssembly.Module(bytes),tier:3,starts,deopt:true,cache:"aot"});
    }
    prepared.set(base,{source,artifacts});
  }
  return {promotions:false,observe(code,_mode,_limit,offer,_sharing,base) {
    const page = prepared.get(base);
    if (page) {
      check(page.source.equals(code),"Changed AOT page "+hex(base));
      for (const artifact of page.artifacts) offer(artifact);
    }
    return {publish(){},close(){}};
  }};
}

// Both runs use the same worker and page logic. Only one may promote.
// Respond synchronously and price work at a fixed instruction count so
// a slow build cannot defer an installation beyond a checkpoint.
function workerSetup(module, promote, after, trace) {
  const counters = {baseline:0, requests:0, installed:0, bytes:0, paths:0, guards:0, records:0};
  const optimize = createPulmuOptimizer(module);
  function submit(request, receive) {
    const result = optimize(trace ? {...request,measure:true} : request);
    if (request.tier === "tier2") ++counters.requests;
    if (result.tier === 2) {
      counters.bytes += result.wasmBytes;
      if (trace) {
        counters.paths += result.metrics.integerPaths ?? 0;
        counters.guards += result.metrics.pathGuards ?? 0;
        counters.records += result.metrics.recordPaths ?? 0;
      }
    } else if (result.tier === 1) {
      ++counters.baseline;
    }
    receive(result);
    return {cancel(){}};
  }
  const worker = {};
  const registry = createPulmuPageRegistry({
    compile:submit, notify:(_id,msg)=>client.receive(msg),
  });
  const client = createPulmuPageClient(registry.index,msg=>registry.handle(worker,msg,worker),promote);
  return {
    counters,
    options:{pages:client, baseline:Object.assign(submit,{offload:true}), follow:"observed",
      warmup:2, promoteAfter:after, promotionClock:false},
  };
}

export function bind(module, part, wide, id, desc, trace, mode="checked", observed=false, countPages=false) {
  const tier = typeof id === "number" ? id : 1;
  const {config,pages,calls:lookups} = memoryFor(module,part,wide,mode,countPages);
  const prepared = id.prepare?.(part,config.maximum);
  const worker = typeof id === "number" || prepared ? null : workerSetup(module,id.promote,id.after,trace);
  const label = tier === -1 ? "Reference" : id.name ?? "Tier "+tier;
  let installMs = 0, installed = 0, compiled = 0, emittedBytes = 0, pathInstallMs = 0;
  const cpu = tier === -1 ? new ReferenceCpu(config) : new PagedCpu(module,{
    ...config, tier, trace, deopt:true,
    ...(observed && (tier === 1 || tier === 2) && {follow:"observed",warmup:2}),
    pages:tier === 3 ? ahead(module,part,desc.roots,wide,config.maximum) : prepared,
    ...worker?.options,
    onInstall:({tier:actual,ms}) => {
      installMs+=ms;
      if (prepared && actual===2) pathInstallMs+=ms;
      if (actual === tier) ++installed;
      if (worker && actual === 2) ++worker.counters.installed;
    },
    onCompile:({pc,size}) => {
      if (tier === 3) throw Error("Dynamic compilation in AOT replay at "+hex(pc));
      ++compiled;
      emittedBytes += size;
    },
  });
  function reset(snapshot=part) {
    cpu.frame.set(snapshot.before);
    for (let i=0; i<pages.length; ++i) pages[i].set(snapshot.pages[i].initial);
  }
  function verify(n) {
    check(n === BigInt(part.retired),label+" retired "+n+" instead of "+part.retired);
    for (let i=0; i<LOCK; ++i) {
      if (part.after[i] !== cpu.frame[i])
        throw Error(label+" frame["+i+"] "+hex(cpu.frame[i])+" instead of "+hex(part.after[i]));
    }
    for (let i=0; i<pages.length; ++i) {
      const expected = part.pages[i].final;
      if (!pages[i].equals(expected)) {
        const at = pages[i].findIndex((b,j) => b!==expected[j]);
        throw Error(label+" page "+i+" byte "+hex(at)+" = "+pages[i][at]+" instead of "+expected[at]);
      }
    }
  }
  function apply(at) {
    const changes = part.inputs.get(at);
    if (!changes) return;
    for (const {index,offset,old,data} of changes) {
      const page = pages[index];
      check(page.subarray(offset,offset+old.length).equals(old),
        label+" page "+index+" differs before external write at "+at);
      page.set(data,offset);
    }
  }
  function cursor(snapshot,entry=0) {
    reset(snapshot);
    let retired = BigInt(entry), pos = entry;
    return end => {
      const pc = part.pcs[pos];
      if (cpu.frame[PC] !== pc) throw Error(label+" diverged before instruction "+pos+
        " at "+hex(cpu.frame[PC])+" instead of "+hex(pc));
      const n = cpu.run(BigInt(end-pos));
      retired += n;
      if (end < part.pcs.length && (cpu.frame[STOP] || n !== BigInt(end-pos)))
        throw Error(label+" stopped early before instruction "+end);
      apply(end);
      pos = end;
      if (end === part.pcs.length) verify(retired);
      return {retired,frame:cpu.frame,pages};
    };
  }
  function path(single) {
    const runTo = cursor();
    if (single) {
      for (let i=1; i<=part.pcs.length; ++i) runTo(i);
    } else {
      const stops = new Set([...desc.events.map(([at])=>at+1),...part.inputs.keys(),part.pcs.length]);
      for (const end of Array.from(stops).sort((a,b)=>a-b)) runTo(end);
    }
  }
  const chunks = [];
  let offset = 0;
  for (const end of new Set([...part.inputs.keys(),part.pcs.length])) {
    chunks.push({end,budget:BigInt(end-offset)});
    offset=end;
  }
  function pass() {
    reset();
    let ms=0, retired=0n;
    for (const {end,budget} of chunks) {
      const start = performance.now();
      const n = cpu.run(budget);
      ms += performance.now()-start;
      retired += n;
      if (end < part.pcs.length) check(n === budget && !cpu.frame[STOP] && cpu.frame[PC] === part.pcs[end],
        label+" diverged before external write at "+end);
      apply(end);
    }
    verify(retired);
    return ms;
  }
  function window(snapshot,budget,expected,count) {
    let ms=0;
    for (let i=0;i<count;++i) {
      reset(snapshot);
      const start=performance.now();
      const n=cpu.run(budget);
      ms+=performance.now()-start;
      sameState({retired:n,frame:cpu.frame,pages},expected,label+" after call loop");
    }
    return ms/count;
  }
  // Touch every recorded code page before using a multi-page body.
  // Exclude this preparation pass from all steady state counters.
  // A locally compiled prefix may already cover a later loop head.
  // Claim the supplied cycle binding first on its own reference state.
  if (prepared && id.seed) window(id.seed,id.seed.budget,id.seed.expected,1);
  if (prepared) path(true);
  function transfers() {
    const rows = cpu.profile();
    const slots = key => rows.reduce((n,e)=>n+Number(e.calls)*(e[key]??0),0);
    return {inputs:slots("frameInputs"),outputs:slots("frameOutputs")};
  }
  const initial = prepared && trace ? {...cpu.counters(),...transfers()} : {};
  function metrics() {
    const {calls,retired,tier2Retired,precompiledRetired,repairs,shortBudget,misses} = cpu.counters();
    if (prepared) {
      const {inputs,outputs} = transfers();
      return {mode:id.name,calls:Number(calls-initial.calls),jit:Number(retired-initial.retired),
        tier2:Number(tier2Retired-initial.tier2Retired),repairs:Number(repairs-initial.repairs),
        shortBudget:Number(shortBudget-initial.shortBudget),misses:Number(misses-initial.misses),
        inputs:inputs-initial.inputs,outputs:outputs-initial.outputs,pathInstallMs};
    }
    let tape;
    if(tier===0 && trace) {
      const {directRetired,directCalls,handlerAttempts,replays,batched,leaseRetired}=cpu.transfers();
      tape={directRetired,directCalls,handlerAttempts,replays,batched,leaseRetired};
    }
    return {...tape,...(worker && {mode:id.name,worker:{...worker.counters}}),
      installed, compiled, emittedBytes, calls:Number(calls), jit:Number(retired), tier2:Number(tier2Retired),
      aot:Number(precompiledRetired), repairs:Number(repairs)};
  }
  function traffic() {
    lookups.read=lookups.write=lookups.fetch=lookups.walks=0;
    pass();
    return {pageReads:lookups.read,pageWrites:lookups.write,codeFetches:lookups.fetch,dataWalks:lookups.walks};
  }
  const work = () => compiled + (worker ? worker.counters.baseline + worker.counters.requests : 0);
  function votes() {
    const rows=new Map(), returns=new Map();
    const profile=cpu.profile({},returns);
    for(const entry of profile) for(const [offset,size,visits,taken] of entry.blockCounts??[]) {
      const pc=(entry.pc&-4096n)+BigInt(offset);
      rows.set(pc,{pc,size,visits,branch:taken<0?0:visits+taken,entries:0,target:returns.get(pc)});
    }
    for(const e of profile) {
      const row=rows.get(e.pc);
      if(row && e.tier===1) row.entries+=Number(e.calls-e.shortBudget-e.misses);
    }
    return rows;
  }
  return {pass,path,cursor,window,metrics,traffic,work,votes,maximum:config.maximum,
    cycle:{reset,installMs,run:budget=>cpu.run(budget),frame:cpu.frame,pages}};
}

// Subtract all single-instruction preload work, including completed
// one-step blocks. Interior entries remain part of the same Tier 1 body.
export function trainPath(module,part,wide,desc,memory,earlier,compare,seed) {
  const {training,choose}=pathTraining(module,part,wide,desc,compare);
  const run=bind(module,part,wide,training,desc,true,memory);
  const before=run.votes();
  if (seed?.training) {
    for (const w of seed.training) run.window(w,w.budget,w.expected,1);
  } else run.pass();
  const rows=run.votes();
  for(const [pc,row] of rows) {
    const prior=before.get(pc);
    if(prior) {
      check(row.size===prior.size && row.visits>=prior.visits && row.branch>=prior.branch,
        "Non-cumulative Tier 1 path measurements");
      row.entries-=prior.entries;
      row.visits-=prior.visits;
      row.branch-=prior.branch;
    }
    if(!row.visits) rows.delete(pc);
  }
  return earlier?earlyEntry(module,part,run.maximum,earlier,rows):choose(run.maximum,rows,seed);
}

export function sameState(actual,expected,label) {
  check(actual.retired === expected.retired,label+" retirement mismatch");
  const slot = actual.frame.findIndex((x,i)=>x!==expected.frame[i]);
  if (slot >= 0) throw Error(label+" frame["+slot+"] "+hex(actual.frame[slot])+
    " instead of "+hex(expected.frame[slot]));
  for (const [i,page] of actual.pages.entries()) {
    if (!page.equals(expected.pages[i])) {
      const byte = page.findIndex((x,j)=>x!==expected.pages[i][j]);
      throw Error(label+" page "+i+" differs at "+hex(byte));
    }
  }
}

// Retain complete cycles that visited the recorded continuation. The
// selector uses only recorded PCs, independently of either JIT.
export function* loopTrips(part,{head,site}) {
  let entry=-1,latch=-1;
  for (const [i,pc] of part.pcs.entries()) {
    if (pc===site) latch=i;
    if (pc!==head) continue;
    const length=i-entry;
    if (entry>=0 && latch>entry && length<=512) yield {entry,length};
    entry=i;
  }
}

// Time the longest uninterrupted stretch of complete trips, by retired
// instructions. An input at the entry belongs to the saved snapshot.
// Neither a service response nor a later write can cross the clock.
function timeLoop(part,reference,variants,rounds,repeats) {
  let best,current;
  const inputs=Array.from(part.inputs.keys());
  for (const {entry,length} of loopTrips(part,variants[0].id)) {
    if (inputs.some(at=>at>entry && at<=entry+length)) continue;
    if (current?.end===entry) {
      current.end+=length;
      ++current.trips;
    } else current={entry,end:entry+length,trips:1};
    if (!best || current.end-current.entry>best.end-best.entry) best=current;
  }
  if (!best) return null;
  const {entry,end,trips}=best;
  const advance=reference.cursor();
  let snapshot=part;
  if (entry>0) {
    for (const at of inputs) if (at<entry) advance(at);
    const {frame,pages}=advance(entry);
    snapshot={before:frame.slice(0,LOCK),pages:pages.map(p=>({initial:Buffer.from(p)}))};
  }
  const budget=BigInt(end-entry);
  const expected={...advance(end),retired:budget};
  const rows=variants.map(({id,cpu})=>{
    const run=count=>cpu.window(snapshot,budget,expected,count);
    run(8);
    return {tier:id.name,samples:[],run,before:cpu.work()};
  });
  for (let i=0;i<rounds;++i) {
    for (let j=0;j<rows.length;++j) {
      const row=rows[(i+j)%rows.length];
      row.samples.push(row.run(repeats));
    }
  }
  const timings=rows.map(({tier,samples,before},i)=>{
    const ms=median(samples);
    return {tier,ms,ns:ms*1e6/(end-entry),samples,madMs:median(samples.map(t=>Math.abs(t-ms))),
      jobsDuringTiming:variants[i].cpu.work()-before};
  });
  return {entry,retired:end-entry,trips,repeats,timings};
}

// Consecutive short slices often prevent a whole-trip guard from
// succeeding. Restore the same entry for each budget instead. Include
// the shortest and longest complete call cycle in this recording.
function checkLoopBudgets(part, reference, variants, loop) {
  let shortest,longest;
  for (const trip of loopTrips(part,loop)) {
    if (!shortest || trip.length<shortest.length) shortest=trip;
    if (!longest || trip.length>longest.length) longest=trip;
  }
  if (!shortest) return 0;
  const spans=shortest.length===longest.length ? [shortest] : [shortest,longest];
  let checked=0;
  for (const {entry,length} of spans) {
    const next=reference.cursor();
    const writes=[...part.inputs.keys()].filter(at=>at>entry && at<entry+length);
    let snapshot;
    if (entry>0) {
      for (const at of part.inputs.keys()) if (at<entry) next(at);
      const {frame,pages}=next(entry);
      snapshot={before:frame.slice(0,LOCK),pages:pages.map(page=>({initial:Buffer.from(page)}))};
    }
    for (let end=entry+1; end<=entry+length; ++end) {
      const expected=next(end);
      for (const {name,instance} of variants) {
        const advance=instance.cursor(snapshot,entry);
        for (const at of writes) if (at<end) advance(at);
        sameState(advance(end),expected,name+" at loop entry "+entry+" budget "+(end-entry));
      }
      ++checked;
    }
  }
  return checked;
}

// Exercise small budgets and both sides of a sample of recorded
// transfers. Never run a slice across a recorded external write.
function checkRestarts(module, part, wide, desc, memory, observed, ids) {
  const size = part.pcs.length;
  const stops = new Set([...part.inputs.keys(),size]);
  for (const n of [1,2,3,7,8,15,16,31,32,63,64,65,127,128,129]) {
    if (n < size) {
      stops.add(n);
      stops.add(size-n);
    }
  }
  const prepared = ids.find(id=>id.prepare);
  const loop = prepared?.paths?.get(part) ?? prepared;
  if (loop) {
    const entry = part.pcs.indexOf(loop.head);
    const back = part.pcs.indexOf(loop.head,entry+1);
    for (const at of [entry,back]) {
      if (at<0) continue;
      for (const delta of [-1,0,1]) if (at+delta>0 && at+delta<size) stops.add(at+delta);
    }
  }
  const stride = Math.max(1,Math.ceil(desc.events.length/16));
  for (let i=0; i<desc.events.length; i+=stride) {
    const [at] = desc.events[i];
    if (at) stops.add(at);
    stops.add(at+1);
  }
  // A cut can land inside an immutable basic block. Add those roots
  // only to this AOT run. The measured code keeps its original layout.
  const layout = describePart(part,wide,stops);
  const reference = bind(module,part,wide,-1,desc,false,memory);
  const next = reference.cursor();
  const variants = [];
  const tiers = ids.map(tier=>{
    const instance = bind(module,part,wide,tier,layout,false,memory,observed);
    instance.pass();
    instance.pass();
    if (tier.prepare) variants.push({name:tier.name,instance});
    return instance.cursor();
  });
  for (const end of Array.from(stops).sort((a,b)=>a-b)) {
    const expected = next(end);
    for (const [tier,advance] of tiers.entries()) {
      const label = (ids[tier].name ?? "Tier "+tier)+" at checkpoint "+end;
      sameState(advance(end),expected,label);
    }
  }
  return {checkpoints:stops.size,
    ...(loop && {loopBudgets:checkLoopBudgets(part,reference,variants,loop)})};
}

// Feed both generators the very same immutable windows, labels and
// branch votes. A matching head alone is insufficient. The private
// section also fixes block lengths, edge polarity and closed exits.
function compareEntry(module,other,results,options) {
  function shape(result) {
    const sections=WebAssembly.Module.customSections(result.module,"pulmu:path");
    check(sections.length===1,"Missing private path descriptor");
    return Buffer.from(sections[0]);
  }
  function describe({metrics:m,wasmBytes,compileMs}) {
    return {wasmBytes,compileMs,emitMs:m.emitMs,browserMs:m.browserMs,locals:m.wasmLocals,
      inputs:m.frameInputs,outputs:m.frameOutputs,flagRecipes:m.flagRecipes,recoveryOps:m.recoveryOps,
      regionExpressions:m.regionExpressions??0,regionDeadNodes:m.regionDeadNodes??0,regionBranches:m.regionBranches??0,
      deadStores:m.deadStores??0};
  }
  return part=>{
    const original=createPulmuOptimizer(module),candidate=createPulmuOptimizer(other,options);
    // Warm both worker caches with identical Tier 1 requests. Only
    // the original baselines are installed or used to collect votes.
    return request=>{
      const job=request.tier==="tier2"?{...request,measure:true}:request;
      const a=original(job), b=candidate(job);
      if (job.tier!=="tier2" || !a.module) return a;
      check(b.module && b.starts.length===1 && a.starts.length===1 &&
        a.starts[0]===b.starts[0] && shape(a).equals(shape(b)),
        "Tier 2 comparison changed the selected path");
      results.set(part,{changed:!Buffer.from(a.wasm).equals(b.wasm),
        original:describe(a),candidate:describe(b)});
      return {...a,candidate:b};
    };
  };
}

export function replay(module, sample, {
  rounds=9, edges=true, transfers=false, memory="checked", observed=false, checkpoints=false, promoteAfter, callLoop, earlier, hotPath=false, loopRepeats=0, compareTier2, foldRegion=false, pruneStores=false,
}={}) {
  check(Number.isSafeInteger(rounds) && rounds >= 0 && rounds <= 10000,"Invalid timing rounds");
  check(["checked","shared","exclusive"].includes(memory),"Invalid replay memory policy");
  check(Number.isSafeInteger(loopRepeats) && loopRepeats>=0 && loopRepeats<=10000 &&
    (!loopRepeats || ((callLoop || hotPath) && rounds)),"Loop repeats need a prepared call loop or path and timing rounds");
  check(!hotPath || (!callLoop && promoteAfter===undefined),"Choose one private path or worker policy");
  check(!(foldRegion || pruneStores) || compareTier2,"Region comparison requires a candidate");
  check(!compareTier2 || hotPath || callLoop,"Compiler comparison requires a private path");
  const results=new Map();
  const compare=compareTier2 && compareEntry(module,compareTier2,results,{foldRegion,pruneStores});
  const ids = [0,1,2,3];
  if (promoteAfter !== undefined) {
    check(Number.isSafeInteger(promoteAfter) && promoteAfter > 0 && promoteAfter <= 0x7fffffff,
      "Invalid promotion threshold");
    ids.push({name:"worker",promote:false,after:promoteAfter},{name:"promote",promote:true,after:promoteAfter});
  }
  const {wide,parts} = decodeRecording(sample);
  const descriptions = parts.map(p=>describePart(p,wide));
  if (earlier) check(callLoop && earlier.length===2 &&
    earlier.every((g,i)=>g[0]===callLoop[i][0]),"Early replay needs the same two entries");
  if (callLoop) {
    check(promoteAfter===undefined,"Choose a prepared loop or adaptive worker promotion");
    if (wide || !parts.every(p=>callLoop.every(group=>p.pcs.includes(group[0])))) return null;
    const candidates=earlier && new Map();
    if (earlier) for (const [i,part] of parts.entries()) {
      const body=trainPath(module,part,wide,descriptions[i],memory,earlier);
      if (!body) return null;
      candidates.set(part,body);
    }
    ids.push(...loopVariants(module,callLoop,candidates,compare));
    observed=true;
  }
  const paths=new Map();
  if(hotPath) {
    observed=true;
    for (const [i,part] of parts.entries()) {
      if(![...part.map.values()].some(m=>m.immutable)) return null;
      const path=trainPath(module,part,wide,descriptions[i],memory,undefined,compare);
      if(!path) return null;
      paths.set(part,path);
    }
    const names=compare?["region","path","candidate"]:["region","path"];
    ids.push(...names.map((name,i)=>({
      name,paths,prepare:part=>paths.get(part).plans[i],
    })));
  }
  const result = {image:sample.image, rva:sample.rva, stage:sample.stage, wide, memory, observed,
    response:boundary(parts), parts:[], retired:0, timings:[]};
  if (promoteAfter !== undefined) result.promoteAfter = promoteAfter;
  if (sample.retiredBefore !== undefined) result.retiredBefore = sample.retiredBefore;
  for (const [i,part] of parts.entries()) {
    const desc = descriptions[i];
    const row = {retired:part.retired, stop:part.stop, distinct:desc.distinct,
      immutable:Array.from(part.map.values()).filter(m=>m.immutable).length,
      cached:Array.from(part.map.values()).filter(m=>m.cache).length,
      direct:Array.from(part.map.values()).filter(m=>m.cache===7).length,
      pages:part.pages.length, mappings:part.map.size, changedBytes:desc.changedBytes,
      counts:desc.counts, transfers:desc.events.length, externalWrites:part.inputs.size, tiers:[]};
    if (transfers) row.edges = desc.events;
    if (hotPath) row.path=paths.get(part).selected;
    // The independent CPU must reach every PC, including the final fault.
    const reference=bind(module,part,wide,-1,desc,false);
    reference.path(true);
    for (const tier of ids) {
      const cpu = bind(module,part,wide,tier,desc,true,memory,observed);
      cpu.pass();
      const stats = cpu.metrics();
      if (typeof tier !== "number" && !tier.prepare) {
        for (let pass=1; pass<4; ++pass) cpu.pass();
        stats.afterFour = cpu.metrics();
      }
      if (edges) cpu.path(false);
      // Wasm tracing suppresses some lease optimizations. Count page
      // services on a different, untraced CPU, outside timed instances.
      const normal = bind(module,part,wide,tier,desc,false,memory,observed,true);
      const first = normal.traffic();
      normal.pass();
      normal.pass();
      const warm = normal.traffic();
      const list = typeof tier === "number" ? row.tiers :
        tier.prepare ? (row.regions ??= []) : (row.workers ??= []);
      list.push({...stats,...first,warm});
    }
    if (compare) row.comparison=results.get(part);
    if (checkpoints) Object.assign(row,checkRestarts(module,part,wide,desc,memory,observed,ids));
    if (loopRepeats) {
      // With two generators rotate just the matched pair. The
      // original Tier 1 control still runs all correctness checks.
      const prepared=ids.filter(id=>id.prepare);
      const variants=(compare?[prepared[1],prepared.at(-1)]:prepared).map(id=>({
        id:paths.get(part) ? {...id,head:paths.get(part).head,site:paths.get(part).site} : id,
        // Repeated samples can reach the normal Tier 1 join threshold
        // and replace the control halfway through a timing run. Both
        // plans already have their entries. Keep the dynamic policy
        // for the full replay and any required guard repair.
        cpu:bind(module,part,wide,id,desc,false,memory,false),
      }));
      row.loopWindow=timeLoop(part,reference,variants,rounds,loopRepeats);
    }
    result.parts.push(row);
    result.retired += part.retired;
  }
  if (!rounds) return result;
  // Give the timed run its own clean instances. Keep state restoration
  // and validation outside the clock. Report any work triggered by
  // a late promotion or repair during the samples.
  const runners = [];
  for (const tier of ids) {
    const start = performance.now();
    const engines = parts.map((part,i)=>bind(module,part,wide,tier,descriptions[i],false,memory,observed));
    const setupMs = performance.now()-start;
    const run = () => engines.reduce((sum,cpu)=>sum+cpu.pass(),0);
    const coldMs = run();
    run();
    run();
    const work = () => engines.reduce((sum,cpu)=>sum+cpu.work(),0);
    runners.push({tier:tier.name ?? tier,setupMs,coldMs,run,samples:[],work,initial:work()});
  }
  for (const group of [runners.slice(0,4),runners.slice(4)]) {
    if (!group.length) continue;
    for (let i=0; i<rounds; ++i) {
      for (let j=0; j<group.length; ++j) {
        const runner = group[(j+i)%group.length];
        runner.samples.push(runner.run());
      }
    }
  }
  for (const {tier,setupMs,coldMs,samples,work,initial} of runners) {
    const ms = median(samples);
    const timings = typeof tier === "number" ? result.timings :
      (callLoop || hotPath) ? (result.regionTimings ??= []) : (result.workerTimings ??= []);
    const jobs = typeof tier === "number" ? {} : {jobsDuringTiming:work()-initial};
    timings.push({tier, ...jobs, setupMs, coldMs, ms, madMs:median(samples.map(x=>Math.abs(x-ms))),
      ns:result.retired ? ms*1e6/result.retired : null, samples});
  }
  return result;
}
