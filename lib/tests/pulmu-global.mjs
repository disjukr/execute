// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { base, compare, compile, hex, oracle, regs, reset } from "./pulmu-harness.mjs";

const optimized = {tier:"tier2", measure:true};
const nested = hex("41ba02000000 ba02000000 488d448908 4801c3 ffca 75f4 41ffca 75ea cc");
const diamond = value => hex("85c9 7407 b807000000 eb05 b8"+value+"000000 83f807 7506 ba2a000000 cc ba01000000 cc");

test("profile-guided fallthrough keeps both arms, joins, exact charges and RIP-relative exits", () => {
  const unequal = hex("85c9 7407 b801000000 eb05 b802000000 83c003 cc");
  const equal = hex("85c9 7406 b801000000 cc b802000000 cc");
  for (const tier of ["tier2","aot"]) {
    for (const [text,length,delta,changed] of [
      [unequal,4,0,1], [unequal,5,0,0], [unequal,2,0,0], [unequal,4,847,0],
      [equal,3,0,0], [equal,3,15,1], [equal,3,9,0], [equal,3,5,0],
    ]) {
      const layout = {length,delta};
      const baseline = compile(text,0,{tier,disable:["placement"],layout});
      const fn = compile(text,0,{tier,measure:true,layout});
      assert.equal(fn.metrics.fallthroughs,changed);
      assert.equal(Buffer.from(fn.wasm).equals(baseline.wasm),!changed);
      for (const n of [0n,1n]) for (let budget=0; budget<9; ++budget) {
        reset([99n,n],0x10ad7n);
        compare(fn,budget);
        if (budget >= 5) assert.equal(regs[0],(n ? 1n : 2n)+(text===equal ? 0n : 3n));
      }
    }
  }
  assert.equal(compile(nested,0,{...optimized,layout:{length:22,delta:29}}).metrics.fallthroughs,0);
});

test("constant propagation uses only feasible edges and preserves every exit budget", () => {
  for (const tier of ["tier2","aot"]) {
    const input = diamond("07");
    const fn = compile(input, 0, {tier, measure:true});
    const ordinary = compile(input, 0, {tier, measure:true, disable:["sccp"]});
    assert.ok(fn.metrics.constants > 0);
    assert.equal(fn.metrics.branches,1);
    assert.equal(fn.metrics.pruned,1);
    assert.equal(fn.metrics.blocks,ordinary.metrics.blocks-1);
    assert.equal(fn.span,ordinary.span);
    assert.ok(fn.wasm.length < ordinary.wasm.length);
    for (const n of [0n,1n]) for (let budget=0; budget<11; ++budget) {
      reset([9n,n,42n],0x10ad7n);
      compare(fn,budget);
      if (budget >= 7) assert.equal(regs[2],42n);
    }
  }
});

test("different predecessors and newly reachable back edges widen a constant", () => {
  const fn = compile(diamond("08"), 0, optimized);
  assert.equal(fn.metrics.branches,0);
  for (const n of [0n,1n]) {
    reset([9n,n]);
    compare(fn,7);
    assert.equal(regs[2],n ? 42n : 1n);
  }
  // The loop only takes its exit on the second visit to the header.
  const loop = compile(hex("31c0 eb00 85c0 7504 ffc0 ebf8 ba2a000000 cc"), 0, optimized);
  assert.equal(loop.metrics.branches,0);
  for (let n=0; n<=12; ++n) {
    reset([55n],0x10ad7n);
    compare(loop,n);
    if (n >= 9) assert.equal(regs[2],42n);
  }
});

test("a propagated register and flags survive a store followed by a faulting load", () => {
  const va = 0x73100000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)), 4096);
  const fn = compile(hex("b807000000 eb00 8902 83c005 488b0e cc"),0,optimized);
  assert.ok(fn.metrics.constants);
  for (const warm of [true,false]) {
    data.fill(0x88);
    reset([5n,42n,va,0n,0n,0n,0x500000000n]);
    if (warm) oracle.probe(va,1);
    else oracle.flush(va);
    compare(fn,10,warm ? 4 : 2,data);
    assert.equal(regs[16],base + (warm ? 12n : 7n));
    assert.equal(regs[0],warm ? 12n : 7n);
    assert.equal(data[0],warm ? 7 : 0x88);
  }
});

test("function value numbers reuse an expression only when both arms agree", () => {
  for (const displacement of ["20", "28"]) {
    // Each predecessor computes RCX + 4*RDX + disp in RAX. The join
    // computes RCX + 4*RDX + 32 in R8.
    const input = hex("85db 7407 488d449120 eb05 488d4491"+displacement+" 4c8d449120 cc");
    const fn = compile(input,0,optimized);
    const off = compile(input,0,{...optimized, disable:["gvn"]});
    if (displacement === "20") {
      assert.ok(fn.metrics.reused > 0);
      assert.ok(fn.wasm.length < off.wasm.length);
    }
    for (const arm of [0n,1n]) for (let budget=0; budget<=6; ++budget) {
      reset([0n,0xfffffffffffffff0n,5n,arm]);
      compare(fn,budget);
      if (budget === 6) {
        assert.equal(regs[8],36n);
        assert.equal(regs[0],displacement === "20" || arm ? 36n : 44n);
      }
    }
  }
});

