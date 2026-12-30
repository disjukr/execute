// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {assemble} from "../pulmu/bench/cycle.mjs";
import {nameEntry} from "./sample-pulmu-v8.mjs";
import {countedOperations} from "./pulmu-cycle-ops.mjs";
import {disassembly,attachTicks,classify} from "./report-pulmu-v8.mjs";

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
