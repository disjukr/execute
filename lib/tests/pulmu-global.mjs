// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { base, compare, data, hex, load, mapData, regs, reset } from "./pulmu-corpus.mjs";

const nested = hex("41ba02000000 ba02000000 488d448908 4801c3 ffca 75f4 41ffca 75ea cc");
const diamond = value => hex("85c9 7407 b807000000 eb05 b8"+value+"000000 83f807 7506 ba2a000000 cc ba01000000 cc");

test("both fallthrough paths preserve joins and exact charges", () => {
  const unequal = hex("85c9 7407 b801000000 eb05 b802000000 83c003 cc");
  const equal = hex("85c9 7406 b801000000 cc b802000000 cc");
  for (const text of [equal,unequal]) {
    load(text);
    for (const n of [0n,1n]) for (let budget=0; budget<9; ++budget) {
      reset([99n,n],0x10ad7n);
      compare(budget);
      if (budget >= 5) assert.equal(regs[0],(n ? 1n : 2n)+(text===equal ? 0n : 3n));
    }
  }
});

test("constant propagation uses only feasible edges and preserves every exit budget", () => {
  load(diamond("07"));
  for (const n of [0n,1n]) for (let budget=0; budget<11; ++budget) {
    reset([9n,n,42n],0x10ad7n);
    compare(budget);
    if (budget >= 7) assert.equal(regs[2],42n);
  }
});

test("different predecessors and newly reachable back edges widen a constant", () => {
  load(diamond("08"));
  for (const n of [0n,1n]) {
    reset([9n,n]);
    compare(7);
    assert.equal(regs[2],n ? 42n : 1n);
  }
  // The loop only takes its exit on the second visit to the header.
  load(hex("31c0 eb00 85c0 7504 ffc0 ebf8 ba2a000000 cc"));
  for (let n=0; n<=12; ++n) {
    reset([55n],0x10ad7n);
    compare(n);
    if (n >= 9) assert.equal(regs[2],42n);
  }
});

test("a propagated register and flags survive a store followed by a faulting load", () => {
  const va = 0x73100000n;
  load(hex("b807000000 eb00 8902 83c005 488b0e cc"),0,va);
  for (const warm of [true,false]) {
    data.fill(0x88);
    reset([5n,42n,va,0n,0n,0n,0x500000000n]);
    mapData(va,warm ? 3 : 1);
    compare(10,warm ? 4 : 2);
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
    load(input);
    for (const arm of [0n,1n]) for (let budget=0; budget<=6; ++budget) {
      reset([0n,0xfffffffffffffff0n,5n,arm]);
      compare(budget);
      if (budget === 6) {
        assert.equal(regs[8],36n);
        assert.equal(regs[0],displacement === "20" || arm ? 36n : 44n);
      }
    }
  }
});

test("parallel copies preserve normal exits and guard snapshots", () => {
  // RCX already holds RAX on entry to the second block. Reassigning
  // it is redundant even though the canonical representative is RAX.
  const input = hex("4889c1 eb00 4889c1 488b1a cc");
  load(input,0,0x73102000n);
  for (const ptr of [0n,0x73102000n]) {
    if (ptr) data.fill(5);
    for (let budget=0; budget<=5; ++budget) {
      reset([0xfb01020304050607n,17n,ptr]);
      compare(budget);
    }
    assert.equal(regs[1],0xfb01020304050607n);
    assert.equal(regs[16],base + (ptr ? 12n : 8n));
  }
  // The taken arm does not establish equality.
  load(hex("85db 7403 4889c1 4889c1 cc"));
  for (const branch of [0n,1n]) {
    reset([9n,3n,0n,branch]);
    compare(10);
    assert.equal(regs[1],9n);
  }
});

test("a computed address can survive a join while a shared load always observes a store", () => {
  const va = 0x73200000n;
  load(hex("488b01 eb00 488911 eb00 4c8b01 cc"),0,va);
  for (let n=0; n<=5; ++n) {
    reset([0n,va,42n]);
    data.fill(7);
    compare(n);
  }
  assert.equal(regs[0],0x0707070707070707n);
  assert.equal(regs[8],42n);
});

test("nested natural loops keep independent induction variables", () => {
  load(nested);
  for (let n=0; n<=32; ++n) {
    reset([0n,3n]);
    compare(n);
  }
  assert.equal(regs[3],92n);
});

