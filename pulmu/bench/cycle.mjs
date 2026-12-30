// SPDX-License-Identifier: MIT
// Compare complete recorded cycles or leaf invocations. Keep the
// reference, preparation, restoration and page comparisons off the clock.
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {pairedGaps,summary} from "./gap.mjs";
import {PC, STOP, LOCK, FRAME_BYTES} from "../runtime/js/flat.mjs";
import {Compiler, VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {bindEngine} from "../runtime/js/engine.mjs";
import {pathShape} from "../tier2/promotion/candidates.mjs";
import {pulmuCyclePasses} from "../tier2/specialize/function-options.mjs";
import {decodeRecording, describePart, fetchWindow} from "./interval.mjs";
import {bind, trainPath, loopTrips, sameState} from "./replay.mjs";
import {loopVariants,recordedPageLoop,pageTransfer,importLimit} from "./call-loop.mjs";
import {leafEvidence,leafRequest,leafUsage} from "./leaf.mjs";
import {memoryFor} from "./replay-memory.mjs";

export {summary};
const digest=bytes=>createHash("sha256").update(bytes).digest("hex");
const baseOf=pc=>pc&-4096n;
const now=()=>performance.now();
function check(ok,reason) {
  if (!ok) throw Error(reason);
}

// Include the complete callee, up to and including its own RET. Require
// a CALL to the entry. Other incoming edges can have different stacks.
// A nested call cancels the outer interval. Never time a prefix with the
// return address or stack effects missing from the final comparison.
function* leafTrips(part,events,head,returns) {
  const sites=new Set(returns);
  let entry=-1;
  for (const [i,type] of events) {
    if (i>=part.retired) break;
    if (type==="call" || type==="indirectCall") {
      entry=part.pcs[i+1]===head?i+1:-1;
    } else if (type==="return" || type==="system") {
      if (entry>=0 && type==="return" && sites.has(part.pcs[i]) && i-entry<512)
        yield {entry,length:i+1-entry};
      entry=-1;
    }
  }
}

export function cycleRanges(part,route,lengths,limit=128) {
  return selectedRanges(part,loopTrips(part,route),lengths,limit);
}

function selectedRanges(part,trips,lengths,limit) {
  check(Number.isSafeInteger(limit) && limit>0 && limit<=65536,"Invalid trip limit");
  const counts={},ranges=[];
  const inputs=[...part.inputs.keys()];
  let current;
  for (const {entry,length} of trips) {
    counts[length]=(counts[length]??0)+1;
    if ((lengths!==null && !lengths.includes(length)) || inputs.some(at=>entry<at && at<=entry+length)) continue;
    if (current?.end!==entry || current.lengths.length===limit) {
      current={entry,end:entry,lengths:[]};
      ranges.push(current);
    }
    current.end+=length;
    current.lengths.push(length);
  }
  return {counts,ranges};
}

export function checkedCuts(reference,variants,windows) {
  let budgets=0;
  for (const w of windows) {
    const advance=reference.cursor(w,w.entry);
    const final={...w.expected,retired:BigInt(w.end)};
    for (let at=w.entry+1;at<=w.end;at++) {
      const expected=advance(at);
      for (const {name,cpu} of variants) {
        const run=cpu.cursor(w,w.entry);
        sameState(run(at),expected,name+" exit cut "+at);
        if (at<w.end) sameState(run(w.end),final,name+" resumed "+at);
      }
      ++budgets;
    }
  }
  return budgets;
}

export function snapshots(reference,part,ranges,leaf) {
  reference.path(true);
  const cursor=reference.cursor();
  let pos=-1, state;
  function advance(end) {
    if (end===pos) return state;
    for (const at of part.inputs.keys()) if (at>pos && at<end) cursor(at);
    state=cursor(end);
    pos=end;
    return state;
  }
  return ranges.map(({entry,end,lengths})=>{
    const {frame,pages}=advance(entry);
    const before=frame.slice(0,LOCK);
    const source=pages.map(page=>({initial:Buffer.from(page)}));
    const result=advance(end), budget=BigInt(end-entry);
    const expected={frame:result.frame.slice(),pages:result.pages.map(page=>Buffer.from(page)),retired:budget};
    const next=leaf?(part.pcs[end]??part.after[PC]):before[PC];
    check(expected.frame[PC]===next && !expected.frame[STOP],"Incomplete cycle or call");
    return {entry,end,lengths,before,pages:source,expected,budget};
  });
}

// Prune nomination labels only. Neither transfer counts nor code
// windows depend on the selected input's actual comparison results.
function specialize(data,head,pcs) {
  const keep=data.entries.map(offset=>pcs.has(baseOf(head)+offset));
  if (keep.every(Boolean)) return data;
  check(keep[0] && keep[1],"Missing a public crossing on the fixed path");
  const entries=data.entries.filter((_,i)=>keep[i]);
  if (data.callLoop) {
    check(!data.weights && !data.edges.length,"Expected unweighted call loop");
    return {...data,entries};
  }
  // Observed private loops use the ordinal of each root in both
  // sections. Do not attach a dropped neighbour's votes to a RET.
  const {advice,weights,pairCount}=data;
  check(data.hotPath && advice?.length===keep.length && weights?.length===keep.length &&
    advice.every((word,i)=>(word&4095)===i) &&
    weights.every((word,i)=>(word&4095n)===BigInt(i)),"Unexpected private profile");
  const targets=new Set(entries),edges=[];
  for (let i=0;i<data.edges.length;i+=2)
    if (targets.has(data.edges[i]) && targets.has(data.edges[i+1])) edges.push(data.edges[i],data.edges[i+1]);
  const filter=(_,i)=>keep[i];
  return {...data,entries,edges,pairCount:pairCount?keep.slice(0,pairCount).filter(Boolean).length:0,
    advice:advice.filter(filter).map((v,i)=>(v&~4095)|i),
    weights:weights.filter(filter).map((v,i)=>(v&~4095n)|BigInt(i))};
}

// Compare the same vector calls starting at the caller's CALL block
// or at a callee with its arguments already on the stack. Drop only
// the completed prefix and end at the last actual return in both cases.
function startAtCall(part,ranges,head,site,atCallee) {
  return ranges.map(({entry,end,lengths})=>{
    const after=entry+lengths[0];
    let at=entry;
    while(at<after && part.pcs[at]!==head) at++;
    let call=at;
    if (!atCallee) while(call<after && part.pcs[call]!==site) call++;
    check(at>entry && (atCallee || call>at) && call<after && (part.pcs[end]??part.after[PC])===part.pcs[entry],
      "Missing caller prefix or return");
    return {entry:at,end,lengths:[after-at,...lengths.slice(1)]};
  });
}

function prepare(module,part,wide,desc,mode,maximum,groups,lengths,limit,fixedLengths,options,caller,nested) {
  const optimize=createPulmuOptimizer(module,options);
  const bodies=new WeakMap();
  let job,original;
  const compile=()=>request=>{
    // Nominations are held fixed. The live CPU decides whether to
    // request a job. Here only its static proof and code change.
    const passPlan=options.autoPasses && request.tier==="tier2" &&
      (request.callLoop || request.hotPath) ?
      {version:1,budget:wide?"path":"extended",reason:"recorded-transfer"} : undefined;
    const result=optimize({...request,measure:true,passPlan,countPasses:options.countPasses});
    if (result.module) bodies.set(result.module,result);
    if (request.tier==="tier2" && result.module) {
      job=request;
      original=result;
    }
    return result;
  };
  let plans,route;
  if (nested) {
    // Use the real hot-path selector and its Tier 1 observations.
    // Start at the outer callee or the continuation that actually
    // receives its result. Require both calls in either orientation.
    const seed=nested.atLatch ? {head:nested.latch,site:nested.head,handoff:true}
      : {head:nested.head,site:nested.inner};
    const trained=trainPath(module,part,wide,desc,mode,undefined,compile,seed);
    plans=trained?.plans;
    route={head:seed.head,site:nested.atLatch?nested.head:nested.latch};
  } else if (groups) {
    const ids=loopVariants(module,groups,undefined,compile);
    plans=ids.map(id=>id.prepare(part,maximum));
    route=ids[0];
  } else {
    route=trainPath(module,part,wide,desc,mode,undefined,compile,caller);
    plans=route?.plans;
  }
  check(plans && original,"No measured Tier 2 path");
  const {head,site}=route,base=baseOf(head);
  const origin=caller ? {head:caller.afterReturn,site:caller.atCallee?head:site} : route;
  const {ranges:full,counts}=cycleRanges(part,origin,lengths,limit);
  const ranges=caller ? startAtCall(part,full,head,site,caller.atCallee) : full;
  check(ranges.length,"No complete cycles for these lengths");
  // Hold the compiled graph constant while measuring one branch.
  // Count instructions only in the selected ranges. Additional paths
  // for the fixed compiler must themselves be complete recorded trips.
  const training=fixedLengths?cycleRanges(part,route,fixedLengths,limit).ranges:full;
  if (fixedLengths) {
    const observed=new Set(training.flatMap(r=>r.lengths));
    check(fixedLengths.every(n=>observed.has(n)) &&
      ranges.every(r=>r.lengths.every(n=>observed.has(n))),"Fixed profile does not cover the measured trips");
  }
  const visited=new Set();
  for (const {entry,end} of training) for (let i=entry;i<end;i++) visited.add(part.pcs[i]);
  const request=specialize(job,head,visited);
  // Keep the recorded-path control independent of the caller pass.
  const fixed=optimize({...request,measure:true,fpFunctions:false});
  check(fixed.module && fixed.starts.length===1 && fixed.starts[0]===head-base,"Lost specialized entry");
  const variants=[];
  for (const [name,pages] of [["tier1",plans[0]],["tier2",plans[1]],["fixed",plans[1]]]) {
    const channel={...pages,observe(bytes,wide,max,offer,shared,at) {
      return pages.observe(bytes,wide,max,body=>{
        if (name==="fixed" && body.module===original.module)
          body={...body,module:fixed.module,wasm:fixed.wasm,wasmBytes:fixed.wasmBytes};
        else if (!body.wasm) body={...body,wasm:bodies.get(body.module).wasm};
        offer(body);
      },shared,at);
    }};
    // Recover the actual binding for either entry from the prepared
    // page client. Baseline siblings keep their original module.
    const bindings=[];
    const entries=name==="tier1"?(nested?[head,site,nested.inner]:[head,site]):[head];
    for (const pc of entries) {
      const at=baseOf(pc);
      channel.observe(fetchWindow(part,at),wide,maximum,body=>{
        if (body.starts.includes(Number(pc-at))) {
          const afterReturn=caller && !caller.atCallee && name==="tier1" && pc===head ? caller.afterReturn : undefined;
          check(afterReturn===undefined || body.starts.includes(Number(afterReturn-at)),
            "Expected the continuation on the same baseline page");
          const back=nested && name==="tier1" && pc===nested.head ? nested.back : undefined;
          check(back===undefined || body.starts.includes(Number(back-at)),
            "Missing baseline continuation after nested call");
          bindings.push({pc,afterReturn,back,lastAtFirst:caller?.atCallee && pc===head,base:at,module:body.module,bytes:body.wasmBytes,wasm:body.wasm});
        }
      },VERSIONED_LOCKS,at);
    }
    check(bindings.length===entries.length,"Missing or ambiguous entry");
    variants.push({name,prepare:()=>channel,bindings});
  }
  function shape(data,result) {
    const path=pathShape(result.module,data.entries.map(offset=>BigInt.asUintN(wide?64:32,base+offset)));
    check(path?.closed,"Expected a closed Tier 2 loop");
    return {blocks:path.blocks.length,spine:path.spine,bytes:result.wasmBytes,sha256:digest(result.wasm),compileMs:result.compileMs,
      emitMs:result.metrics.emitMs,wasmMs:result.metrics.browserMs,
      ...(result.selection && {selection:result.selection}),
      ...((options.fpFunctions || result.selection) && {floatLeaves:result.metrics.floatLeaves,leafExits:result.metrics.leafExits,
        leafChecks:result.metrics.leafChecks,forwardedLoads:result.metrics.forwardedLoads,reusedLoads:result.metrics.reusedLoads})};
  }
  const tier1=variants[0].bindings.map(({module})=>{
    const {wasmBytes:bytes,compileMs,metrics,wasm}=bodies.get(module);
    return {bytes,sha256:digest(wasm),compileMs,emitMs:metrics.emitMs,wasmMs:metrics.browserMs};
  });
  return {head,site,ranges,variants,counts,tier1,wasm:{tier2:original.wasm,fixed:fixed.wasm},
    tier2:shape(job,original),fixed:shape(request,fixed),identical:Buffer.from(original.wasm).equals(fixed.wasm)};
}

// A self-contained loop inside one executable page needs no observed
// handoff. Keep only block boundaries visited by the selected trips.
// Both arms of a split can lead back to the same latch. An unvisited
// exit still returns to the ordinary dispatcher.
function preparePage(module,part,wide,desc,maximum,head,lengths,limit,ret,arrayWalks,observed,leaf,passes) {
  const base=baseOf(head), bytes=fetchWindow(part,base);
  check(bytes && part.map.get(base).immutable &&
    (bytes.length===4096 || part.map.get(base+4096n).immutable),"Expected immutable loop page");
  let site=ret?.[0];
  if (site===undefined) {
    // REP strings branch to their own instruction for each remaining element.
    const edge=desc.events.find(([i,type])=>part.pcs[i+1]===head &&
      ((type==="branch" && part.pcs[i]>=head) || (type==="string" && part.pcs[i]===head)));
    check(edge,"Missing backward branch to page loop");
    site=part.pcs[edge[0]];
  }
  const trips=ret===undefined?loopTrips(part,{head,site}):leafTrips(part,desc.events,head,ret);
  const {ranges,counts}=selectedRanges(part,trips,lengths,limit);
  check(ranges.length && ranges.every(r=>part.pcs.subarray(r.entry,r.end).every(pc=>baseOf(pc)===base)),
    "No complete cycles or calls within the requested page");
  const labels=new Set([head-base]);
  const roots=desc.roots.get(base);
  for (const {entry,end} of ranges) for (const pc of part.pcs.subarray(entry,end)) {
    if (roots.has(pc)) labels.add(pc-base);
  }
  const optimize=createPulmuOptimizer(module,{arrayWalks:observed && arrayWalks?"tier2":arrayWalks,...passes});
  maximum=importLimit(bytes,wide,maximum,observed?.pageKey??leaf?.evidence.headKey);
  const pair=leaf && leafRequest(leaf.evidence,part,wide,maximum,head,leaf.site);
  let transfer,baseline;
  function build(name) {
    const fixed=name==="fixed";
    const offset=Number(head-base);
    const automatic=passes.autoPasses && name==="tier2";
    const single=automatic && !pair && {
      countPasses:passes.countPasses,
      windows:[{delta:0n,length:bytes.length}],edges:[],atomicEpoch:true,
      entries:[BigInt(offset)],
      ...(ret ? {passPlan:{version:1,budget:"function",reason:"recorded-entry"}} : {
        passPlan:{version:1,budget:"loop",reason:"recorded-backedge"},loopBody:true,
        // The loop profile uses a root ordinal even at nonzero RVA.
        advice:Uint32Array.of(transfer.advice[0]&~4095),
        weights:BigUint64Array.of(transfer.weights[0]&~4095n)})};
    const result=optimize({tier:name==="tier1"?"tier1":"tier2",longMode:wide,shared:VERSIONED_LOCKS,
      maximum,measure:true,bytes,entries:fixed?[...labels]:[offset],
      ...(observed && !fixed && {hints:Uint32Array.of(offset),
        ...(name==="tier1"?{advice:"returns"}:transfer)}),
      ...(pair && !fixed && (name==="tier1"?pair.baseline:pair.path)),
      ...single,
      ...(pair && automatic && {passPlan:{version:1,budget:wide?"path":"extended",reason:"recorded-return"},
        countPasses:passes.countPasses}),
      ...(fixed && {windows:[{delta:0n,length:bytes.length}],edges:[],atomicEpoch:true})});
    check(result.module && result.starts.includes(fixed || automatic || (pair && name==="tier2")?head-base:offset),"Cannot compile page entry");
    const {module:body,wasmBytes:size,compileMs,metrics,wasm}=result;
    if (observed && !fixed) {
      check(metrics.blocks===1 && result.starts.length===1,"Expected the single observed loop header");
      if (name==="tier1") transfer=pageTransfer(observed,body);
    }
    const artifact={...result,starts:result.starts.map(Number)};
    const precisePrefixes=pair && metrics.floatLeaves?[]:undefined;
    const leafPath=pair && name==="tier2" && leafUsage(body,pair.roots,part,ranges,leaf.site,precisePrefixes);
    if (pair && name==="tier1") {
      check(artifact.starts.length===pair.baseline.entries.length &&
        pair.baseline.entries.every(pc=>artifact.starts.includes(pc)),"Unexpected Tier 1 leaf entries");
      baseline={...artifact,starts:artifact.starts.filter(pc=>pc!==offset)};
    }
    if (leafPath) check(artifact.starts.length===1 && leafPath.exits.every(pc=>
      baseline.starts.includes(Number(BigInt("0x"+pc)-base))),"Missing Tier 1 continuation");
    const prepare=()=>({promotions:false,observe(code,_wide,_max,offer,_shared,at) {
      if (at===base) {
        check(bytes.equals(code),"Changed loop bytes");
        offer(artifact);
        if (leafPath && baseline.starts.length) offer(baseline);
      }
      return {publish(){},close(){}};
    }});
    const bindings=[{pc:head,base,module:body,bytes:size,wasm}];
    if (leafPath?.continuations) bindings.push({base,module:baseline.module,bytes:baseline.wasmBytes,wasm:baseline.wasm});
    return {name,wasm,prepare,bindings,leafPath,precisePrefixes,
      info:{...(precisePrefixes ? {precisePath:leafPath} : leafPath && {leafPath}),blocks:metrics.blocks,bytes:size,sha256:digest(wasm),compileMs,emitMs:metrics.emitMs,wasmMs:metrics.browserMs,
        ...(arrayWalks && {arrayLoops:metrics.arrayLoops}),
        ...((passes.fpFunctions || (ret && result.selection)) && {floatLeaves:metrics.floatLeaves,leafExits:metrics.leafExits,leafChecks:metrics.leafChecks,
          forwardedLoads:metrics.forwardedLoads,reusedLoads:metrics.reusedLoads}),
        ...(result.selection && {selection:result.selection}),
        ...((passes.loopBodies || (!ret && result.selection)) && {loopBodies:metrics.loopBodies,forwardedLoads:metrics.forwardedLoads,deadStores:metrics.deadStores,
          reusedLoads:metrics.reusedLoads,hoisted:metrics.hoisted,loopPacks:metrics.loopPacks})}};
  }
  const variants=["tier1","tier2","fixed"].map(build);
  const [first,current,pruned]=variants;
  return {head,site,ranges,counts,variants,tier1:[first.info],tier2:current.info,fixed:pruned.info,
    wasm:{tier2:current.wasm,fixed:pruned.wasm},identical:Buffer.from(current.wasm).equals(pruned.wasm)};
}

export function assemble(wat) {
  return execFileSync("wat2wasm",["-","--enable-threads","--enable-memory64","--enable-tail-call","-o","-"],
    {input:wat,windowsHide:true,maxBuffer:4*1024*1024});
}

// A Tier 1 call loop uses a fixed pair of calls. A private leaf can
// return once to any public continuation in its own Tier 1 page. Its
// entry lookup checks the PC and the audit checks the actual owner.
function pairDriver(maximum,bindings,leaf) {
  const [first,second,inner]=bindings;
  const guard=b=>{
    if(b.pc===undefined) return "";
    const start="(i64.const "+b.pc+")";
    const expected=b.afterReturn===undefined ? start :
      "(select "+start+" (i64.const "+b.afterReturn+") (i64.eqz (local.get $done)))";
    return "(if (i64.ne (i64.load offset="+(8*PC)+" (i64.const 0)) "+expected+") (then unreachable))";
  };
  const call=(name,b)=>`${guard(b)}
    (local.set $n (call $${name} (i64.const 0) (i64.const ${b.base}) (local.get $epoch)
      (i64.const 0) (i64.sub (local.get $budget) (local.get $done))))
    (if (i64.eqz (local.get $n)) (then unreachable))
    (if (i64.gt_u (i64.load offset=${8*STOP} (i64.const 0)) (i64.const 1)) (then unreachable))
    (i64.store offset=${8*STOP} (i64.const 0) (i64.const 0))
    (local.set $done (i64.add (local.get $done) (local.get $n)))`;
  return new WebAssembly.Module(assemble(`(module
    (type $f (func (param i64 i64 i64 i64 i64) (result i64)))
    (import "env" "memory" (memory i64 1 ${maximum} shared))
    (import "env" "first" (func $first (type $f)))
    (import "env" "second" (func $second (type $f)))
    ${inner?'(import "env" "inner" (func $inner (type $f)))':""}
    (func (export "f") (param i64 i64) (param $epoch i64) (param i64) (param $budget i64) (result i64)
      (local $done i64) (local $n i64)
      (loop $again
        ${call("first",first)}
        ${inner && first.back!==undefined?call("inner",inner)+call("first",{...first,pc:first.back}):""}
        ${leaf || first.lastAtFirst?`(if (i64.lt_u (local.get $done) (local.get $budget)) (then ${call("second",second)}))`:call("second",second)}
        ${inner && second.back!==undefined?call("inner",inner)+call("second",{...second,pc:second.back}):""}
        ${first.outer!==undefined?call("first",{...first,pc:first.outer}):""}
        ${leaf?"":"(br_if $again (i64.lt_u (local.get $done) (local.get $budget)))"})
      (local.get $done)))`));
}

// Drive the complete measurement from inside the real lease. Setting only
// the exported inline tag pointer misses the adapter's private ownership
// flag, so out-of-line loads and stores would still synchronize. The
// outer call is a harness callback and is never on the measurement clock.
let leaseCallback;
function leaseScope(engine,space) {
  leaseCallback??=new WebAssembly.Module(assemble(`(module
    (import "bench" "sample" (func $sample))
    (func (export "f") (param i64 i64 i64 i64 i64) (result i64)
      (call $sample) (i64.const 1)))`));
  let invoke;
  const {f}=new WebAssembly.Instance(leaseCallback,{bench:{sample:()=>invoke()}}).exports;
  const pc=0x1000n,epoch=space.epoch();
  space.bindCpuLease(engine.useMappingLease);
  engine.linkPage(pc,epoch,f,false,false);
  engine.markJit(pc,pc,f,0n,1,false,false,0);
  return sample=>{
    let value,done=false;
    invoke=()=>{
      check(!done && engine.leaseTags.value===space.tagOffset,"Could not acquire isolated lease");
      value=sample();
      check(engine.leaseTags.value===space.tagOffset,"Unexpected mapping change");
      done=true;
    };
    try {
      const n=engine.runChain(0n,1n,epoch,pc);
      check(done && n===1n && engine.leaseTags.value===0,"Invalid lease interval");
    } finally {
      invoke=undefined;
      engine.releaseMappingLease();
    }
    return value;
  };
}

export function directMemory(module,part,wide,mode,variant,{trace=false,dispatch=false}={}) {
  const {config,pages}=memoryFor(module,part,wide,mode,false,variant);
  const {maximum,space,lock,lockMask}=config;
  const {memory,epochAddress,tagOffset,codeVersion:version,page,codeCurrent,mappingEpoch}=space;
  const env={memory,version,page,tagOffset,epochAddress,codeCurrent,mappingEpoch,
    lowPages:wide?0n:space.lowPages?.()??0n};
  const engine=bindEngine(variant?.execution??Compiler.execution(module),env,{frame:0n,shared:VERSIONED_LOCKS,trace});
  if(dispatch)space.bindCpuLease?.(engine.useMappingLease,engine.releaseMappingLease);
  const scope=!dispatch && mode==="exclusive"?leaseScope(engine,space):undefined;
  const frame=new BigUint64Array(memory.buffer,0,FRAME_BYTES/8);
  frame[LOCK]=lock;
  frame[LOCK+1]=lockMask;
  function reset(snapshot) {
    frame.set(snapshot.before);
    for (let i=0;i<pages.length;i++) pages[i].set(snapshot.pages[i].initial);
  }
  return {env,frame,pages,reset,scope,maximum,space,engine,epoch:space.epoch()};
}

// Profiling and timing must drive exactly the same baseline bindings.
// A single module cannot execute both halves of a cross-page call.
export function cycleBinder(data,{bindings,leafPath}) {
  const {env,maximum}=data;
  const driver=bindings.length>1 && pairDriver(maximum,bindings,leafPath);
  return instantiate=>{
    const [{f:first,q:tripCounter},{f:second}={},{f:inner}={}]=bindings.map(instantiate);
    const f=driver?new WebAssembly.Instance(driver,{env:{memory:env.memory,first,second,inner}}).exports.f:first;
    return {f,tripCounter};
  };
}

function standalone(module,part,wide,mode,variant) {
  const data=directMemory(module,part,wide,mode);
  const {env,epoch}=data;
  const {name,bindings}=variant;
  const bind=cycleBinder(data,variant);
  const start=now();
  const {f,tripCounter}=bind(body=>new WebAssembly.Instance(body.module,{env}).exports);
  const base=bindings[0].base;
  return {...data,name,tripCounter,installMs:now()-start,run:budget=>f(0n,base,epoch,0n,budget)};
}

function dispatched(module,part,wide,desc,mode,id) {
  const start=now();
  const cpu=bind(module,part,wide,id,desc,false,mode);
  const preloadMs=now()-start;
  return {...cpu.cycle,name:id.name+"Dispatch",work:cpu.work,preloadMs};
}


// Tracing changes the adapter code path. Check the actual owner and
// retirement separately, after the last clock sample.
function audit(module,part,wide,desc,mode,id,windows) {
  const cpu=bind(module,part,wide,id,desc,true,mode);
  // A separately proven function can complete the entire call or
  // drop into the original spine. Check the exact allowed prefix
  // per invocation. A summed count could hide the wrong continuation.
  const usage=id.leafPath;
  let previous=id.precisePrefixes && cpu.metrics();
  for (const [i,w] of windows.entries()) {
    cpu.window(w,w.budget,w.expected,1);
    if (previous) {
      const next=cpu.metrics(), retired=next.tier2-previous.tier2;
      const length=w.end-w.entry;
      const prefix=id.precisePrefixes[i];
      check(next.jit-previous.jit===length &&
        (retired===length || retired===prefix) &&
        next.calls-previous.calls===(retired===length?1:2),
        "Unexpected whole-function handoff at "+w.entry);
      previous=next;
    }
  }
  const {calls,jit,tier2,repairs,misses,shortBudget,inputs,outputs}=cpu.metrics();
  const count=windows.reduce((n,w)=>n+Number(w.budget),0);
  if (usage) check(!misses && !shortBudget && (previous || calls===windows.length+usage.continuations),
    "Unexpected call or repair in mixed-tier leaf");
  check(jit===count && (previous || tier2===(usage?usage.retired:id.name==="tier1"?0:count)) && repairs===0,
    "Dispatcher did not use the prepared "+id.name+" throughout the selected window");
  return {mode:id.name,calls,jit,tier2,repairs,misses,shortBudget,inputs,outputs};
}

// Calibrate the same two clock reads and one JS-to-Wasm call. This
// diagnostic has no guest effects. Never subtract it from a ratio or
// replace the independently validated calculation with this number.
function callFloor(windows,{rounds,repeats,warmup},trips) {
  const bytes=assemble('(module (func (export "f") (param i64 i64 i64 i64 i64) (result i64) local.get 4))');
  const {f}=new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports;
  const row={run:budget=>f(0n,0n,1n,0n,budget)};
  function measure(count) {
    let ms=0;
    for (let i=0;i<count;i++) for (const {budget} of windows) {
      const start=now();
      const n=row.run(budget);
      ms+=now()-start;
      check(n===budget,"Calibration result changed");
    }
    return ms*1e6/(count*windows.length);
  }
  if (warmup) measure(warmup);
  const ns=Array.from({length:rounds},()=>measure(repeats));
  return {callNs:summary(ns),perTripNs:summary(ns.map(n=>n*windows.length/trips))};
}

// Exact reverse pairs balance first/last position and direction. Results
// are consumed and validated after every timed call, including the first.
export function compareCycles(rows,windows,{rounds,repeats,warmup}) {
  const work=windows.reduce((n,w)=>n+w.lengths.length,0);
  function measure(row,count) {
    return row.scope?row.scope(()=>sample(row,count)):sample(row,count);
  }
  function sample(row,count) {
    let ms=0;
    for (let pass=0;pass<count;pass++) for (const window of windows) {
      row.reset(window);
      const budget=window.budget;
      const start=now();
      const retired=row.run(budget);
      ms+=now()-start;
      sameState({retired,frame:row.frame,pages:row.pages},window.expected,row.name+" @"+window.entry);
    }
    return ms*1e6/(work*count);
  }
  const data=rows.map((item,i)=>{
    const row=typeof item==="function" ? (rows[i]=item()) : item;
    const firstNs=measure(row,1);
    let trips;
    if (row.tripCounter) {
      check(!warmup && !rounds,"Count loop commits separately from timing");
      const cold=Number(row.tripCounter.value);
      measure(row,1);
      trips={cold,warm:Number(row.tripCounter.value)-cold};
    }
    if (warmup) measure(row,warmup);
    return {mode:row.name,firstNs,trips,bytes:row.bytes,installMs:row.installMs,preloadMs:row.preloadMs,
      compiled:row.work?.(),ns:[]};
  });
  const orders=[];
  for (let round=0;round<rounds;round++) {
    const order=rows.map((_,i)=>(i+(round>>1))%rows.length);
    if (round%2) order.reverse();
    for (const i of order) data[i].ns.push(measure(rows[i],repeats));
    orders.push(order);
  }
  for (const [i,result] of data.entries()) {
    check(rows[i].work?.()===result.compiled,"Work submitted during timing");
    if (rounds) Object.assign(result,summary(result.ns));
  }
  return {trips:work,orders,timings:data};
}

export function benchCycles(module,sample,{groups,pageLoop,pageCall,lengths,mode="exclusive",limit=128,rounds=12,repeats=32,warmup=16,
  extra,costs,save,inspect,probe,compare,autoPasses=false,autoBaseline=false,functionBaseline=false,countPasses=false,arrayWalks=false,byteFills=false,frameCells=false,deferTags=false,loopBodies=false,loopBaseline=false,fixedLengths,pageProfile,leafProfile,leafSite,floatArms=false,fpFunctions=false,inlineBaseline=false,callerEntry,calleeEntry,nestedEntry,checkpoints=false}={}) {
  check(fixedLengths===undefined || (groups && Array.isArray(fixedLengths) && fixedLengths.length>0 &&
    fixedLengths.every(n=>Number.isSafeInteger(n) && n>=1 && n<=512)),"Expected fixed lengths on a call loop");
  check(!(frameCells || deferTags) || (compare && pageLoop===undefined && (!pageCall || leafProfile)),
    "Compare x87 cells on a private path");
  const pass=String(fpFunctions).replace(/^count-/,"");
  const inline=["loop","local","retry"].includes(pass);
  const cycle=pulmuCyclePasses.includes(pass);
  // The regular two-page training pass selects a weighted component
  // too. Replay its original RET entry and the rotated CALL with the
  // same function policies available to a live optimizer.
  const privateCaller=!groups && pageCall===undefined && pageLoop===undefined;
  const weighted=cycle && pulmuCyclePasses.indexOf(pass)>=pulmuCyclePasses.indexOf("regions");
  check(!inlineBaseline ||
    cycle && compare && compare!==module && inlineBaseline===pass ||
    inline && (inlineBaseline==="loop" && pass!=="loop" || inlineBaseline==="local" && pass==="retry") ||
    weighted && privateCaller && !nestedEntry && inlineBaseline==="retry" ||
    cycle && pulmuCyclePasses.includes(inlineBaseline) &&
      pulmuCyclePasses.indexOf(inlineBaseline)<pulmuCyclePasses.indexOf(pass),
    "Select an earlier caller pass as a baseline");
  check(!fpFunctions || (compare && !frameCells && !deferTags && !floatArms &&
    (cycle ? groups || (weighted && privateCaller) : inline ? privateCaller : pageCall)),
    "Compare whole x87 functions on a page call or a profiled caller loop");
  check((!String(fpFunctions).startsWith("count")) || (!rounds && !warmup),
    "Count function commits separately from timing");
  check(!String(loopBodies).startsWith("count") || (!rounds && !warmup),"Count loop commits separately from timing");
  check(!loopBaseline || (loopBodies && [true,"shared","window","fields","carry","slp","slp-carry"].includes(loopBaseline)),"Unknown baseline loop body");
  check(!loopBodies || (compare && pageLoop!==undefined && !arrayWalks),"Compare loop bodies on a single page loop");
  check(!countPasses || (autoPasses && !rounds && !warmup),
    "Count automatic commits separately from timing");
  check(!autoBaseline || (autoPasses && !inlineBaseline && !loopBaseline),
    "Use the same automatic policy on both sides of a compiler comparison");
  check(!functionBaseline || (autoPasses && !autoBaseline && pageCall && leafProfile),
    "Compare the forced function with an automatic profiled leaf");
  check(!autoPasses || (compare && (pageLoop===undefined || pageProfile) && !fpFunctions && !loopBodies &&
    !frameCells && !deferTags && !floatArms && !arrayWalks && !byteFills),
    "Compare automatic selection on a private path, page call or observed single-entry loop");
  check(!byteFills || (compare && pageLoop!==undefined),"Compare byte fills on a single page loop");
  check(!arrayWalks || (compare && pageLoop!==undefined),"Compare array walks on a single page loop");
  // A diagnostic pass comparison can use the same materialized
  // compiler, execution module and snapshots. Its saved modules are
  // named separately and neither warmup nor timing may run here.
  const sameRuntime=compare===module && !rounds && !warmup;
  check(!compare || (!costs && (!inspect || sameRuntime)),
    "Compare code generators separately from diagnostic variants");
  check(["exclusive","shared","checked"].includes(mode),"Invalid memory policy");
  check(Number.isSafeInteger(rounds) && rounds>=0 && rounds<=10000 &&
    [repeats,warmup].every(x=>Number.isSafeInteger(x) && x>=0 && x<=100000) && repeats>0,"Invalid repeat count");
  check(Array.isArray(lengths) && lengths.length && lengths.every(n=>Number.isSafeInteger(n)&&n>=1&&n<=512),
    "Supply recorded instruction lengths");
  const {parts,wide}=decodeRecording(sample);
  check(parts.length===1 && (!groups || !wide),"Expected one uninterrupted interval");
  check(!cycle || !wide,"Expected PE32 for a cycle pass");
  const [part]=parts,desc=describePart(part,wide);
  const reference=bind(module,part,wide,-1,desc,false,mode);
  const valid=pc=>typeof pc==="bigint" && pc===BigInt.asUintN(wide?64:32,pc);
  check(pageCall===undefined || (Array.isArray(pageCall) && pageCall.length>=2 &&
    pageCall.every(valid) && pageLoop===undefined && !groups),
    "Supply one valid page call");
  check(pageLoop===undefined || (!groups && valid(pageLoop)),"Supply one valid page loop");
  check(pageProfile===undefined || pageLoop!==undefined,"A page profile needs a page loop");
  check(callerEntry===undefined || (!groups && pageCall===undefined && pageLoop===undefined &&
    Array.isArray(callerEntry) && callerEntry.length===3 && callerEntry.every(valid) &&
    baseOf(callerEntry[0])===baseOf(callerEntry[2]) && baseOf(callerEntry[0])!==baseOf(callerEntry[1]) &&
    callerEntry[0]!==callerEntry[2]),"Expected CALL block, callee and distinct local return");
  check(nestedEntry===undefined || (!wide && !groups && pageCall===undefined &&
    pageLoop===undefined && callerEntry===undefined && !costs &&
    Array.isArray(nestedEntry) && nestedEntry.length===4 && nestedEntry.every(valid) &&
    new Set(nestedEntry).size===4 &&
    (baseOf(nestedEntry[0])===baseOf(nestedEntry[2]) || baseOf(nestedEntry[1])===baseOf(nestedEntry[3])) &&
    new Set(nestedEntry.map(baseOf)).size===3),
    "Expected three PE32 pages and a continuation on the outer callee's page");
  // The caller's continuation can be the installed Tier 2 entry.
  // Keep its live return value in the input and stop at the next one.
  const nested=nestedEntry && (baseOf(nestedEntry[0])===baseOf(nestedEntry[2]) ?
    {head:nestedEntry[0],inner:nestedEntry[1],back:nestedEntry[2],latch:nestedEntry[3]} :
    {head:nestedEntry[1],inner:nestedEntry[2],back:nestedEntry[3],latch:nestedEntry[0],atLatch:true});
  check(calleeEntry===undefined || (!wide && privateCaller && !callerEntry && !nestedEntry && !costs &&
    Array.isArray(calleeEntry) && calleeEntry.length===2 && calleeEntry.every(valid) &&
    baseOf(calleeEntry[0])!==baseOf(calleeEntry[1])),"Expected callee and return on different pages");
  const caller=calleeEntry ? {head:calleeEntry[0],site:calleeEntry[1],afterReturn:calleeEntry[1],atCallee:true,handoff:true} :
    callerEntry && {head:callerEntry[0],site:callerEntry[1],afterReturn:callerEntry[2]};
  if (caller?.atCallee) {
    // Sample all recorded crossings from this continuation. A shared
    // callee can return to unrelated callers elsewhere in the same
    // recording. Use real Tier 1 votes, independent of timed lengths.
    const origin={head:caller.afterReturn,site:caller.head};
    const {ranges}=cycleRanges(part,origin,null);
    check(ranges.length,"Missing observed callee and return");
    caller.training=snapshots(reference,part,ranges,false);
  }
  const observed=pageProfile===undefined?undefined:recordedPageLoop(pageProfile,pageLoop);
  check(!observed || lengths.every(n=>n===observed.size),"Unexpected observed loop length");
  const entry=pageCall?.[0]??pageLoop;
  check((leafProfile===undefined && leafSite===undefined) ||
    (pageCall && valid(leafSite) && leafProfile && !costs),"Expected a profiled page call");
  check(!floatArms || (leafProfile && compare),"Compare float arms on a profiled leaf");
  const leaf=leafProfile && {site:leafSite,evidence:leafEvidence(leafProfile,entry,leafSite)};
  // For state comparisons use the same measured arms on both sides.
  // With both switches, isolate the tag proof on top of fixed cells.
  const passes=candidate=>({
    autoPasses:(candidate || autoBaseline) && autoPasses,
    countPasses,
    byteFills:candidate && byteFills,
    loopBodies:candidate ? loopBodies : loopBaseline,
    fpFunctions:candidate ? fpFunctions : functionBaseline || inlineBaseline,
    floatArms:floatArms && (candidate || frameCells || deferTags),
    frameCells:candidate && deferTags?"transient":frameCells && (candidate || deferTags),
  });
  const build=(compiler,candidate=false)=>entry===undefined?
    prepare(compiler,part,wide,desc,mode,reference.maximum,groups,lengths,limit,fixedLengths,passes(candidate),caller,nested):
    preparePage(compiler,part,wide,desc,reference.maximum,entry,lengths,limit,pageCall?.slice(1),candidate && arrayWalks,observed,leaf,passes(candidate));
  const plan=build(module);
  const {head,site,ranges,counts,variants,tier1,tier2,fixed,identical}=plan;
  const windows=snapshots(reference,part,ranges,!!pageCall || !!caller);
  check(mode!=="exclusive" || windows.every(w=>w.budget<=50000n),"Window exceeds exclusive lease budget");
  for (const id of variants) id.seed=windows[0];
  const context={module,part,wide,mode,desc,head,site,windows,save,plan,caller,nested};
  const additional=extra?.(context)??[];
  save?.(plan.wasm);
  const comparison=costs?.(context,additional);
  const rows=comparison?[standalone(module,part,wide,mode,variants[2]),...additional,...comparison.rows]:
    [...variants.map(id=>standalone(module,part,wide,mode,id)),...additional,
    ...variants.map(id=>()=>dispatched(module,part,wide,desc,mode,id))];
  let candidate,other;
  const identify=key=>"candidate"+key[0].toUpperCase()+key.slice(1);
  if (compare) {
    const runtime=compiler=>WebAssembly.Module.customSections(compiler,"pulmu.execution");
    const a=runtime(module),b=runtime(compare);
    check(a.length===1 && b.length===1 && Buffer.from(a[0]).equals(Buffer.from(b[0])),
      "Code generator comparison requires the same execution module");
    other=build(compare,true);
    check(head===other.head && site===other.site && JSON.stringify(ranges)===JSON.stringify(other.ranges),
      "Code generators did not select the same cycles");
    candidate={tier1:other.tier1,tier2:other.tier2,fixed:other.fixed,identical:other.identical};
    const rename=row=>({...row,name:identify(row.name)});
    for (const id of other.variants) {
      id.seed=windows[0];
      rows.push(rename(standalone(compare,part,wide,mode,id)));
    }
    for (const id of other.variants)
      rows.push(()=>rename(dispatched(compare,part,wide,desc,mode,id)));
    save?.({candidateTier2:other.wasm.tier2,candidateFixed:other.wasm.fixed});
  }
  const timing=compareCycles(rows,windows,{rounds,repeats,warmup});
  const direct=additional.find(row=>row.reference);
  let gap;
  if (direct && !comparison) {
    gap={reference:direct.name,sha256:digest(direct.image)};
    if (rounds) {
      Object.assign(gap,pairedGaps(timing.timings,direct.name));
      gap.clock=callFloor(windows,{rounds,repeats,warmup},timing.trips);
    }
  }
  const checked=[],slots=[];
  let cuts=0;
  function verify(compiler,ids,label) {
    const results=ids.map(id=>audit(compiler,part,wide,desc,mode,id,windows));
    const name=row=>({...row,mode:label(row.mode)});
    checked.push(...results.map(name));
    if (checkpoints) {
      const runs=ids.map(id=>({name:label(id.name),cpu:bind(compiler,part,wide,id,desc,true,mode)}));
      cuts=checkedCuts(reference,runs,windows);
    }
    if (probe) {
      const run=(id,trace)=>bind(compiler,part,wide,id,desc,trace,mode);
      slots.push(...probe(ids,run,windows,results).map(name));
    }
  }
  verify(module,variants,key=>key);
  if (other) verify(compare,other.variants,identify);
  return {mode,wide,candidate,costs:comparison?.stats,head:head.toString(16),site:site.toString(16),observed,
    ...(caller && {afterReturn:caller.afterReturn.toString(16)}),
    ...(calleeEntry && {calleeEntry:calleeEntry.map(pc=>pc.toString(16)),
      trainingTrips:caller.training.reduce((n,w)=>n+w.lengths.length,0)}),
    ...(nested && {nestedEntry:nestedEntry.map(pc=>pc.toString(16))}),
    ...(leaf && {leaf:{...leaf.evidence,site:leafSite.toString(16)}}),
    ...(pageCall && {returnSites:pageCall.slice(1).map(pc=>pc.toString(16))}),counts,ranges,tier1,tier2,fixed,identical,
    instructions:ranges.reduce((n,r)=>n+r.end-r.entry,0),total:part.retired,
    ...timing,gap,audit:checked,...(checkpoints && {cuts}),slots:probe?slots:undefined,
    inspection:inspect?.({...context,other}),
    native:additional.find(row=>row.native)?.native({rounds,warmup,repeats})};
}
