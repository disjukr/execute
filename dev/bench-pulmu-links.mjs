// SPDX-License-Identifier: MIT
// Measure a controlled upper bound on bypassing Pulmu's Wasm dispatcher.
// Each entry executes the AMD64 instruction LOOP rel8. All even sites
// fall through to their successor whether the counter reaches zero or not.
// The final (odd) site branches back to the start while RCX is nonzero.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {parseArgs} from "node:util";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {Compiler} from "../pulmu/runtime/js/compiler.mjs";
import {preparePulmuEntry} from "../pulmu/runtime/js/optimize.mjs";
import {bindEngine} from "../pulmu/runtime/js/engine.mjs";
import {PC, STOP} from "../pulmu/runtime/js/flat.mjs";

const {values}=parseArgs({options:{
  runtime:{type:"string"},rounds:{type:"string"},reverse:{type:"boolean"},
  jit:{type:"boolean"},verify:{type:"boolean"},help:{type:"boolean"},
}});
if(values.help) {
  console.log("node dev/bench-pulmu-links.mjs --runtime DIR [--rounds N] [--reverse] [--jit] [--verify]");
  process.exit(0);
}
const rounds=Number(values.rounds??15);
if(!values.runtime || !Number.isSafeInteger(rounds) || rounds<1)
  throw Error("Supply --runtime and a positive sample count");
const {module,sha256}=recordingCompiler(values.runtime);
const runtime=Compiler.execution(module);
const pc=0x140001000n;
const kinds=values.jit ? ["dispatch","bridge","pair","region"] :
  ["dispatch","table","direct","table-tail","tail","carry","live"];

// An ordinary entry f retires one instruction. A linked entry g has an
// exclusive predecessor. A tail call returns their combined count. The
// fourth argument is free for RCX in g because its label is implicit.
function wat(mode,front) {
  const link=front && mode!=="dispatch";
  const live=mode==="live",carry=live || mode==="carry";
  const table=mode==="table" || mode==="table-tail";
  const regular=mode==="direct" || mode==="table";
  const imports=!link ? "" : table
    ? '(import "env" "targets" (table $targets 1 funcref))'
    : '(import "env" "next" (func $next (type $entry)))';
  function body(name,paired=false) {
    const get=paired&&live?'(local.get $arg)':'(i64.load offset=8 (local.get $frame))';
    const flush=`(i64.store offset=8 (local.get $frame) (local.get $v))
        (i64.store offset=${PC*8} (local.get $frame) (local.get $to))
        (i64.store offset=${STOP*8} (local.get $frame) (i64.extend_i32_u (i64.gt_u (local.get $fuel) (i64.const 1))))`;
    const args=`(local.get $frame) (local.get $base) (local.get $epoch) ${live?'(local.get $v)':'(i64.const 0)'}
          (i64.sub (local.get $fuel) (i64.const 1))`;
    const call=regular ? "call" : "return_call";
    const invoke=table
      ? `(${call}_indirect $targets (type $entry) ${args} (i32.const 0))`
      : `(${call} $next ${args})`;
    const forward=regular ? `(return (i64.add (i64.const 1) ${invoke}))` : invoke;
    return `(func (export "${name}") (type $entry)
      (param $frame i64) (param $base i64) (param $epoch i64) (param $arg i64) (param $fuel i64) (result i64)
      (local $v i64) (local $to i64)
      (if (i64.eqz (local.get $fuel)) (then (return (i64.const 0))))
      (local.set $v (i64.sub ${get} (i64.const 1)))
      (local.set $to (select (global.get $target)
        (i64.add (global.get $pc) (i64.const 2)) (i64.ne (local.get $v) (i64.const 0))))
      ${link&&!carry?flush:''}
      ${link?`(if (i32.and (i64.gt_u (local.get $fuel) (i64.const 1))
              (i32.and (global.get $valid)
                (i64.eq (local.get $epoch) (i64.atomic.load (i64.const 2048)))))
        (then
          ${carry&&!live?'(i64.store offset=8 (local.get $frame) (local.get $v))':''}
          ${forward}))`:''}
      ${!link||carry?flush:''}
      (i64.const ${paired&&!regular?2:1}))`;
  }
  return `(module (type $entry (func (param i64 i64 i64 i64 i64) (result i64)))
    (import "env" "memory" (memory i64 1 1 shared))
    (import "env" "pc" (global $pc i64))
    (import "env" "target" (global $target i64))
    (import "env" "valid" (global $valid (mut i32)))
    ${imports}
    ${body("f")}
    ${!front&&mode!=="dispatch"?body("g",true):""})`;
}