test("a loop observes a new value on every lap after a mapping change", () => {
  // Either arm selects RCX. Each lap reads [RCX + 4*RDX + 8],
  // increments the memory value and adds the old value to RAX.
  const input = hex("4585c0 7405 4889d9 eb03 4889f1 4c8b4c9108 488344910801 4c01c8 ffcf 75ee cc");
  const va = 0x73300000n;
  load(input,0,va);
  for (const arm of [0n,1n]) for (const warm of [false,true]) for (let budget=0; budget<55; ++budget) {
    reset([1n,0n,1n,va+20n,0n,0n,va+4n,6n,arm]);
    data.fill(0);
    if (!warm) mapData(va,3);
    compare(budget);
    if (warm && budget >= 34) {
      assert.equal(regs[0],16n);
      assert.equal(data[arm ? 32 : 16],6);
    }
  }
});

test("loop read guards keep exact first faults, budgets and pinned subrange users", () => {
  const va = 0x73502000n;
  const loop = "488b11 0fb65901 4801d0 ffcf 75f2 cc";
  for (const prefix of ["","4889d8 eb00"]) {
    load(hex(prefix+loop),0,va);
    for (const at of [va,va+4088n,va+4089n,0n]) for (const warm of [true,false]) {
      for (let budget=0; budget<=30; ++budget) {
        reset([13n,at,5n,11n,0n,0n,0n,4n],0x10202n);
        data.fill(budget);
        if (!warm) mapData(va,3);
        compare(budget);
      }
    }
  }
});

test("translation versions cover only checked subranges of the same access kind", () => {
  const va = 0x73400000n;
  for (let i=0; i<data.length; ++i) data[i] = (i * 11) & 255;
  const input = hex("488b01 eb00 8b5104 cc");
  load(input,0,va);
  for (const delta of [0,8,4088,4089,4092,4095]) {
    reset([0n,va+BigInt(delta)]);
    compare(3,delta <= 4088 ? 3 : 0);
  }
  load(hex("8b01 eb00 488b11 cc"),0,va);
  reset([0n,va+4092n]);
  compare(3,2);
  load(hex("488b01 eb00 488911 cc"),0,va);
  const ro = 0x73500000n;
  mapData(ro,1);
  reset([0n,ro,123n]);
  compare(3,2);
});

test("a batched read loop keeps each access, exact flags and every interrupt budget", () => {
  const va = 0x73602000n;
  // First load checks eight bytes. Overlapping reads use the same
  // translation. The induction variable is independent of all data.
  const input = hex("4c8b02 44024201 44024203 44024205 44024207 450fb6c0 4401c0 ffc9 75e2 cc");
  load(input,0,va);
  for (const n of [0,1,2,6,7,8,17,33]) for (let budget=0; budget<190; ++budget) {
    reset([0xfffffff0n,BigInt(n),va+4088n],0xad7n);
    data.fill(budget);
    compare(budget,Math.min(budget,n ? 9*n+1 : Infinity));
  }
  reset([0n,50n,va]);
  mapData(va,0);
  compare(500,0);
});

test("mixed arithmetic read loops agree through partial registers and pointer aliases", () => {
  const va = 0x73702000n;
  let seed = 0x82fa02b1;
  function random() {
    seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
    return seed;
  }
  const steps = ["44024201","44024204","44034204","44034202","44334203","4c3302",
    "4c01c0","4401c0","4431c0","4d0fafc0","49c1e003","4180f007"];
  for (let i=0; i<256; ++i) {
    const ops = Array.from({length:1+random()%6},()=>steps[random()%steps.length]);
    const body = hex("4c8b02"+ops.join("")+"4c31c0 ffc9");
    load(Buffer.concat([body,Buffer.from([0x75,254-body.length,0xcc])]),0,va);
    for (let sample=0; sample<5; ++sample) {
      const offset = random()%4096;
      reset([BigInt(random())<<32n|BigInt(random()),BigInt(random()%40),va+BigInt(offset)],0xad7n);
      data.fill(random()>>>16);
      compare(random()%500);
    }
  }
});

test("a translation phi requires proof on every predecessor", () => {
  const va = 0x73600000n;
  data.fill(19);
  for (const both of [true,false]) {
    load(hex("85db 7405 488b01 eb03 "+(both ? "488b11" : "9089ca")+" 8b7904 cc"),0,va);
    for (const arm of [0n,1n]) for (const cold of [true,false]) for (let budget=0;budget<=6;++budget) {
      reset([0n,va,0n,arm]);
      mapData(va,cold ? 0 : 3);
      compare(budget);
      if (budget === 6) assert.equal(regs[7],cold ? 0n : 0x13131313n);
    }
  }
});

test("a changing loop address cannot borrow a successful probe from an earlier lap", () => {
  const va = 0x73700000n;
  load(hex("488b01 eb00 4883c108 488b11 ffcf 75f5 cc"),0,va);
  reset([0n,va+4080n,0n,0n,0n,0n,0n,3n]);
  compare(32,7);
  assert.equal(regs[1],va+4096n);
});