test("unchanged parallel copies disappear from the normal exit and guard snapshots", () => {
  // RCX already holds RAX on entry to the second block. Reassigning
  // it is redundant even though the canonical representative is RAX.
  const input = hex("4889c1 eb00 4889c1 488b1a cc");
  const fn = compile(input,0,optimized);
  assert.ok(fn.metrics.transfers >= 2);
  assert.ok(fn.wasm.length < compile(input,0,{...optimized,disable:["gvn"]}).wasm.length);
  for (const ptr of [0n,0x73102000n]) {
    if (ptr) {
      new Uint8Array(oracle.memory.buffer,Number(oracle.page(ptr,6)),4096).fill(5);
      oracle.probe(ptr,0);
    }
    for (let budget=0; budget<=5; ++budget) {
      reset([0xfb01020304050607n,17n,ptr]);
      compare(fn,budget);
    }
    assert.equal(regs[1],0xfb01020304050607n);
    assert.equal(regs[16],base + (ptr ? 11n : 8n));
  }
  // The taken arm does not establish equality.
  const split = compile(hex("85db 7403 4889c1 4889c1 cc"),0,optimized);
  for (const branch of [0n,1n]) {
    reset([9n,3n,0n,branch]);
    compare(split,10);
    assert.equal(regs[1],9n);
  }
});

test("a computed address can survive a join while a shared load always observes a store", () => {
  const va = 0x73200000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)),4096);
  const fn = compile(hex("488b01 eb00 488911 eb00 4c8b01 cc"),0,optimized);
  for (let n=0; n<=5; ++n) {
    reset([0n,va,42n]);
    data.fill(7);
    oracle.probe(va,0);
    oracle.probe(va,1);
    compare(fn,n,undefined,data);
  }
  assert.equal(regs[0],0x0707070707070707n);
  assert.equal(regs[8],42n);
});

test("nested natural loops keep independent induction variables", () => {
  const fn = compile(nested,0,optimized);
  assert.equal(fn.metrics.loops,2);
  assert.ok(fn.metrics.hoisted >= 2);
  assert.equal(compile(nested,0,{...optimized,disable:["licm"]}).metrics.hoisted,0);
  for (let n=0; n<=32; ++n) {
    reset([0n,3n]);
    compare(fn,n);
  }
  assert.equal(regs[3],92n);
});

test("a loop preheader checks a stable mapping once but observes a new value on every lap", () => {
  // Either arm selects RCX. Each lap reads [RCX + 4*RDX + 8],
  // increments the memory value and adds the old value to RAX.
  const input = hex("4585c0 7405 4889d9 eb03 4889f1 4c8b4c9108 488344910801 4c01c8 ffcf 75ee cc");
  const fn = compile(input,0,optimized);
  assert.ok(fn.metrics.hoisted > 0);
  assert.equal(fn.metrics.hoistedProbes,1);
  const va = 0x73300000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)),4096);
  for (const arm of [0n,1n]) for (const warm of [false,true]) for (let budget=0; budget<55; ++budget) {
    reset([1n,0n,1n,va+20n,0n,0n,va+4n,6n,arm]);
    data.fill(0);
    if (warm) {
      oracle.probe(va,0);
      oracle.probe(va,1);
    } else oracle.flush(va);
    compare(fn,budget,undefined,data);
    if (warm && budget >= 34) {
      assert.equal(regs[0],16n);
      assert.equal(data[arm ? 32 : 16],6);
    }
  }
});

test("loop read guards keep exact first faults, budgets and pinned subrange users", () => {
  const va = 0x73502000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)),4096);
  const loop = "488b11 0fb65901 4801d0 ffcf 75f2 cc";
  for (const prefix of ["","4889d8 eb00"]) {
    const fn = compile(hex(prefix+loop),0,optimized);
    assert.equal(fn.metrics.hoistedProbes,1);
    assert.equal(fn.metrics.subranges,1);
    for (const at of [va,va+4088n,va+4089n,0n]) for (const warm of [true,false]) {
      for (let budget=0; budget<=30; ++budget) {
        reset([13n,at,5n,11n,0n,0n,0n,4n],0x10202n);
        data.fill(budget);
        if (warm) oracle.probe(va,0);
        else oracle.flush(va);
        compare(fn,budget,undefined,data);
      }
    }
  }
  for (const text of [
    "488b11 48ffc1 ffcf 75f6 cc", // next address changes
    "90 488b11 ffcf 75f8 cc",    // another instruction precedes the read
    "488911 ffcf 75f9 cc",       // write permissions are independent
  ]) assert.equal(compile(hex(text),0,optimized).metrics.hoistedProbes,0,text);
});

