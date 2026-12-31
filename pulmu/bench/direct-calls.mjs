// SPDX-License-Identifier: MIT
// Drive the same complete caller, return and result consumer with
// prepared links. Keep timing independent of counters and exit cuts.
import {createHash} from "node:crypto";
import {PC,STOP,FAULT,LOCK} from "../runtime/js/flat.mjs";
import {VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {adaptivePulmuCall,inlinePulmuCall,pulmuInlineHeat,pulmuCallChoice,pulmuCallPolicies,pulmuPassRequest,validPulmuCallResult} from "../tier2/specialize/function-options.mjs";
import {cycleBinder,directMemory,checkedCuts,compareCycles,snapshots} from "./cycle.mjs";
import {decodeRecording,describePart,fetchWindow} from "./interval.mjs";
import {bind,sameState} from "./replay.mjs";
import {summary} from "./gap.mjs";

const page=pc=>pc&-4096n;
const hex=n=>n.toString(16);
const sha=bytes=>createHash("sha256").update(bytes).digest("hex");
function check(ok,reason) { if (!ok) throw Error(reason); }

function request(part,wide,maximum,pcs) {
  const origin=page(pcs[0]),pages=new Map();
  for(const pc of pcs) {
    const base=page(pc);
    if(pages.has(base))continue;
    const code=fetchWindow(part,base);
    check(code && part.map.get(base).immutable &&
      (code.length===4096 || part.map.get(base+4096n).immutable),"Expected immutable function code");
    pages.set(base,code);
  }
  return {tier:"tier2",longMode:wide,maximum,atomicEpoch:true,shared:VERSIONED_LOCKS,
    windows:[...pages].map(([base,bytes])=>({delta:base-origin,length:bytes.length})),
    entries:pcs.map(pc=>pc-origin),edges:[],bytes:Buffer.concat([...pages.values()]),measure:true};
}

// The original caller can have a loop trace spanning several pages.
// Its unrelated public entries always remain bound to the baseline.
function baselines(ctx,maximum,sites) {
  const {module,part,wide,plan}=ctx;
  const records=[];
  if(plan) {
    const source=plan.variants[0].prepare(part,maximum);
    for(const base of new Set(sites.map(page))) {
      source.observe(fetchWindow(part,base),wide,maximum,body=>{
        records.push({base,body,pcs:body.starts.map(pc=>base+BigInt(pc))});
      },VERSIONED_LOCKS,base);
    }
  } else {
    const compile=createPulmuOptimizer(module);
    for(const base of new Set(sites.map(page))) {
      const labels=sites.filter(pc=>page(pc)===base);
      const body=compile({tier:"tier1",longMode:wide,maximum,shared:VERSIONED_LOCKS,
        bytes:fetchWindow(part,base),entries:labels.map(pc=>Number(pc-base)),measure:true});
      check(body.module,"Missing Tier 1 caller at "+hex(base));
      records.push({base,body,pcs:body.starts.map(pc=>base+BigInt(pc))});
    }
  }
  return records;
}

function link(ctx,baseline,body,origin,trace) {
  const {module,part,wide,mode}=ctx;
  const data=directMemory(module,part,wide,mode,undefined,{trace,dispatch:true});
  const {frame,env,engine,epoch}=data;
  const active=new Set(),labels=[];
  let forwarded;
  const now=performance.now();
  function install({module},pcs,base,opt) {
    const {f,j,m,n,r,s}=new WebAssembly.Instance(module,{env}).exports;
    if(opt && m instanceof WebAssembly.Global && n instanceof WebAssembly.Global)
      forwarded=()=>({arguments:Number(m.value),results:Number(n.value),
        ...(r instanceof WebAssembly.Global && s instanceof WebAssembly.Global &&
          {callPages:Number(r.value),returnPages:Number(s.value)})});
    for(const pc of pcs) {
      if(active.has(pc) && !opt)continue;
      const entry=j??f;
      engine.linkPage(page(pc),epoch,entry,false,false);
      if(opt)engine.markRegion(page(pc),pc,entry,base,0,false);
      else engine.markJit(page(pc),pc,entry,0n,1,false,false,0);
      active.add(pc);
      labels.push([hex(pc),opt?2:1]);
    }
  }
  const chosen=body ? body.starts.map(delta=>BigInt.asUintN(wide?64:32,origin+delta)) : [];
  for(const b of baseline)install(b.body,b.pcs.filter(pc=>!chosen.includes(pc)),b.base,false);
  if(body)install(body,chosen,origin,true);
  const installMs=performance.now()-now;
  function metrics() {
    const read=(i,k)=>Number(engine.jitMetric(i,k));
    const entries=labels.map(([pc,tier],i)=>({pc,tier,calls:read(i,0),retired:read(i,1),
      misses:read(i,3),shortBudget:read(i,4)})).filter(e=>e.calls);
    const count=k=>entries.reduce((sum,e)=>sum+e[k],0);
    return {entries,calls:count("calls"),retired:count("retired"),
      misses:count("misses"),shortBudget:count("shortBudget")};
  }
  return {...data,scope:undefined,installMs,metrics,forwarded,
    run:budget=>engine.runChain(0n,budget,epoch,frame[PC])};
}

// Use exactly the compiled bodies that owned these public entries
// in the dispatch audit. The fixed driver replaces lookup only. It
// checks both target PCs, stop state and forward progress in Wasm.
// Exclude paths that did not execute this schedule on every window.
function prepareWindow(ctx,baseline,body,origin,metrics,pcs,name,other,chain) {
  const {module,part,wide,mode,windows}=ctx;
  const [leaf,caller,consumer,outer,back]=pcs;
  const entries=metrics.entries;
  if(!entries.length || entries.length>(chain?5:3) || entries.some(e=>e.calls!==windows.length))return;
  const owns=pc=>entries.find(e=>e.pc===hex(pc));
  const root=windows[0].before[PC];
  if(chain) {
    if(root!==outer || !owns(root) || !(entries.length&1) ||
      (entries.length>=3 && (!owns(caller) || !owns(back))) ||
      (entries.length===5 && (!owns(leaf) || !owns(consumer))))return;
  } else if(!owns(root) || (root!==caller && root!==leaf) ||
      (entries.length>1 && (root!==caller || !owns(consumer))) ||
      (entries.length===3 && !owns(leaf)))return;
  const data=directMemory(module,part,wide,mode);
  const bindings=new Map();
  function member(pc) {
    const {tier}=owns(pc);
    const source=tier===2?{body,base:origin}:baseline.find(b=>b.pcs.includes(pc));
    check(source?.body,"Missing prepared "+hex(pc));
    return {pc,module:source.body.module,base:source.base};
  }
  const first=member(root),order=[first];
  if(chain && entries.length>1) {
    const same=(a,b)=>a.module===b.module && a.base===b.base;
    const second=member(caller);
    if(!same(first,member(back)))return;
    first.outer=back;
    order.push(second);
    if(entries.length===5) {
      if(!same(second,member(consumer)))return;
      second.back=consumer;
      order.push(member(leaf));
    }
  } else {
    if(entries.length>1)order.push(member(consumer));
    if(entries.length===3) {
      first.back=consumer;
      order.push(member(leaf));
    }
    if(entries.length>1 && (first.module!==order[1].module || first.base!==order[1].base))return;
  }
  const bind=cycleBinder(data,{bindings:order,leafPath:true});
  const start=performance.now();
  const instance=({module})=>{
    if(!bindings.has(module)) {
      const api=new WebAssembly.Instance(module,{env:data.env}).exports;
      bindings.set(module,{f:api.j??api.f});
    }
    return bindings.get(module);
  };
  const {f}=bind(instance),installMs=performance.now()-start;
  let alternate;
  if(other && order.length>1) {
    // The fixed driver validates its caller and continuation PCs.
    // Alternate those drivers, keeping the compiled instance, entry
    // guards and memory identical. Do not time this second schedule.
    const [pc,back]=other;
    const paired=[{...first,pc,...(order.length===3 && {back})},
      {...order[1],pc:back},...order.slice(2)];
    const check=cycleBinder(data,{bindings:paired,leafPath:true})(instance);
    alternate=budget=>check.f(0n,first.base,data.epoch,0n,budget);
  }
  return {...data,name:name+"Prepared",installMs,alternate,
    run:budget=>f(0n,first.base,data.epoch,0n,budget)};
}

// A cut can end inside a prepaid block, or resume at an unbound
// interior label. Check the exact committed prefix before continuing
// through the generated Tier 0. This path is never used for timing.
function resumable(row,reference,slow) {
  let exits=0,steps=0;
  const {frame,pages}=row;
  function cursor(snapshot,entry) {
    row.reset(snapshot);
    let pos=entry;
    const state=()=>({frame,pages,retired:BigInt(pos)});
    return end=>{
      const budget=BigInt(end-pos);
      const n=row.run(budget);
      check(n>=0n && n<=budget,"Invalid chain budget");
      pos+=Number(n);
      if(pos<end) {
        const stop=frame[STOP];
        check([0n,1n,24n,26n,27n].includes(stop),"Unexpected precise exit "+stop);
        if(stop===26n || stop===27n)frame[FAULT]=0n;
        frame[STOP]=0n;
        const advance=reference.cursor(snapshot,entry);
        const expected=advance(pos);
        sameState(state(),expected,row.name+" prefix "+pos);
        const next={before:frame.slice(0,LOCK),pages:pages.map(initial=>({initial}))};
        const result=slow.cursor(next,pos)(end);
        frame.set(result.frame.subarray(0,LOCK));
        for(const [i,page] of pages.entries())page.set(result.pages[i]);
        ++exits;
        steps+=end-pos;
        pos=end;
      }
      return state();
    };
  }
  return {cursor,counts:()=>({exits,steps})};
}

// Recover completed block frequencies from
// the original instruction sequence. This is a layout hint only.
// Do not use the timed windows to omit arms or prove memory facts.
function recordedLeafVotes(part,desc,target) {
  const origin=page(target),votes=new Map(),heads=desc.roots.get(origin);
  let start=0;
  for(const [last] of desc.events) {
    const pc=part.pcs[start];
    if(last<part.retired && page(pc)===origin && page(part.pcs[last])===origin) {
      for(let i=start;i<=last;i++) {
        if(i!==start && !heads?.has(part.pcs[i]))continue;
        const offset=Number(part.pcs[i]-origin);
        const row=votes.get(offset)??{visits:0,size:0};
        row.size=Math.min(255,last-i+1);
        ++row.visits;
        votes.set(offset,row);
      }
    }
    start=last+1;
  }
  return votes;
}

export function prepareCalls(ctx,{target,callers,prefix=[],shared,extra=[],abi,chain,indirect=false,alternate,prepared=false,modes=["dispatch","call","return","values"],cuts=false,save}={}) {
  const {module,part,wide,mode,desc,windows}=ctx;
  const origin=page(target);
  const reference=bind(module,part,wide,-1,desc,false,mode);
  const {maximum}=reference;
  const compile=createPulmuOptimizer(module);
  const job=request(part,wide,maximum,[target,...callers,...prefix]);
  if(indirect) {
    check(!chain && !shared && !prefix.length && callers.length===1,"Expected one indirect call");
    job.indirectCall=true;
  }
  if(chain)job.callChain=true;
  if (prefix.length) {
    check(callers.length===1,"A prefix has exactly one dispatch root");
    job.callPrefix=true;
  }
  const controls=ctx.plan ? [] : [["tier1",undefined]];
  if(!wide) {
    const passPlan=pulmuPassRequest({longMode:false,independent:true,visits:4096});
    const entry=compile({...request(part,wide,maximum,[target]),passPlan});
    if(entry.module)controls.push(["current",entry]);
  }
  const variants=abi===undefined?[]:abi.split(",");
  // A, B and C already have independent versions. Their shared
  // counterparts isolate body reuse from a change of calling convention.
  const control=name=>shared && modes.includes(name) &&
    (name==="dispatch" || name==="call" || name==="return");
  check(variants.every(name=>control(name) || pulmuCallPolicies.indexOf(name)>=4) &&
    new Set(variants).size===variants.length,"Unknown or duplicate private ABI");
  const profile=variants.some(inlinePulmuCall) ?
    pulmuInlineHeat(recordedLeafVotes(part,desc,target),Number(target-origin)) : undefined;
  const withProfile=directCalls=>inlinePulmuCall(directCalls) && profile && {inlineHeat:profile};
  const groups=[...modes,...variants.filter(name=>!control(name))].map(directCalls=>{
    const request={...job,directCalls,...withProfile(directCalls)};
    return [directCalls,compile(request),request];
  });
  for(const [name,body] of groups)
    check(body.module && body.starts.length===1+2*callers.length &&
      (!indirect || validPulmuCallResult({...job,directCalls:name},body.module,body.starts)),
      "Unproved group "+name);
  const entries=groups[0][1].starts;
  check(groups.every(([,body])=>body.starts.every((pc,i)=>pc===entries[i])),"Different call sites");
  const pcs=entries.map(delta=>BigInt.asUintN(wide?64:32,origin+delta));
  if(alternate!==undefined) {
    // Preserve the alternate's independent Tier 1 binding for both
    // measurements. Only the second guarded comparison can bypass it.
    const spec={...job,entries:[...job.entries,alternate-origin],directCalls:"return",indirectCall:"pair"};
    const body=compile(spec);
    check(body.module && validPulmuCallResult(spec,body.module,body.starts) &&
      body.starts.every((pc,i)=>pc===entries[i]),"Unproved second target");
    groups.push(["pair",body,spec]);
    extra=[...extra,alternate];
  }
  const baseline=baselines(ctx,maximum,[...new Set([...pcs,...prefix,...extra])]);
  if(chain) {
    // Leave the outer pair on Tier 1 to separate the second edge's
    // contribution from the already available inner live call.
    for(const [,body,spec] of groups)
      check(validPulmuCallResult(spec,body.module,body.starts),"Invalid chain receipt");
    const inner={...request(part,wide,maximum,[target,callers[0]]),directCalls:"live"};
    const body=compile(inner);
    check(body.module && body.starts.length===3 && body.starts.every((pc,i)=>pc===entries[i]),
      "Different inner call");
    controls.push(["innerLive",body,inner]);
  }
  let sharedPcs;
  if(shared)for(const directCalls of ["values",...variants]) {
    // Identical code in either launch order. A site owns its decoded
    // continuation even when several of its public labels are aliases.
    const requestShared={...request(part,wide,maximum,[target,...shared.labels]),
      directCalls,...withProfile(directCalls),...(shared.aliases && {callPrefix:true,callRoots:3})};
    const body=compile(requestShared);
    check(body.module && validPulmuCallResult(requestShared,body.module,body.starts),"Unproved shared call roots");
    sharedPcs=body.starts.map(delta=>BigInt.asUintN(wide?64:32,origin+delta));
    check(sharedPcs.length===shared.expected.length && sharedPcs.every((pc,i)=>pc===shared.expected[i]),
      "Different shared call or decoded continuation");
    const suffix=directCalls==="values"?"":directCalls[0].toUpperCase()+directCalls.slice(1);
    groups.push(["shared"+suffix,body,requestShared]);
  }
  const items=[...controls,...groups];
  const rows=[],results=[],checks=[],ready=[];
  const slow=cuts && bind(module,part,wide,0,desc,false,mode);
  const retired=windows.reduce((n,w)=>n+Number(w.budget),0);
  for(const [name,body,request] of items) {
    const key="group"+name[0].toUpperCase()+name.slice(1);
    const measured=link(ctx,baseline,body,origin,false);
    // Only the differential run compiles counters. Keep the measured
    // body and the cuts on the exact same uninstrumented module.
    let counters;
    if(cuts && request && pulmuCallPolicies.indexOf(request.directCalls)>=pulmuCallPolicies.indexOf("stack")) {
      const counted={...request,countPasses:true};
      const observed=compile(counted);
      check(observed.module && validPulmuCallResult(counted,observed.module,observed.starts) &&
        observed.starts.every((pc,i)=>pc===body.starts[i]),"Different audit entries");
      // The dispatcher deliberately suppresses leaseTags when tracing.
      // Execute the counted code separately with the real lease policy.
      counters=link(ctx,baseline,observed,origin,false);
    }
    const audit=link(ctx,baseline,body,origin,true);
    measured.name=audit.name=key;
    for(const window of windows) {
      audit.reset(window);
      const n=audit.run(window.budget);
      check(n===window.budget,key+" @"+window.entry+" stopped after "+n+"/"+window.budget+
        " at "+hex(audit.frame[PC])+" reason "+audit.frame[STOP]);
      sameState({retired:n,frame:audit.frame,pages:audit.pages},window.expected,key+" @"+window.entry);
      if(counters?.forwarded) {
        counters.reset(window);
        const retired=counters.run(window.budget);
        sameState({retired,frame:counters.frame,pages:counters.pages},window.expected,key+" counters @"+window.entry);
      }
    }
    const metrics=audit.metrics();
    if(counters?.forwarded)metrics.stackHits=counters.forwarded();
    check(metrics.retired===retired && !metrics.misses && !metrics.shortBudget,"Unexpected dispatch "+key);
    rows.push(measured);
    const compiled=body?[body]:baseline.map(b=>b.body);
    const sum=read=>compiled.reduce((total,b)=>total+read(b),0);
    const report={name:key,hash:sha(Buffer.concat(compiled.map(b=>b.wasm))),
      bytes:sum(b=>b.wasmBytes),compileMs:sum(b=>b.compileMs),
      emitMs:sum(b=>b.metrics.emitMs),wasmMs:sum(b=>b.metrics.browserMs),
      installMs:measured.installMs,metrics};
    if((abi || chain) && body) {
      const [contract]=WebAssembly.Module.customSections(body.module,"pulmu:abi");
      if(contract)report.contract=[...new Uint8Array(contract)];
      if(adaptivePulmuCall(request?.directCalls)) {
        report.choice=pulmuCallChoice(body.module);
        report.flagRecipes=body.metrics.flagRecipes??0;
        report.recoveryOps=body.metrics.recoveryOps??0;
        report.flagHelpers=body.metrics.flagHelpers??0;
        report.wordOps=body.metrics.wordOps??0;
        report.wordLocals=body.metrics.wordLocals??0;
        report.realLoads=body.metrics.realLoads??0;
        report.realOps=body.metrics.realOps??0;
        report.realBits=body.metrics.realBits??0;
        report.realStores=body.metrics.realStores??0;
        if(report.choice?.inline) {
          report.foldedWords=body.metrics.foldedWords;
          report.inlineWordOps=body.metrics.inlineWordOps;
          report.stackUses=body.metrics.stackUses;
          report.savedLoads=body.metrics.savedLoads;
          report.reusedNodes=body.metrics.regionExpressions;
          report.deadNodes=body.metrics.regionDeadNodes;
          report.foldedEdges=body.metrics.regionBranches;
        }
      }
    }
    if(prepared) {
      const row=prepareWindow(ctx,baseline,body,origin,metrics,pcs,key,
        cuts && name.startsWith("shared") && shared?.other,chain);
      if(row)ready.push(row);
    }
    results.push(report);
    // The timed module itself must survive every forced exit, including
    // private mappings that the detailed dispatch trace cannot exercise.
    if(cuts)checks.push({name:key,cpu:resumable(measured,reference,slow)});
    if(body)save?.(key,body.wasm);
  }
  if(cuts){
    const count=checkedCuts(bind(module,part,wide,-1,desc,false,mode),checks,windows);
    for(const [i,check] of checks.entries())results[i].cuts={count,...check.cpu.counts()};
  }
  return {rows:[...rows,...ready],results,pcs:pcs.map(hex),sharedPcs};
}

export function callGaps(timings,results,reference) {
  const times=name=>timings.find(t=>t.mode===name)?.ns;
  return results.map((r,i)=>{
    const ns=times(r.name),direct=times(reference),prior=times(r.pairedWith??results[i-1]?.name);
    const oldBody=r.pairedWith && times(r.pairedWith+"Prepared");
    const prepared=times(r.name+"Prepared");
    return {...r,...(ns?.length && {ns:summary(ns),
      ...(prepared && {prepared:{ns:summary(prepared),
        dispatch:summary(ns.map((n,k)=>n-prepared[k])),
        ...(oldBody && {change:summary(prepared.map((n,k)=>n-oldBody[k])),
          faster:prepared.filter((n,k)=>n<oldBody[k]).length,
          dispatchChange:summary(ns.map((n,k)=>n-prepared[k]-prior[k]+oldBody[k]))}),
        ...(direct && {ratio:summary(prepared.map((n,k)=>n/direct[k])),
          gap:summary(prepared.map((n,k)=>n-direct[k]))})}}),
      ...(direct && {ratio:summary(ns.map((n,k)=>n/direct[k])),gap:summary(ns.map((n,k)=>n-direct[k]))}),
      ...(prior && {change:summary(ns.map((n,k)=>n-prior[k])),faster:ns.filter((n,k)=>n<prior[k]).length})})};
  });
}

// A recorded CALL and its matching RET must both be present. The
// consumer length is supplied separately so an adjacent unrelated
// call cannot be counted as part of this callee.
// Complete recorded calls are also the unit of comparison for a
// baseline that already contains all the observed callee blocks.
export function callIntervals(part,events,caller,via,target,consumer,tail,kind="call",alternate) {
  const ranges=[],extended=via!==undefined;
  let entry=-1,inside=false,armed=false,leaf;
  for(let i=0;i<part.retired;++i) {
    const pc=part.pcs[i],type=events.get(i);
    if(pc===caller) { entry=i;inside=false;armed=!extended; }
    if(entry<0)continue;
    if(!armed) {
      if(page(pc)!==page(caller)) { entry=-1;continue; }
      if(pc!==via)continue;
      armed=true;
    }
    if(type==="call" || type==="indirectCall") {
      if(inside || type!==kind || (part.pcs[i+1]!==target &&
          (alternate===undefined || part.pcs[i+1]!==alternate)))entry=-1;
      else {inside=true;leaf=i+1;}
    } else if(type==="return" && inside) {
      const end=i+1+tail;
      if(part.pcs[i+1]===consumer && end<=part.retired &&
          ![...part.inputs.keys()].some(at=>entry<at && at<=end))
        ranges.push({entry,end,lengths:[end-entry],leaf});
      entry=-1;
    }
  }
  check(ranges.length,"No complete recorded call and continuation");
  check(ranges.every((range,i)=>!i || range.entry>=ranges[i-1].end),"Overlapping call intervals");
  const labels=new Set();
  if(extended) {
    labels.add(via);
    for(const range of ranges)for(let i=range.entry;i<range.end && part.pcs[i]!==via;++i)
      if(events.has(i))labels.add(part.pcs[i+1]);
    labels.delete(caller);
    labels.delete(consumer);
  }
  return {ranges,prefix:[...labels]};
}

// Require both real CALLs and their matching RETs. A trace may
// start in the middle of an invocation, or contain an alternative
// caller to the same transform. Never pair unrelated observations.
function chainIntervals(part,events,outer,middle,leaf,back,returnPC,tail) {
  const inner=callIntervals(part,events,middle,undefined,leaf,back,1);
  const ranges=[];
  for(const {entry:first,end} of inner.ranges) {
    if(!first || events.get(first-1)!=="call")continue;
    let entry=first-1;
    while(entry>0 && first-entry<64 && part.pcs[entry]!==outer && !events.has(entry-1))entry--;
    if(part.pcs[entry]!==outer)continue;
    let last=end-1;
    while(last<part.retired && last-end<63 && !events.has(last))last++;
    const finish=last+1+tail;
    if(events.get(last)!=="return" || part.pcs[last+1]!==returnPC || finish>part.retired ||
        [...part.inputs.keys()].some(at=>entry<at && at<=finish))continue;
    ranges.push({entry,end:finish,lengths:[finish-entry]});
  }
  check(ranges.length && ranges.every((r,i)=>!i || r.entry>=ranges[i-1].end),
    "Expected complete disjoint nested calls");
  return {ranges,prefix:[]};
}

// Keep the instance, dispatcher and links alive as the public PC changes.
// The saved snapshots can overlap, so this is a state check only. Never
// mix either its executions or their setup into the measured workload.
function alternateRoots(cpu,first,second) {
  let runs=0,switches=0,last;
  for(let i=0;i<Math.max(first.length,second.length);++i) {
    for(const windows of [first,second]) {
      const w=windows[i];
      if(!w)continue;
      cpu.reset(w);
      const retired=windows===second && cpu.alternate?cpu.alternate(w.budget):cpu.run(w.budget);
      sameState({retired,frame:cpu.frame,pages:cpu.pages},w.expected,"alternate root @"+w.entry);
      if(last && last!==windows)++switches;
      last=windows;
      ++runs;
    }
  }
  return {runs,switches};
}

export function benchCalls(module,sample,{caller,target,consumer,via,shareWith,shareReturn,tail=2,mode="shared",rounds=0,warmup=0,repeats=1,compare,...options}) {
  check(!compare || !options.inspect,"Inspect one call build at a time");
  const {parts,wide}=decodeRecording(sample);
  check(parts.length===1 && Number.isSafeInteger(tail) && tail>0 && tail<=64,"Invalid call interval");
  const [part]=parts,desc=describePart(part,wide);
  const extended=via!==undefined;
  if(extended)check(page(via)===page(caller) && via!==caller && page(target)!==page(caller),
    "The interior caller belongs to the original dispatch page");
  const events=new Map(desc.events);
  const {chain,indirect,alternate}=options;
  if(alternate!==undefined && options.prepared)
    throw Error("Mixed targets need the real dispatcher on misses");
  if(alternate!==undefined)check(indirect && alternate!==target && page(alternate)===page(target) &&
    page(caller)!==page(target) && !options.leafOnly,"Expected two distinct targets on one other page");
  if(indirect)check(!extended && !chain && shareWith===undefined && shareReturn===undefined,
    "A predicted call needs a single sending block");
  if(chain)check(!extended && shareWith===undefined && shareReturn===undefined &&
    !options.leafOnly && options.abi===undefined && chain.middle===caller &&
    new Set([caller,target,consumer,chain.outer,chain.returnPC]).size===5,
    "A chain requires five distinct entries and a fixed two-level comparison");
  const intervals=chain?chainIntervals(part,events,chain.outer,caller,target,consumer,chain.returnPC,tail)
    :callIntervals(part,events,caller,via,target,consumer,tail,indirect?"indirectCall":"call",alternate);
  const {prefix}=intervals;
  const select=ranges=>options.leafOnly?ranges.map(({leaf,end})=>({
    entry:leaf,end:end-tail,lengths:[end-tail-leaf],
  })):ranges;
  const ranges=select(intervals.ranges);
  const reference=bind(module,part,wide,-1,desc,false,mode);
  const windows=snapshots(reference,part,ranges,true);
  // Only the second root's labels participate in timing.
  let shared,otherWindows;
  if (shareWith!==undefined) {
    if (extended) {
      check(shareReturn===undefined && shareWith!==caller && shareWith!==via && shareWith!==consumer &&
        page(shareWith)===page(caller),"Expected another dispatch root on the caller page");
    } else {
      check(shareReturn!==undefined && new Set([caller,consumer,shareWith,shareReturn,target]).size===5,
        "Expected two distinct callers and return sites");
    }
    const other=callIntervals(part,events,shareWith,via,target,shareReturn??consumer,tail);
    if(options.cuts)otherWindows=snapshots(reference,part,select(other.ranges),true);
    const [a,b]=caller<shareWith?[caller,shareWith]:[shareWith,caller];
    if (extended) {
      const boundaries=new Set([...prefix,...other.prefix]);
      for (const pc of [a,b,via])boundaries.delete(pc);
      shared={aliases:true,labels:[a,via,b,...[...boundaries].sort((x,y)=>Number(x-y))],
        expected:[target,a,consumer,via,b]};
    } else {
      const [backA,backB]=a===caller?[consumer,shareReturn]:[shareReturn,consumer];
      shared={labels:[a,b],expected:[target,a,backA,b,backB],binding:Number(b===caller)};
    }
    shared.other=[shareWith,shareReturn??consumer];
  } else check(shareReturn===undefined,"Missing other caller");
  const context={part,wide,mode,desc,windows};
  const prepare=(compiler,save)=>prepareCalls({module:compiler,...context},{...options,save,target,prefix,shared,
    ...(chain?{callers:[caller,chain.outer],modes:["dispatch","return","live"]}:{callers:[caller]})});
  const groups=prepare(module,options.save);
  if(chain)check(groups.pcs[4]===hex(chain.returnPC),"Different outer continuation");
  check(groups.pcs[2]===hex(consumer),"Different decoded return site");
  let alternation;
  function verifyRoots(set) {
    if(!otherWindows)return;
    for(const row of set.rows.filter(r=>r.name.startsWith("groupShared"))) {
      const runs=alternateRoots(row,windows,otherWindows);
      if(alternation)check(runs.runs===alternation.runs && runs.switches===alternation.switches,"Different root switches");
      alternation=runs;
    }
  }
  verifyRoots(groups);
  if(compare) {
    // Both builds use the very same input snapshots and expected
    // results. Each one compiles, installs and audits its own links.
    const candidate=name=>"candidate"+name[0].toUpperCase()+name.slice(1);
    const other=prepare(compare,options.save && ((name,bytes)=>options.save(candidate(name),bytes)));
    check(other.pcs.join()===groups.pcs.join() && other.sharedPcs?.join()===groups.sharedPcs?.join() &&
      other.results.length===groups.results.length &&
      other.results.every((r,i)=>r.name===groups.results[i].name),"Different call groups");
    verifyRoots(other);
    for(const row of other.rows) {
      row.name=candidate(row.name);
      groups.rows.push(row);
    }
    for(const r of other.results)groups.results.push({...r,name:candidate(r.name),pairedWith:r.name});
  }
  const head=options.leafOnly?target:chain?.outer??caller;
  const control=options.control?.({module,part,wide,mode,windows,head,
    ...(options.leafOnly?{site:part.pcs[ranges[0].end-1],leafOnly:true}:{site:target,consumer,via,chain,alternate})});
  if (control) {
    check(control.length===1 && control[0].reference,"Expected one verified calculation");
    groups.rows.push(control[0]);
    options.save?.(control[0].name,control[0].image);
  }
  const direct=control?.[0];
  // Validate the entire comparison set. Narrow only the rotated
  // timing matrix, keeping the direct control and both entry costs.
  let measured=groups.rows;
  if(options.timed!==undefined) {
    const names=new Set(options.timed);
    check(rounds>0 && !options.cuts && !options.inspect && names.size>0 &&
      names.size===options.timed.length && [...names].every(name=>groups.results.some(r=>!r.pairedWith && r.name===name)),
      "Invalid timed call groups");
    for(const r of groups.results)if(r.pairedWith && names.has(r.pairedWith))names.add(r.name);
    measured=groups.rows.filter(row=>row===direct || names.has(row.name) ||
      row.name.endsWith("Prepared") && names.has(row.name.slice(0,-8)));
    check(measured.length===names.size*(options.prepared?2:1)+Number(!!direct),
      "Missing prepared call group");
  }
  const timing=compareCycles(measured,windows,{rounds,warmup,repeats});
  const inspection=options.inspect?.({module,part,wide,mode,windows,head,control:direct?.name,
    callGroup:{pcs:groups.pcs.map(pc=>BigInt("0x"+pc)),sharedPcs:groups.sharedPcs,
      sharedBinding:shared?.binding,origin:page(target)}});
  return {trips:timing.trips,pcs:groups.pcs,orders:timing.orders,inspection,
    ...(options.leafOnly && {leafOnly:true}),
    ...(indirect && {indirect:true}),
    ...(alternate!==undefined && {alternate:hex(alternate),
      alternateCalls:ranges.filter(r=>part.pcs[r.leaf]===alternate).length}),
    ...(chain && {chain:{outer:hex(chain.outer),returnPC:hex(chain.returnPC)}}),
    ...(extended && {prefix:prefix.map(hex)}),
    ...(shared && {sharedPcs:groups.sharedPcs.map(hex)}),
    ...(alternation && {alternation}),
    lengths:ranges.map(w=>w.end-w.entry),timings:timing.timings,
    ...(direct && {control:{name:direct.name,bytes:direct.bytes,hash:sha(direct.image)}}),
    results:callGaps(timing.timings,groups.results,direct?.name)};
}
