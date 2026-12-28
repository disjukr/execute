// SPDX-License-Identifier: MIT
// Separate publishing state at every backedge from leaving the execution
// engine, and from exhausting a budget in the middle of a guest block.
import {PC,STOP} from "../runtime/js/flat.mjs";
import {bind,sameState} from "./replay.mjs";
import {assemble,directMemory} from "./cycle.mjs";

function check(ok,message) {
  if (!ok) throw Error(message);
}

// The lengths are budgets only. Check the actual destination, completed
// instruction count and stop code before making the next call. The
// driver occupies the unused upper half of replay memory's metadata page.
function publish(context,binding,each) {
  const {module,part,wide,mode}=context;
  const {base,pc}=binding;
  const data=directMemory(module,part,wide,mode);
  const {env,epoch,maximum}=data;
  const driver=new WebAssembly.Module(assemble(`(module
    (import "env" "memory" (memory i64 1 ${maximum} shared))
    (import "env" "body" (func $body (param i64 i64 i64 i64 i64) (result i64)))
    (func (export "run") (param $epoch i64) (param $total i64) (result i64)
      (local $completed i64) (local $index i64) (local $budget i64)
      (loop $again
        (local.set $budget ${each?"(i64.load16_u offset=32768 (local.get $index))":"(local.get $total)"})
        (if (i64.ne (local.get $budget)
              (call $body (i64.const 0) (i64.const ${base}) (local.get $epoch) (i64.const 0) (local.get $budget)))
          (then unreachable))
        (if (i64.ne (i64.load offset=${8*PC} (i64.const 0)) (i64.const ${pc})) (then unreachable))
        (if (i64.ne (i64.const 0) (i64.load offset=${8*STOP} (i64.const 0))) (then unreachable))
        (local.set $completed (i64.add (local.get $completed) (local.get $budget)))
        (local.set $index (i64.add (local.get $index) (i64.const 2)))
        (br_if $again (i64.lt_u (local.get $completed) (local.get $total))))
      (local.get $completed)))`));
  const start=performance.now();
  const {f}=new WebAssembly.Instance(binding.module,{env}).exports;
  const {run}=new WebAssembly.Instance(driver,{env:{body:f,memory:env.memory}}).exports;
  const budgets=new Uint16Array(env.memory.buffer,32768,16384);
  return {...data,name:each?"publishEach":"publishOnce",installMs:performance.now()-start,
    reset(w) {
      data.reset(w);
      if (each) budgets.set(w.lengths);
    },
    run:budget=>run(epoch,budget)};
}

function schedule(window,kind) {
  if (kind==="dispatchOnce") return [window.budget];
  if (kind==="dispatchEach") return window.lengths.map(BigInt);
  return window.lengths.flatMap(n=>[1n,BigInt(n-1)]);
}

function dispatch(context,id,kind,stats) {
  const {module,part,wide,desc,mode,windows}=context;
  const plan=new Map(windows.map(w=>[w,schedule(w,kind)]));
  const start=performance.now();
  const timed=bind(module,part,wide,id,desc,false,mode);
  const preloadMs=performance.now()-start;
  let chunks;
  // Verify intermediate states independently off the timing path, then
  // repeat the same schedules without tracing. Include the intermediate
  // PC after a short-budget retry, not just the final frame.
  const proof=bind(module,part,wide,id,desc,true,mode);
  const reference=bind(module,part,wide,-1,desc,false,mode);
  for (const [window,steps] of plan) {
    const run=proof.cursor(window,window.entry);
    const next=reference.cursor(window,window.entry);
    let end=window.entry;
    for (const n of steps) {
      end+=Number(n);
      sameState(run(end),next(end),kind+" #"+end);
    }
    check(end===window.end,"Incomplete publication schedule");
  }
  const {calls,jit,tier2,repairs,misses,shortBudget}=proof.metrics();
  stats[kind]={calls,jit,tier2,repairs,misses,shortBudget,stops:[...plan.values()].reduce((s,v)=>s+v.length,0)};
  const {cycle,work}=timed;
  return {...cycle,name:kind,work,preloadMs,
    reset(w) {
      cycle.reset(w);
      chunks=plan.get(w);
    },
    run() {
      let n=0n;
      for (let i=0;i<chunks.length;i++) n+=cycle.run(chunks[i]);
      return n;
    }};
}

export function boundaries(context) {
  check(context.windows.every(w=>w.lengths.length<=16384 && w.lengths.every(n=>n>1)),
    "Expected 2+ instructions per trip, at most 16384 trips per window");
  const id=context.plan.variants[2];
  const stats={};
  const rows=[publish(context,id.bindings[0],false),publish(context,id.bindings[0],true)];
  for (const kind of ["dispatchOnce","dispatchEach","dispatchSplit"])
    rows.push(()=>dispatch(context,id,kind,stats));
  return {rows,stats};
}
