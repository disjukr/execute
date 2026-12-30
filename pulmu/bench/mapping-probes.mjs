// SPDX-License-Identifier: MIT
// Separate diagnostic replay of the speculative PE32 graph. No probe
// code is used in the timed module or installed in a guest process.
import {assemble,directMemory} from "./cycle.mjs";
import {disassemble} from "./costs.mjs";
import {sameState} from "./replay.mjs";

function instrument(wasm) {
  const lines=disassemble(wasm);
  const entry=lines.findIndex(s=>s.startsWith("(func $f "));
  const test=lines.findIndex((s,i)=>s==="i64.const 65535" && lines[i+1]==="i64.ne");
  // Counted rejection branches wrap the original guard in an if.
  const open=test<0 ? -1 : lines[test+2]?.startsWith("br_if ") ? test+3 :
    lines[test+2]?.startsWith("if") ? lines.indexOf("end",test+3)+1 : -1;
  const commit=lines.findIndex(s=>s==="global.set $q");
  if(entry<0 || open<=entry || commit<=open || !lines.slice(open,commit).includes("call $env.probe"))
    throw Error("Expected a counted x87 cycle with checked inputs");
  // The periodic release before q and the epoch/exit cleanup after q
  // use the same writer, saved stamp and instruction-count local.
  // Do not charge a precise-path store following a failed admission.
  const periodic=lines.findIndex((s,i)=>i<commit && s==="i64.atomic.store" &&
    lines[i-1]==="i64.add" && lines[i-2]==="i64.const 2" &&
    lines[i-6]==="i64.gt_u" && lines[i-8]?.startsWith("local.tee "));
  function cleanup(i) {
    return periodic>=open && lines[i]==="i64.atomic.store" &&
      lines[i-8]===lines[periodic-8].replace("local.tee ","local.get ") &&
      lines[i-7]==="i64.eqz" && lines[i-6]==="i32.eqz" &&
      [1,2,3,4].every(n=>lines[i-n]===lines[periodic-n]);
  }
  if(periodic>=open && lines.filter((_,i)=>i>commit && cleanup(i)).length!==2)
    throw Error("Unrecognized stack publication boundary");
  const metrics=new Set();
  function mark(name,typed=false) {
    metrics.add(name);
    return "i32.const "+[...metrics].indexOf(name)+"\ncall "+(typed?"$observed":"$tick");
  }
  const body=lines.map((line,i)=>{
    if(i===entry) return [
      '(import "check" "tick" (func $tick (param i32)))',
      '(import "check" "observed" (func $observed (param i64 i32) (result i64)))',line].join("\n");
    if(i>commit && cleanup(i)) return mark("releases")+"\n"+line;
    if(i<open || i>commit) return line;
    if(i===open) return mark("attempts")+"\n"+line;
    if(i===commit) return mark("commits")+"\n"+line;
    // The interval guard tests an unsigned distance. A hit keeps
    // the physical page and appends the new PE32 byte offset.
    if (line.startsWith("if ") && lines[i-1]==="i64.le_u" && lines[i-3]==="i64.sub" &&
        lines[i+2]==="i64.const -4096" && lines[i+3]==="i64.and" &&
        lines[i+5]==="i64.const 4095" && lines[i+7]==="i64.or")
      return mark("intervals")+"\n"+line+"\n"+mark("intervalHits");
    // An interval miss, or a span without an interval, still needs
    // the original width check before the tag or index lookup.
    if(line==="i64.gt_u" && lines[i-3]==="i64.const 4095" &&
       lines[i-2]==="i64.and" && lines[i-1].startsWith("i64.const "))
      return mark("bounds")+"\n"+line;
    if(line==="call $env.probe") return line+"\n"+mark("tagChecks",true);
    if(line==="i64.load32_u" && lines[i-7]==="global.get $env.lowPages")
      return line+"\n"+mark("indexChecks",true);
    if(line==="i64.atomic.load") {
      if(lines[i-1]==="global.get $env.epochAddress")return line;
      const sample=lines[i+1].startsWith("local.tee ");
      return mark(sample?"samples":"rechecks")+"\n"+line;
    }
    if(line==="i64.atomic.rmw.cmpxchg") return mark("claims")+"\n"+line;
    if(line==="i64.atomic.store") return mark("releases")+"\n"+line;
    if(line.startsWith("i64.load")) return mark("loads",true)+"\n"+line;
    if(line.startsWith("i64.store32")) return mark("stores")+"\n"+line;
    return line;
  });
  const names=[...metrics];
  for(const k of ["attempts","commits","tagChecks","samples","rechecks","claims","releases","loads","stores"])
    if(!metrics.has(k)) throw Error("Missing cycle probe for "+k);
  return {module:new WebAssembly.Module(assemble(body.join("\n"))),names};
}

export function countCycleMappings({module,part,wide,mode,windows,plan},wasm) {
  const cpu=directMemory(module,part,wide,mode);
  const {env,frame,pages,epoch}=cpu;
  const {module:measured,names}=instrument(wasm);
  const base=plan.variants.find(v=>v.name==="tier2").bindings[0].base;
  const start=BigInt(pages[0].byteOffset);
  let stats;
  const check={
    tick(i) { ++stats[names[i]]; },
    observed(x,i) {
      const name=names[i];
      if(name!=="loads" || x>=start) ++stats[name];
      if(name==="indexChecks" && !x) ++stats.indexMisses;
      if(name==="tagChecks" && (x&4095n)) ++stats.tagMisses;
      return x;
    },
  };
  const {f,q}=new WebAssembly.Instance(measured,{env,check}).exports;
  function run() {
    stats={...Object.fromEntries(names.map(k=>[k,0])),indexMisses:0,tagMisses:0};
    const before=q.value;
    for(const w of windows) {
      cpu.reset(w);
      const retired=f(0n,base,epoch,0n,w.budget);
      sameState({frame,pages,retired},w.expected,"mapping probes");
    }
    if(q.value-before!==BigInt(stats.commits) || stats.attempts<stats.commits)
      throw Error("Cycle counter mismatch");
    return {...stats,bailouts:stats.attempts-stats.commits};
  }
  function both() { return {cold:run(),warm:run()}; }
  return cpu.scope?cpu.scope(both):both();
}