// This wrapper is deliberately separate from the generated bodies. It
// can replace a link at a slice boundary without patching either module.
// A missed prediction returns the original result and committed state.
function bridge() {
  return `(module (type $entry (func (param i64 i64 i64 i64 i64) (result i64)))
    (import "env" "memory" (memory i64 1 1 shared))
    (import "env" "first" (func $first (type $entry)))
    (import "env" "next" (func $next (type $entry)))
    (import "env" "target" (global $target i64))
    (import "env" "valid" (global $valid (mut i32)))
    (func (export "f") (type $entry)
      (param $frame i64) (param $base i64) (param $epoch i64) (param $arg i64) (param $fuel i64)
      (result i64) (local $n i64)
      (local.set $n (call $first (local.get $frame) (local.get $base)
        (local.get $epoch) (local.get $arg) (local.get $fuel)))
      (block $done
        (br_if $done (i64.eqz (local.get $n)))
        (br_if $done (i64.ge_u (local.get $n) (local.get $fuel)))
        (br_if $done (i32.eqz (global.get $valid)))
        (br_if $done (i64.ne (i64.load offset=${STOP*8} (local.get $frame)) (i64.const 1)))
        (br_if $done (i64.ne (i64.load offset=${PC*8} (local.get $frame)) (global.get $target)))
        (br_if $done (i64.ne (local.get $epoch) (i64.atomic.load (i64.const 2048))))
        (return (i64.add (local.get $n) (call $next (local.get $frame) (local.get $base)
          (local.get $epoch) (i64.const 0) (i64.sub (local.get $fuel) (local.get $n))))))
      (local.get $n)))`;
}

// Emit the same ring through the ordinary baseline compiler. Compare
// one instruction per body, one wrapper per pair, JIT compilation of two
// instructions together and sharing locals throughout the entire ring.
function installJit(mode,n,cpu,env,valid) {
  const input=Buffer.alloc(2*n);
  for(let i=0;i<n;i++) input[2*i]=0xe2;
  input[2*n-1]=256-2*n;
  const compiler=new Compiler(module);
  const width=mode==="region"?n:mode==="pair"?2:1;
  let next,bytes=0;
  for(let i=n-width;i>=0;i-=width) {
    const offsets=Array.from({length:width},(_,j)=>2*(i+j));
    compiler.load(input,pc,true);
    const blob=compiler.compile(offsets.map(v=>pc+BigInt(v)),65536n,{
      tier:1,shared:2,paged:true,follow:false,relocate:true,deopt:true,hints:Uint32Array.from(offsets),
    });
    bytes+=blob.length;
    const body=new WebAssembly.Module(blob);
    preparePulmuEntry(body);
    const {f,j,v}=new WebAssembly.Instance(body,{env}).exports;
    const hints=new DataView(WebAssembly.Module.customSections(body,"pulmu:layout")[0]);
    const labels=new Map();
    for(let k=4;k<hints.byteLength;k+=4) labels.set(hints.getInt32(k,true),k/4);
    let run=j??f;
    if(mode==="bridge" && !(i&1)) {
      const wrapper=variant("bridge",true);
      bytes+=wrapper.length;
      const target=pc+BigInt(2*i+2);
      run=new WebAssembly.Instance(new WebAssembly.Module(wrapper),{
        env:{...env,first:f,next,valid,target},
      }).exports.f;
    }
    next=f;
    if(i===n-width) cpu.linkPage(pc,1n,run,false,false);
    for(const offset of offsets)
      cpu.markJit(pc,pc+BigInt(offset),run,0n,1,false,false,labels.get(offset)??0,run===v);
  }
  return {bodies:n/width,wrappers:mode==="bridge"?n/2:0,bytes};
}

const variants=new Map();
function variant(mode,front) {
  const key=mode+front;
  if(!variants.has(key)) {
    const bytes=execFileSync("wat2wasm",
      ["--enable-memory64","--enable-threads","--enable-tail-call","-","-o","-"],
      {input:mode==="bridge"?bridge():wat(mode,front),windowsHide:true});
    variants.set(key,bytes);
  }
  return variants.get(key);
}

