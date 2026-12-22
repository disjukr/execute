import assert from "node:assert/strict";
import test from "node:test";
import { base, compare, compile, hex, oracle, regs, reset } from "./pulmu-harness.mjs";

const optimized = {tier:"tier2", measure:true};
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