test("translation versions cover only checked subranges of the same access kind", () => {
  const va = 0x73400000n;
  const data = new Uint8Array(oracle.memory.buffer,Number(oracle.page(va,6)),4096);
  for (let i=0; i<data.length; ++i) data[i] = (i * 11) & 255;
  const input = hex("488b01 eb00 8b5104 cc");
  const fn = compile(input,0,optimized);
  const off = compile(input,0,{...optimized,disable:["memorySSA"]});
  assert.equal(fn.metrics.guards,1);
  assert.equal(fn.metrics.subranges,1);
  assert.ok(fn.wasm.length < off.wasm.length);
  for (const delta of [0,8,4088,4089,4092,4095]) {
    reset([0n,va+BigInt(delta)]);
    oracle.probe(va,0);
    compare(fn,3,delta <= 4088 ? 3 : 0,data);
  }
  const wider = compile(hex("8b01 eb00 488b11 cc"),0,optimized);
  assert.equal(wider.metrics.guards,0);
  reset([0n,va+4092n]);
  oracle.probe(va,0);
  compare(wider,3,2,data);
  const write = compile(hex("488b01 eb00 488911 cc"),0,optimized);
  assert.equal(write.metrics.guards,0);
  const ro = 0x73500000n;
  oracle.page(ro,2);
  oracle.probe(ro,0);
  reset([0n,ro,123n]);
  compare(write,3,2);
});

test("a batched read loop keeps each access, exact flags and every interrupt budget", () => {
  const va = 0x73602000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)),4096);
  // First load checks eight bytes. Overlapping reads use the same
  // translation. The induction variable is independent of all data.
  const input = hex("4c8b02 44024201 44024203 44024205 44024207 450fb6c0 4401c0 ffc9 75e2 cc");
  const fn = compile(input,0,optimized);
  assert.equal(fn.unrolledLoops,1);
  assert.equal(fn.metrics.hoistedProbes,1);
  assert.equal(fn.metrics.subranges,4);
  for (const disable of [["readLoops"],["licm"],["memorySSA"]])
    assert.equal(compile(input,0,{...optimized,disable}).unrolledLoops,0);
  for (const n of [0,1,2,6,7,8,17,33]) for (let budget=0; budget<190; ++budget) {
    reset([0xfffffff0n,BigInt(n),va+4088n],0xad7n);
    data.fill(budget);
    oracle.probe(va,0);
    compare(fn,budget,9*Math.min(n||Infinity,Math.floor(budget/9)),data);
  }
  reset([0n,50n,va]);
  oracle.flush(va);
  compare(fn,500,0,data);
});

test("mixed arithmetic read loops agree with kwemu through partial registers and pointer aliases", () => {
  const va = 0x73702000n;
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)),4096);
  let seed = 0x82fa02b1;
  function random() {
    seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
    return seed;
  }
  const steps = ["44024201","44024204","44034204","44034202","44334203","4c3302",
    "4c01c0","4401c0","4431c0","4d0fafc0","49c1e003","4180f007"];
  let batches = 0;
  for (let i=0; i<256; ++i) {
    const ops = Array.from({length:1+random()%6},()=>steps[random()%steps.length]);
    const body = hex("4c8b02"+ops.join("")+"4c31c0 ffc9");
    const fn = compile(Buffer.concat([body,Buffer.from([0x75,254-body.length,0xcc])]),0,optimized);
    batches += fn.unrolledLoops;
    for (let sample=0; sample<5; ++sample) {
      const offset = random()%4096;
      reset([BigInt(random())<<32n|BigInt(random()),BigInt(random()%40),va+BigInt(offset)],0xad7n);
      data.fill(random()>>>16);
      oracle.probe(va,0);
      compare(fn,random()%500,undefined,data);
    }
  }
  assert.ok(batches>200);
});

test("a translation phi requires proof on every predecessor", () => {
  const va = 0x73600000n;
  const data = new Uint8Array(oracle.memory.buffer,Number(oracle.page(va,6)),4096);
  data.fill(19);
  for (const both of [true,false]) {
    const fn = compile(hex("85db 7405 488b01 eb03 "+(both ? "488b11" : "9089ca")+" 8b7904 cc"),0,optimized);
    assert.equal(fn.metrics.memoryPhis,Number(both));
    assert.equal(fn.metrics.guards,Number(both));
    for (const arm of [0n,1n]) for (const cold of [true,false]) for (let budget=0;budget<=6;++budget) {
      reset([0n,va,0n,arm]);
      if (cold) oracle.flush(va);
      else oracle.probe(va,0);
      compare(fn,budget,undefined,data);
      if (budget === 6) assert.equal(regs[7],cold ? 0n : 0x13131313n);
    }
  }
});

test("a changing loop address cannot borrow a successful probe from an earlier lap", () => {
  const va = 0x73700000n;
  const data = new Uint8Array(oracle.memory.buffer,Number(oracle.page(va,6)),4096);
  const fn = compile(hex("488b01 eb00 4883c108 488b11 ffcf 75f5 cc"),0,optimized);
  reset([0n,va+4080n,0n,0n,0n,0n,0n,3n]);
  oracle.probe(va,0);
  compare(fn,32,7,data);
  assert.equal(regs[1],va+4096n);
});
