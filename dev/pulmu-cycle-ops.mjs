// SPDX-License-Identifier: MIT
// Count Wasm operations outside the V8 sampling session for each body.
// Instrumented modules run only on the checked replay snapshots. Helpers
// defined here and imports executed in the adapter are separate costs.
import {traceLocals} from "./pulmu-local-trace.mjs";
import {assemble,directMemory} from "../pulmu/bench/cycle.mjs";
import {binary32Check,disassemble} from "../pulmu/bench/costs.mjs";
import {FRAME_BYTES} from "../pulmu/runtime/js/flat.mjs";
import {sameState} from "../pulmu/bench/replay.mjs";

function classify(op,line) {
  if (op==="call" || op==="return_call") {
    if (/ \$env\.page\b/.test(line)) return "page";
    if (/ \$env\.probe\b/.test(line)) return "probe";
    return line.includes(" $env.")?"adapter":"localCalls";
  }
  if (op.endsWith("call_indirect") || op.endsWith("call_ref")) return "indirectCalls";
  if (op.includes(".atomic.")) return "atomic";
  if (op==="br_if" || op==="if") return "conditional";
  if (op==="br" || op==="br_table") return "jumps";
  if (op.startsWith("local.")) return "localOps";
  if (/\.load/.test(op)) return "loads";
  if (/\.store/.test(op)) return "stores";
  if (/\.reinterpret_/.test(op)) return "bitcasts";
  if (/^(?:i64\.extend_i32_[us]|i32\.wrap_i64)$/.test(op)) return "widthChanges";
  if (/^f32\.(?:mul|add|sub|div)$/.test(op)) return "scalarMath";
}

// Use extra mutable globals, not the guest arena or an extra import.
// Even a branch with its condition and results on the operand stack
// can be counted before it runs. The probe leaves that stack intact.
export function countedOperations(bytes,ordinal,frame=false,liveness=false) {
  const fields=new Map(),declared={entry:{},helpers:{}},locals={};
  let group,index=0;
  const lines=disassemble(bytes);
  const code=lines.map((line,i,source)=>{
    if (line.startsWith("(func ")) {
      const chosen=ordinal===undefined ? line.startsWith("(func $f ") : index===ordinal;
      group=chosen?"entry":"helpers";
      ++index;
    }
    if (!group) return line;
    if (group==="entry" && line.startsWith("(local ")) {
      for (const [,t] of line.matchAll(/\(local \$\S+ (\w+)\)/g)) locals[t]=(locals[t]??0)+1;
    }
    const op=line.split(/[ )]/,1)[0];
    const key=classify(op,line)??binary32Check(source,i);
    if (!key) return line;
    declared[group][key]=(declared[group][key]??0)+1;
    const name="measured_"+group+"_"+key;
    fields.set(name,[group,key]);
    const tally="global.get $"+name+"\ni64.const 1\ni64.add\nglobal.set $"+name+"\n";
    // The replay frame starts at zero. Classify an actual full-width
    // Memory64 access by its entire effective range. Preserve operands
    // and the original, potentially trapping, load or store.
    if (frame && (op==="i64.load" || op==="i64.store")) {
      const offset=Number(/\boffset=(\d+)/.exec(line)?.[1]??0);
      if (offset<=FRAME_BYTES-8) {
        const store=op==="i64.store",field=store?"frameStores":"frameLoads";
        const counter="measured_"+group+"_"+field;
        fields.set(counter,[group,field]);
        return tally+(store?"global.set $savedValue\n":"")+"global.set $savedAddress\n"+
          "global.get $"+counter+"\nglobal.get $savedAddress\ni64.const "+(FRAME_BYTES-8-offset)+
          "\ni64.le_u\ni64.extend_i32_u\ni64.add\nglobal.set $"+counter+
          "\nglobal.get $savedAddress\n"+(store?"global.get $savedValue\n":"")+line;
      }
    }
    return tally+line;
  });
  const trace=liveness?traceLocals(lines,code,ordinal):undefined;
  const globals=[...fields.keys()].map(name=>
    '(global $'+name+' (export "'+name+'") (mut i64) (i64.const 0))');
  if(frame)globals.push("(global $savedAddress (mut i64) (i64.const 0))",
    "(global $savedValue (mut i64) (i64.const 0))");
  const body=assemble(code.join("\n").slice(0,-1)+"\n"+globals.join("\n")+")");
  function sample(instance) {
    const result={entry:{},helpers:{}};
    if (trace) result.live=trace.sample();
    for (const [name,[g,k]] of fields) {
      const counter=instance.exports[name];
      result[g][k]=Number(counter.value);
      counter.value=0n;
    }
    return result;
  }
  return {module:new WebAssembly.Module(body),declared,locals,sample,trace};
}

export function countBody({module,part,wide,mode,windows,head,callGroup},bytes,bind,ordinal) {
  const probe=countedOperations(bytes,ordinal,!!callGroup,process.env.PULMU_TRACE_LOCALS==="1");
  const cpu=directMemory(module,part,wide,mode,undefined,{dispatch:!!callGroup});
  const instance=new WebAssembly.Instance(probe.module,{env:cpu.env,pulmuLocals:probe.trace?.imports});
  const f=bind(cpu,instance);
  function replay() {
    for (const w of windows) {
      cpu.reset(w);
      const retired=f(0n,head&-4096n,cpu.epoch,0n,w.budget);
      sameState({retired,frame:cpu.frame,pages:cpu.pages},w.expected,"operation counters @"+w.entry);
      probe.trace?.finish(retired);
    }
    return probe.sample(instance);
  }
  const run=()=>({locals:probe.locals,declared:probe.declared,cold:replay(),warm:replay()});
  return cpu.scope?cpu.scope(run):run();
}
