// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {assemble} from "../pulmu/bench/cycle.mjs";
import {nameEntry} from "./sample-pulmu-v8.mjs";
import {countedOperations} from "./pulmu-cycle-ops.mjs";
import {disassembly,attachTicks,classify,directSites} from "./report-pulmu-v8.mjs";

test("diagnostic names preserve module behavior and follow the exported function index",()=>{
  const bytes=assemble('(module (func $aux) (func (export "f") (result i32) i32.const 5))');
  const before=Buffer.from(bytes);
  const {index,wasm}=nameEntry(bytes,"pulmuCycle_named");
  assert.equal(index,1);
  assert(bytes.equals(before));
  const m=new WebAssembly.Module(wasm);
  assert.equal(new WebAssembly.Instance(m).exports.f(),5);
  assert.equal(WebAssembly.Module.customSections(m,"name").length,1);
  assert.throws(()=>nameEntry(bytes,"/bad"),/Invalid benchmark/);
  assert.throws(()=>nameEntry(bytes.subarray(0,12),"f"),/Truncated/);
  assert.throws(()=>nameEntry(assemble('(module (func (export "g")))'),"f"),/export f/);
});

test("V8 selection follows the requested call site on either side of a shared leaf",()=>{
  const body=assemble(`(module
    (func $leaf) (func $helper) (func $a call $leaf) (func $afterA)
    (func $b call $leaf) (func $afterB) (func (export "f") call $b))`);
  const bytes=Buffer.concat([body,Buffer.from([0,16,11]),Buffer.from("pulmu:calls"),Buffer.from([1,4,2,0])]);
  for(const policy of [5,6,7,8,9,10,11,12,13,14,255]) {
    const typed=Buffer.from(bytes);
    typed[typed.length-3]=policy;
    if(policy===255)assert.throws(()=>nameEntry(typed,"x","caller",1),/one uninstrumented/);
    else assert.equal(nameEntry(typed,"x","caller",1).index,4);
  }
  for(const i of [0,1]) {
    assert.equal(nameEntry(bytes,"x","callee",i).index,0);
    assert.equal(nameEntry(bytes,"x","caller",i).index,2+2*i);
    assert.equal(nameEntry(bytes,"x","consumer",i).index,3+2*i);
    assert.equal(nameEntry(bytes,"x","wrapper",i).index,6);
  }
  assert.throws(()=>nameEntry(bytes,"x","outer",1),/one uninstrumented/);
  const chain=Buffer.from(bytes);
  chain.set([4,5,2,0],chain.length-4);
  for(const [role,index] of [["callee",0],["caller",2],["consumer",3],["outer",4],["tail",5],["wrapper",6]])
    assert.equal(nameEntry(chain,"x",role).index,index);
  assert.throws(()=>nameEntry(chain,"x","caller",0),/one uninstrumented/);
  for(const binding of [undefined,-1,0.5,2])
    assert.throws(()=>nameEntry(bytes,"x","caller",binding),/one uninstrumented/);
});

test("V8 selects one caller pair for guarded targets and rejects malformed prediction tables",()=>{
  const body=assemble(`(module
    (func $leaf) (func $helper) (func $sender call $leaf) (func $after)
    (func (export "f") call $sender))`);
  const group=(version,n,sites=1,counters=0,policy=3)=>Buffer.concat([
    body,Buffer.from([0,16+8*n,11]),Buffer.from("pulmu:calls"),
    Buffer.from([version,policy,sites,counters]),Buffer.alloc(8*n),
  ]);
  for(const [version,n] of [[5,3],[6,4]]) {
    const bytes=group(version,n);
    for(const [role,index] of [["callee",0],["caller",2],["consumer",3],["wrapper",4]]) {
      const actual=nameEntry(bytes,"pulmuCycle_guarded",role);
      assert.equal(actual.index,index);
      assert(WebAssembly.validate(actual.wasm));
    }
    assert.throws(()=>nameEntry(bytes,"x","caller",1),/one uninstrumented/);
    for(const corrupt of [group(version,0),group(version,n-1),group(version,n+1),
      group(version,n,2),group(version,n,1,2),group(1,n),group(7,n),
      group(version,n,1,0,6),group(6,4,1,0,2)])
      assert.throws(()=>nameEntry(corrupt,"x","caller"),/one uninstrumented/);
  }
});

