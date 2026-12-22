import assert from "node:assert/strict";
import test from "node:test";
import { base, compare, compile, hex, oracle, regs, reset } from "./pulmu-harness.mjs";

const optimized = {tier:"tier2", measure:true};
const nested = hex("41ba02000000 ba02000000 488d448908 4801c3 ffca 75f4 41ffca 75ea cc");
const diamond = value => hex("85c9 7407 b807000000 eb05 b8"+value+"000000 83f807 7506 ba2a000000 cc ba01000000 cc");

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

test("hoisting keeps its inputs at a branch join and rechecks a data page on every lap", () => {
  // Either arm selects RCX. Each lap reads [RCX + 4*RDX + 8],
  // increments the memory value and adds the old value to RAX.
  const input = hex("4585c0 7405 4889d9 eb03 4889f1 4c8b4c9108 488344910801 4c01c8 ffcf 75ee cc");
  const fn = compile(input,0,optimized);
  assert.ok(fn.metrics.hoisted > 0);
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
