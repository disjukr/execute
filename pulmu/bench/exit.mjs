// SPDX-License-Identifier: MIT
// Compare the same recorded departure from a loop. The first two PCs
// select a measured handoff. The next two delimit its final block.
// Ordinary entry selection and the execution ABI stay in the dispatcher.
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {pathShape} from "../tier2/promotion/candidates.mjs";
import {decodeRecording,describePart,fetchWindow} from "./interval.mjs";
import {bind,trainPath,sameState} from "./replay.mjs";
import {compareCycles,snapshots} from "./cycle.mjs";
import {probeSlots} from "./slots.mjs";

function check(condition,message) {
  if (!condition) throw Error(message);
}

// Keep only the last trip before each exit. Do not cross a new trip,
// an external edit or service, or a different occurrence of the tail.
export function exitRanges(part,[head,site,tail,next],headSteps,tailSteps) {
  const ranges=[];
  let entry=-1,arm=-1;
  for (const [i,pc] of part.pcs.entries()) {
    if (part.inputs.has(i)) entry=-1;
    if (pc===head) {
      entry=part.pcs[i+headSteps]===site?i:-1;
      arm=-1;
    } else if (entry>=0) {
      if (pc===tail) {
        if (arm>=0) entry=-1;
        arm=i;
      }
      if (pc===next) {
        if (arm>entry+headSteps && i===arm+tailSteps && i-entry<=512)
          ranges.push({entry,arm,end:i,lengths:[i-entry]});
        entry=-1;
      }
    }
  }
  return ranges;
}