test("private role counts follow the call receipt through helpers and a public wrapper",()=>{
  const body=assemble(`(module
    (import "env" "inc" (func $inc (param i32) (result i32)))
    (func $callee (result i32) i32.const 5 call $inc)
    (func $helper)
    (func $caller (result i32) call $callee call $consumer)
    (func $consumer (param i32) (result i32) local.get 0 call $inc)
    (func (export "f") (result i32) call $caller))`);
  const bytes=Buffer.concat([body,Buffer.from([0,16,11]),Buffer.from("pulmu:calls"),Buffer.from([1,4,1,0])]);
  const env={inc:x=>x+1};
  for(const [role,i,calls,imports] of [["callee",1,0,1],["caller",3,2,0],["consumer",4,0,1],["wrapper",5,1,0]]) {
    const {index,ordinal,wasm}=nameEntry(bytes,"pulmuCycle_test",role);
    assert.equal(index,i);
    assert.equal(ordinal,i-1);
    assert.equal(new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}).exports.f(),7);
    const probe=countedOperations(bytes,ordinal);
    const instance=new WebAssembly.Instance(probe.module,{env});
    assert.equal(instance.exports.f(),7);
    const {entry}=probe.sample(instance);
    assert.equal(entry.localCalls??0,calls);
    assert.equal(entry.adapter??0,imports);
  }
  assert.throws(()=>nameEntry(body,"x","callee"),/one uninstrumented/);
  assert.throws(()=>nameEntry(bytes,"x","unknown"),/one uninstrumented/);
  bytes[bytes.length-1]=2;
  assert.throws(()=>nameEntry(bytes,"x","caller"),/one uninstrumented/);
  bytes[bytes.length-1]=0;
  bytes[bytes.length-2]=2;
  assert.throws(()=>nameEntry(bytes,"x","consumer"),/one uninstrumented/);
  bytes[bytes.length-4]=3;
  assert.equal(nameEntry(bytes,"x","consumer").index,4);
  bytes[bytes.length-2]=5;
  assert.throws(()=>nameEntry(bytes,"x","caller"),/one uninstrumented/);
});

test("Memory64 probes distinguish a frame slot from a guest access at the same displacement",()=>{
  const bytes=assemble(`(module (memory i64 1)
    (func (export "f") (param i64) (result i64)
      local.get 0 i64.const 91 i64.store offset=32
      local.get 0 i64.load offset=32))`);
  const probe=countedOperations(bytes,0,true);
  const instance=new WebAssembly.Instance(probe.module);
  for(const base of [0n,4096n])assert.equal(instance.exports.f(base),91n);
  const {loads,stores,frameLoads,frameStores}=probe.sample(instance).entry;
  assert.deepEqual([loads,stores,frameLoads,frameStores],[2,2,1,1]);
  assert.throws(()=>instance.exports.f(-16n),WebAssembly.RuntimeError);
  assert.equal(probe.sample(instance).entry.frameStores,0);
});

test("a private call requires a local target and an internal relocation at the same source",()=>{
  const wasm=assemble('(module (func $leaf) (func (export "f") call $leaf))');
  const code=`--- WebAssembly code ---
name: pulmuCycle_site
index: 1
compiler: TurboFan
Instructions (size = 8)
0000000000012000     0  50            push rax
0000000000012001     1  e800000000    call 0000000000013000
0000000000012006     6  c3            retl

Source positions:
 pc offset position
 0 1

RelocInfo (size = 1)
0000000000012002  internal wasm call
--- End code ---`;
  const read=src=>directSites(wasm,1,disassembly(src,"pulmuCycle_site",1)[0]);
  assert.deepEqual(read(code),[{source:1,target:0,offset:1,stackReads:0,stackWrites:0,registerMoves:0,savedReloads:[],pushes:1,setup:1}]);
  assert.deepEqual(read(code.replace("internal wasm call","wasm stub call")),[]);
  assert.deepEqual(read(code.replace(" 0 1"," 0 1\n 1 0")),[]);
});

test("direct call setup pairs only fresh full-width saves with their own straight-line reload",()=>{
  const wasm=assemble('(module (func $leaf) (func (export "f") call $leaf))');
  const code=`--- WebAssembly code ---
name: pulmuCycle_args
index: 1
compiler: TurboFan
Instructions (size = 48)
0000000000012000     0  488945f8      movq [rbp-0x8],rax
0000000000012004     4  48895de0      movq [rbp-0x20],rbx
0000000000012008     8  4889f0        movq rax,rsi
000000000001200b     b  ff75d8        push [rbp-0x28]
000000000001200e     e  e800000000    call 0000000000013000
0000000000012013    13  488b45f8      movq rax,[rbp-0x8]
0000000000012017    17  488b4de0      movq rcx,[rbp-0x20]
000000000001201b    1b  488b5de0      movq rbx,[rbp-0x20]
000000000001201f    1f  c3            retl

Source positions:
 pc offset position
 0 0
 4 1

RelocInfo (size = 1)
000000000001200f  internal wasm call
--- End code ---`;
  const read=src=>directSites(wasm,1,disassembly(src,"pulmuCycle_args",1)[0])[0];
  assert.deepEqual(read(code),{source:1,target:0,offset:14,stackReads:1,stackWrites:1,
    registerMoves:1,savedReloads:[{slot:32,save:4,from:"rbx",reload:23,to:"rcx"}],pushes:1,setup:3});
  for (const variant of [
    code.replace("movq rax,[rbp-0x8]","movl [rbp-0x1c],rax"),
    code.replace(" 4 1\n"," 4 1\n 17 3\n"),
    code.replace("movq [rbp-0x20],rbx","movl [rbp-0x20],rbx"),
    code.replace("movq rax,[rbp-0x8]","jnz 000000000001201f  <+0x1f>"),
  ])assert.deepEqual(read(variant).savedReloads,[]);
});