function build(mode,n) {
  const memory=new WebAssembly.Memory({address:"i64",initial:1n,maximum:1n,shared:true});
  const w=new BigUint64Array(memory.buffer);
  const env={memory,epochAddress:2048n,version:()=>1n,mappingEpoch:()=>3n,codeCurrent:()=>true,page:()=>-1n};
  const cpu=bindEngine(runtime,env,{shared:2,trace:values.verify});
  const valid=new WebAssembly.Global({value:"i32",mutable:true},1);
  w[256]=1n;
  const bindings=[];
  let shape;
  if(values.jit) shape=installJit(mode,n,cpu,env,valid);
  else {
    // A table can replace one successor without rebuilding either JIT
    // body. Use the same validation and stores as the direct variants.
    const indirect=mode==="table" || mode==="table-tail";
    let next;
    for(let i=n-1;i>=0;--i) {
      const addr=pc+BigInt(2*i);
      // A distinct custom section keeps each site a separate Wasm module.
      const bytes=Buffer.concat([variant(mode,!(i&1)),Buffer.from([0,3,1,65,i])]);
      const target=pc+BigInt((2*i+2)%(2*n));
      const targets=indirect && !(i&1)
        ? new WebAssembly.Table({element:"anyfunc",initial:1}) : undefined;
      if(targets) {
        targets.set(0,next);
        bindings.push([targets,next]);
      }
      const instance=new WebAssembly.Instance(new WebAssembly.Module(bytes),
        {env:{...env,next,targets,valid,pc:addr,target}});
      const {f,g}=instance.exports;
      next=g;
      if(i===n-1) cpu.linkPage(pc,1n,f,0,0);
      cpu.markJit(pc,addr,f,0n,1,0,0,0,0);
    }
  }
  const checks=[];
  // A stale epoch must stop before crossing a link. At exactly n steps
  // the last LOOP can also fall through to the address outside the ring.
  w[PC]=pc;
  w[1]=9n;
  w[STOP]=17n;
  assert.equal(cpu.runChain(0n,0n,1n,pc),0n);
  assert.deepEqual([w[PC],w[1],w[STOP]],[pc,9n,17n]);
  if(values.verify) assert.equal(cpu.jitCounter(0),0n);
  w[STOP]=0n;
  for(const use of [0,1]) for(const epoch of [1n,2n]) {
    // Only a transition between separate bodies has an epoch check.
    if(epoch===2n && (mode==="pair" || mode==="region")) continue;
    for(const budget of new Set([1n,2n,3n,7n,4096n,BigInt(n)])) {
      const rcx=budget===BigInt(n)?budget:10000n;
      valid.value=use;
      for(const [table,target] of bindings) table.set(0,use ? target : null);
      w[1]=rcx;
      w[PC]=pc;
      w[256]=epoch;
      const before=values.verify && cpu.jitCounter(0);
      const retired=cpu.runChain(0n,budget,1n,pc);
      assert.equal(retired,epoch===1n?budget:1n);
      assert.equal(w[PC],pc+2n*(retired===rcx?retired:retired%BigInt(n)));
      assert.equal(w[1],rcx-retired);
      assert.equal(w[STOP],retired===budget?0n:1n);
      if(values.verify && budget===BigInt(n)) {
        // Distinguish real links from silently returning to dispatch.
        const calls=Number(cpu.jitCounter(0)-before);
        const merged=mode==="pair" || mode==="region";
        const linked=mode!=="dispatch" && (use || merged);
        const expected=epoch===2n || mode==="region" ? 1 : linked ? n/2 : n;
        assert.equal(calls,expected,mode+" n="+n+" valid="+use+" epoch="+epoch);
        checks.push({valid:!!use,epoch:Number(epoch),calls});
      }
    }
  }
  if(values.verify) return {kind:mode,...shape,checks};
  w[256]=1n;
  valid.value=1;
  const fuel=BigInt(256-256%n)*32n;
  function run(iters) {
    w[1]=0n;
    let retired;
    const start=performance.now();
    for(let k=0;k<iters;k++) {
      w[PC]=pc;
      retired=cpu.runChain(0n,fuel,1n,pc);
    }
    const ns=(performance.now()-start)*1e6/iters/Number(fuel);
    assert.equal(w[1],BigInt.asUintN(64,-fuel*BigInt(iters)));
    assert.equal(w[PC],pc);
    assert.equal(w[STOP],0n);
    assert.equal(retired,fuel);
    return ns;
  }
  run.shape=shape;
  return run;
}

function median(series) {
  const v=series.toSorted((a,b)=>a-b);
  return (v[(v.length-1)>>1]+v[v.length>>1])/2;
}
const sizes=[2,8,16,40,64];
if(values.reverse) sizes.reverse();
const results=[];
for(const n of sizes) {
  const funcs=kinds.map(k=>build(k,n)),times=kinds.map(()=>[]);
  if(values.verify) {
    results.push({sites:n,modes:funcs});
    continue;
  }
  for(let i=0;i<4;i++) for(const fn of funcs) fn(48);
  for(let j=0;j<rounds;j++) for(let k=0;k<funcs.length;k++) {
    const i=(j+Number(!!values.reverse))&1?funcs.length-1-k:k;
    times[i].push(funcs[i](64));
  }
  results.push({sites:n,modes:times.map((samples,i)=>{
    const ns=median(samples);
    return {kind:kinds[i],...funcs[i].shape,ns,mad:median(samples.map(s=>Math.abs(s-ns))),
      ratio:median(samples.map((s,j)=>s/times[0][j])),
      faster:samples.filter((s,j)=>s<times[0][j]).length,samples};
  })});
}
console.log(JSON.stringify({jit:!!values.jit,verify:!!values.verify,node:process.version,v8:process.versions.v8,sha256,rounds,results},null,2));