function checkedCuts(reference,variants,windows) {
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

// The comparison may add one exit block. Every other block must keep its
// start, instruction count and recorded successor. Refreshing a profile
// separately for each candidate would make that comparison ambiguous.
function shape(result,roots) {
  const path=pathShape(result.module,roots);
  check(path?.closed && path.head===roots[0],"Expected a closed private loop");
  const {frameInputs,frameOutputs,wasmLocals,emitMs,browserMs,cachedSteps}=result.metrics;
  return {blocks:path.blocks.map(({pc,steps,next,arm})=>
    [pc.toString(16),steps,next?.toString(16)??"",arm]),spine:path.spine,
    compileMs:result.compileMs,emitMs,browserMs,cachedSteps,bytes:result.wasmBytes,
    frameInputs,frameOutputs,wasmLocals};
}

export function benchExit(module,sample,{edge,compare,mode="exclusive",pairOnly=false,extendExit=false,
    checkpoints=false,rounds=12,warmup=16,repeats=32,save,slots=false}={}) {
  const {parts,wide}=decodeRecording(sample);
  check(parts.length===1,"Expected a single interval");
  check(Array.isArray(edge) && edge.length===4 && new Set(edge).size===4 &&
    edge.every(pc=>typeof pc==="bigint" && pc===BigInt.asUintN(wide?64:32,pc)),
    "Expected four different guest PCs");
  check(["exclusive","shared"].includes(mode),"Expected exclusive or shared memory");
  check([rounds,warmup,repeats].every(n=>Number.isSafeInteger(n) && n>=0 && n<=10000) &&
    repeats>0,"Invalid exit repeat count");
  const [part]=parts,[head,site,tail,next]=edge;
  const desc=describePart(part,wide);
  let headSteps,tailSteps;
  const old=createPulmuOptimizer(module);
  const candidate=compare && createPulmuOptimizer(compare,{extendExit});
  const shapes=[],baselines=[];
  const bytes={};
  if (compare) {
    const runtime=c=>WebAssembly.Module.customSections(c,"pulmu.execution");
    const a=runtime(module),b=runtime(compare);
    check(a.length===1 && b.length===1 && Buffer.from(a[0]).equals(Buffer.from(b[0])),
      "Exit comparison requires identical execution modules");
  }
  const compile=()=>data=>{
    const request={...data,measure:true};
    const a=old(request),b=candidate?.(request);
    if (data.tier==="tier1") {
      if (b) check(!!a.module===!!b.module && (!a.module || Buffer.from(a.wasm).equals(b.wasm)),
        "Baseline code changed");
      if (a.module && !data.advice) {
        const {emitMs,browserMs,cachedSteps}=a.metrics;
        baselines.push({bytes:a.wasmBytes,compileMs:a.compileMs,emitMs,browserMs,cachedSteps});
      }
      return a;
    }
    check(a.module && (!b || b.module),"Failed to compile the selected exit");
    const roots=data.entries.map(pc=>BigInt.asUintN(wide?64:32,(head&-4096n)+pc));
    headSteps=data.advice[roots.indexOf(head)]>>>12;
    tailSteps=data.advice[roots.indexOf(tail)]>>>12;
    check(headSteps && tailSteps,"Missing recorded head or exit block");
    for (const [name,m] of [["tier2",a],["candidate",b]]) if (m) {
      check(m.starts.length===1 && m.starts[0]===data.entries[0],"Changed entry point");
      shapes.push(shape(m,roots));
      bytes[name]=m.wasm;
    }
    return b?{...a,candidate:b}:a;
  };
  const route=trainPath(module,part,wide,desc,mode,undefined,compile,{head,site,pairOnly});
  check(route && route.head===head && route.site===site,"No measured handoff at this pair");
  const ranges=exitRanges(part,edge,headSteps,tailSteps);
  check(ranges.length,"No complete exit on the recorded path");
  const reference=bind(module,part,wide,-1,desc,false,mode);
  const windows=snapshots(reference,part,ranges,true);
  if (candidate) {
    const key=tail.toString(16);
    const rest=s=>JSON.stringify([s.spine,s.blocks.filter(b=>b[0]!==key)]);
    check(rest(shapes[0])===rest(shapes[1]),"Candidate changed other loop blocks");
  }
  if (save) {
    for (const [label,pc] of [["head",head],["site",site],["tail",tail]]) {
      const base=pc&-4096n;
      route.plans[0].observe(fetchWindow(part,base),wide,reference.maximum,body=>{
        if (body.starts.includes(Number(pc-base))) bytes["tier1-"+label]=body.wasm;
      },undefined,base);
      check(bytes["tier1-"+label],"Missing baseline for "+label);
    }
    save(bytes);
  }
  const ids=route.plans.map((plan,i)=>({name:["tier1","tier2","candidate"][i],
    seed:windows[0],prepare:()=>plan}));
  const run=(id,trace)=>bind(module,part,wide,id,desc,trace,mode);
  const rows=ids.map(id=>{
    const start=performance.now(),cpu=run(id,false);
    return {name:id.name,...cpu.cycle,work:cpu.work,preloadMs:performance.now()-start};
  });
  const timing=compareCycles(rows,windows,{rounds,repeats,warmup});
  const variants=ids.map(id=>({name:id.name,cpu:run(id,true)}));
  const retired=ranges.reduce((n,r)=>n+r.end-r.entry,0);
  const tailRetired=ranges.reduce((n,r)=>n+r.end-r.arm,0);
  const audit=variants.map(({name,cpu},i)=>{
    for (const w of windows) cpu.window(w,w.budget,w.expected,1);
    const m=cpu.metrics();
    const includes=i>0 && shapes[i-1].blocks.some(b=>b[0]===tail.toString(16));
    check(m.jit===retired && m.tier2===(i===0?0:includes?retired:retired-tailRetired) &&
      !m.repairs && !m.misses && !m.shortBudget,
      name+" unexpectedly changed tiers "+JSON.stringify(m));
    return {...m,includes};
  });
  const cuts=checkpoints?checkedCuts(reference,variants,windows):0;
  return {mode,wide,pairOnly,head:head.toString(16),site:site.toString(16),tail:tail.toString(16),
    next:next.toString(16),selected:route.selected,ranges,retired,tailRetired,baselines,shapes,
    rounds,repeats,warmup,...timing,audit,cuts,slots:slots?probeSlots(ids,run,windows,audit):undefined};
}