test("binary32 range counters distinguish normal checks and count only the executed arm",()=>{
  const guard=(base,width,mask=0x7fffffff)=>`
    local.get 0 i64.const ${mask} i64.and local.tee 2
    i64.const ${base} i64.sub i64.const ${width} i64.ge_u`;
  const leaf=abs=>`
    local.get 0 i32.wrap_i64 f32.reinterpret_i32 ${abs} i32.reinterpret_f32 local.tee 3
    i32.const 796917760 i32.sub i32.const 469762048 i32.gt_u`;
  const bytes=assemble(`(module
    (func (export "f") (param i64 i32) (result i32) (local i64 i32)
      ${leaf("")} drop
      ${guard(0x800000,0x7f000000,0xffffffff)} drop
      ${guard(0x800000,0x7f000000)} drop
      local.get 0 i64.const 2147483647 i64.and local.tee 2
      i64.const 796917760 i64.sub i64.const 469762048 i64.gt_u drop
      local.get 1
      if (result i32)
        ${leaf("f32.abs")} drop
        ${guard(0x800001,0x7effffff)}
      else
        ${guard(0x3f800000,0x800000)}
      end))`);
  const probe=countedOperations(bytes),body=new WebAssembly.Instance(probe.module);
  const counts=({f32NormalChecks:n,f32RangeChecks:r,f32ProductChecks:p,f32LeafInputs:l})=>[n,r,p,l];
  assert.deepEqual(counts(probe.declared.entry),[1,1,1,2]);
  assert.equal(body.exports.f(0xbf800000n,0),0);
  assert.deepEqual(counts(probe.sample(body).entry),[1,1,0,1]);
  assert.equal(body.exports.f(0x00800000n,1),1);
  assert.deepEqual(counts(probe.sample(body).entry),[1,0,1,2]);
});

test("a paired baseline can keep its second export and count only the selected branch",()=>{
  const bytes=assemble(`(module
    (func $helper (result i32) i32.const 5)
    (func (export "j") (result i32) call $helper)
    (func (export "f") (param i32) (result i32) (local i64)
      local.get 0
      if (result i32)
        call $helper
      else
        i64.const 7
        i32.wrap_i64
      end))`);
  const {index,wasm}=nameEntry(bytes,"pulmuCycle_tier1_2");
  assert.equal(index,2);
  assert.equal(new WebAssembly.Instance(new WebAssembly.Module(wasm)).exports.j(),5);
  const probe=countedOperations(bytes);
  assert.deepEqual(probe.locals,{i64:1});
  assert.equal(probe.declared.entry.localCalls,1);
  assert.equal(probe.declared.helpers.localCalls,1);
  const body=new WebAssembly.Instance(probe.module);
  assert.equal(body.exports.f(0),7);
  assert.deepEqual(probe.sample(body),{
    entry:{localOps:1,conditional:1,localCalls:0,widthChanges:1},helpers:{localCalls:0},
  });
  assert.equal(body.exports.f(1),5);
  assert.deepEqual(probe.sample(body),{
    entry:{localOps:1,conditional:1,localCalls:1,widthChanges:0},helpers:{localCalls:0},
  });
});

test("executed local lifetimes distinguish arm copies and reset between snapshots",()=>{
  const bytes=assemble(`(module
    (func $add (param i32 i32) (result i32) local.get 0 local.get 1 i32.add)
    (func (export "f") (param i32) (result i32) (local i32 i32 f64)
      local.get 0
      if
        local.get 0 local.set 1
      else
        i32.const 7 local.tee 1 drop
      end
      i32.const 3 local.set 2
      local.get 1 local.get 2 call $add))`);
  const p=countedOperations(bytes,undefined,false,true);
  const instance=new WebAssembly.Instance(p.module,{pulmuLocals:p.trace.imports});
  for (const x of [5,0]) {
    assert.equal(instance.exports.f(x),(x||7)+3);
    p.trace.finish(4n);
  }
  const {entry,live}=p.sample(instance);
  assert.equal(entry.localOps,11);
  assert.deepEqual(live,{paths:[{retired:"4",windows:2,skipped:0,ops:11,
    peak:2,peakWithParams:2,peakByType:{i32:2},copies:1}],
    joinSites:1,joinReads:2,viaCopy:1});
  instance.exports.f(0);
  p.trace.finish(4n);
  assert.equal(p.sample(instance).live.joinSites,0);
  assert.deepEqual(p.sample(instance).live.paths,[]);
});

test("local liveness includes loop-carried operands and isolates multiple activations",()=>{
  const bytes=assemble(`(module
    (func $acc (param i32) (result i64) (local i64)
      loop
        local.get 1 i64.const 5 i64.add local.set 1
        local.get 0 i32.const 1 i32.sub local.tee 0 br_if 0
      end
      local.get 1)
    (func (export "f") (param i32) (result i64)
      local.get 0 call $acc))`);
  const p=countedOperations(bytes,0,false,true);
  const instance=new WebAssembly.Instance(p.module,{pulmuLocals:p.trace.imports});
  assert.equal(instance.exports.f(3),15n);
  assert.throws(()=>p.sample(instance),/Unfinished local trace/);
  p.trace.finish(3n);
  assert.equal(instance.exports.f(1),5n);
  assert.equal(instance.exports.f(2),10n);
  p.trace.finish(9n);
  const {paths,joinSites}=p.sample(instance).live;
  assert.deepEqual(paths[0],{retired:"3",windows:1,skipped:0,ops:13,
    peak:1,peakWithParams:2,peakByType:{i64:1},copies:0});
  assert.equal(joinSites,2);
  assert.equal(paths[1].skipped,1);
  assert.equal(paths[1].ops,0);
});

test("V8 coverage associates flat PC hits only with the active named compilation",async()=>{
  const source=`--- WebAssembly code ---
name: pulmuCycle_demo
index: 3
kind: wasm function
compiler: TurboFan
Instructions (size = 24)
0000000000012000     0  488945f8         REX.W movq [rbp-0x8],rax
0000000000012004     4  488b4df8         REX.W movq rcx,[rbp-0x8]
0000000000012008     8  8bc9             movl rcx,rcx
000000000001200A     a  7507             jnz 0000000000012013  <+0x13>
000000000001200C     c  41ff14c2         call [r10+rax*8]
0000000000012010    10  894803           movl [rax+0x3],rcx
0000000000012013    13  c3               retl

Protected instructions:
 pc offset
        10

Source positions:
 pc offset  position
         0        15  statement
        10        31

Safepoints (stack slots = 7, entries = 0, byte size = 0)
--- End code ---`;
  const [t]=disassembly(source,"pulmuCycle_demo",3);
  assert.equal(t.slots,7);
  assert.deepEqual(t.rows.map(r=>r.wasm),[15,undefined,undefined,undefined,undefined,31,undefined]);
  const helpers=await attachTicks([t],[
    "tick,0x12000,0,0,0x0,0",
    "code-creation,JS,5,125,0x12000,24,pulmuCycle_demo,0,*",
    "tick,0x12007,1,0,0x0,0",
    "tick,0x12003,2,0,0x0,0",
    "code-creation,JS,5,126,0x22000,48,pulmuCycle_demo_aux4,0,*",
    "tick,0x22003,3,0,0x0,0,0x1200c",
    "code-delete,0x22000",
    "tick,0x22003,4,0,0x0,0,0x1200c",
    "code-creation,JS,5,127,0x12000,24,reused,0,*",
    "tick,0x1200c,4,0,0x0,0",
  ]);
  assert.deepEqual(helpers,[{label:"pulmuCycle_demo",index:4,optimized:true,samples:1}]);
  const {samples,conditional,selfMoves32,stackReads,stackWrites,readWrittenSlots}=classify(t.blocks[0].ops);
  assert.deepEqual([samples,conditional,selfMoves32,stackReads,stackWrites,readWrittenSlots],[2,1,1,1,1,1]);
  assert.equal(t.blocks.length,3);
  assert.equal(classify(t.blocks[1].ops).samples,0);
  assert.equal(classify(t.rows).indirectCalls,1);
  assert.equal(classify(t.rows).protectedAccess,1);
  assert.throws(()=>disassembly(source,"pulmuCycle_demo",4),/index/);
  assert.throws(()=>disassembly(source,"unknown",3),/No V8/);
  assert.throws(()=>disassembly(source.replace("12004","12005"),"pulmuCycle_demo",3),/address/);
});
