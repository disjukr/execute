// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { generator, mixedInstruction } from "./pulmu-random.mjs";
import { compare, data, hex, load, loadPages, randomVectors, regs, reset } from "./pulmu-corpus.mjs";

// Sample the boundary of the decoder as well as well-formed instructions.
// Every sample gets its own PRNG seed. Replaying a failure is independent of
// how many earlier samples the current compiler knows how to translate.
const map0f = [
  0x10,0x11,0x28,0x29,0x54,0x55,0x56,0x57,0x6e,0x6f,0x7e,0x7f,0xd6,0xdb,
  0xdf,0xef,0xeb,0xb6,0xb7,0xbe,0xbf,0x40,0x4a,0x47,0xaf,0x96,
];
function candidate(byte) {
  const bytes = [];
  const flags = byte();
  if (flags & 2) bytes.push(flags & 8 ? 0x65 : 0x64);
  if (flags & 16) bytes.push(0x67);
  const extended = flags < 103;
  if (extended) {
    const prefix = [0x66,0xf2,0xf3,0x66,0,0,0,0][byte() & 7];
    if (prefix) bytes.push(prefix);
  } else if (flags & 4) bytes.push(0x66);
  if (flags & 32) bytes.push(0x40 | (byte() & 15));
  if (extended) bytes.push(0x0f, map0f[byte() % map0f.length]);
  else bytes.push(byte());
  bytes.push(byte() | (flags & 1 ? 0xc0 : 0));
  for (let j = 0; j < 9; j++) bytes.push(byte());
  bytes.push(0x0f,0x0b);
  return Buffer.from(bytes);
}

test("seeded AMD64 bytes preserve state and memory at the actual exit", t => {
  const from = Number(process.env.PULMU_FUZZ_SEED ?? 0x3727419);
  const count = Number(process.env.PULMU_FUZZ_CASES ?? 4096);
  assert.ok(Number.isSafeInteger(from) && from >= 0 && from <= 0xffffffff);
  assert.ok(Number.isSafeInteger(count) && count > 0);
  const va = 0x72000000n;
  let ran = 0, retired = 0;
  for (let i = 0; i < count; ++i) {
    const seed = (from + i) >>> 0;
    const {random, byte, word} = generator(seed ^ 0x5eed1234);
    const bytes = candidate(byte);
    try {
      load(bytes,0,va);
      let instructions = 0;
      for (const pointers of [false,true]) {
        reset(Array.from({length:16},word), BigInt(0x202 | (random() & 0x108d5)));
        randomVectors(word);
        if (pointers) {
          const mask = seed & 1 ? 0xf0 : 0xff;
          for (let j = 0; j < 16; ++j) regs[j] = va + 0x600n + BigInt(byte() & mask);
        }
        regs[4] = va + 2048n;
        regs[24] = 16n;
        regs[25] = 32n;
        data.fill(byte());
        instructions += compare(32);
      }
      if (instructions) ++ran;
      retired += instructions;
    } catch (cause) {
      throw Error("PULMU_FUZZ_SEED=" + seed + " PULMU_FUZZ_CASES=1, bytes " + bytes.toString("hex"), {cause});
    }
  }
  t.diagnostic(count + " samples, " + ran + " executed, " + retired + " retired");
  if (count >= 4096) assert.ok(ran > count / 3, "too few samples reached guest execution");
});

function mixedFunction(byte, pick) {
  const blocks = 3 + byte() % 9;
  const buf = [], starts = [], edges = [];
  for (let i = 0; i < blocks; ++i) {
    starts.push(buf.length);
    const count = 1 + byte() % 9;
    for (let j = 0; j < count; ++j) buf.push(...mixedInstruction(byte, pick));
    if (i === blocks - 1) buf.push(0x48,0x8b,0x06,0xcc); // exit before the unmapped [rsi] load
    else {
      buf.push(0x0f, 0x80 + (byte() & 15), 0,0,0,0);
      edges.push([buf.length, byte() % blocks]);
    }
  }
  const bytes = Buffer.from(buf);
  for (const [next, to] of edges) bytes.writeInt32LE(starts[to] - next, next - 4);
  return {bytes, offset:pick([0, starts[byte() % (blocks - 1)]])};
}

test("seeded branches interleave integer and XMM updates, aliasing stores and cold guards", t => {
  const from = Number(process.env.PULMU_MIXED_SEED ?? 0);
  const count = Number(process.env.PULMU_MIXED_CASES ?? 256);
  assert.ok(Number.isSafeInteger(from) && from >= 0 && from <= 0xffffffff);
  assert.ok(Number.isSafeInteger(count) && count > 0);
  const va = 0x73000000n;
  let retired = 0, interior = 0;
  for (let i = 0; i < count; ++i) {
    const seed = (from + i) >>> 0;
    const {random, byte, word, pick} = generator(seed ^ 0xa19715fc);
    const {bytes, offset} = mixedFunction(byte, pick);
    try {
      load(bytes,offset,va);
      if (offset) ++interior;
      for (let k = 0; k < 4; ++k) {
        reset(Array.from({length:16},word), BigInt(0x202 | (random() & 0x108d5)));
        regs[6] = 0x5f0000000n;
        regs[7] = va + BigInt(pick([512,513,4090,1]));
        randomVectors(word);
        data.fill(byte());
        if (k===3) load(bytes,offset,va);
        retired += compare(pick([15,62,63,64,65,128,255]));
      }
    } catch (cause) {
      throw Error("PULMU_MIXED_SEED=" + seed + " PULMU_MIXED_CASES=1, offset " + offset, {cause});
    }
  }
  t.diagnostic(count + " functions, " + interior + " with interior entries, " + retired + " retired");
  if (count >= 256) assert.ok(interior && retired > count, "too few mixed paths executed");
});

function branch(bytes, at, to) {
  const encoded = hex(bytes + " 00000000");
  encoded.writeInt32LE(to - (at + encoded.length), encoded.length - 4);
  return encoded;
}

test("seeded open and cyclic cross-page paths preserve state at guarded prefixes", t => {
  const stackVA=0x75000000n, other=0x11000;
  const from = Number(process.env.PULMU_CYCLE_SEED ?? 0);
  const count = Number(process.env.PULMU_CYCLE_CASES ?? 256);
  assert.ok(Number.isSafeInteger(from) && from >= 0 && from <= 0xffffffff);
  assert.ok(Number.isSafeInteger(count) && count > 0);
  const offsets = [0x80,other+0x1f0,0x600,other+0x910];
  let retired = 0;
  for (let i=0; i<count; ++i) {
    const seed = (from + i) >>> 0;
    const {random,byte,word,pick} = generator(seed ^ 0x9bafec1);
    const size = 2 + byte()%3;
    const parts = [];
    for (let j=0; j<size; ++j) {
      const n = 1 + byte()%47;
      const body = Buffer.from(Array.from({length:n},() => mixedInstruction(byte,pick)).flat());
      const start = offsets[j];
      const op = j === size-1 && !(seed & 1) ? "0f8"+(byte() & 15).toString(16) : "e9";
      const edge = branch(op,start+body.length,offsets[(j+1)%size]);
      parts.push([start,Buffer.concat([body,edge]),n+1]);
    }
    try {
      loadPages(parts,offsets[0],stackVA);
      const lap=parts.reduce((sum,[,,n])=>sum+n,0);
      for (let state=0; state<5; ++state) {
        reset(Array.from({length:16},word),BigInt(0x202 | (random() & 0x108d5)));
        regs[6] = 0x5f0000000n;
        regs[7] = stackVA + BigInt(pick([512,512,513,4000,4087,1]));
        randomVectors(word);
        data.fill(byte());
        if (state===4) loadPages(parts,offsets[0],stackVA);
        const budget = pick([63,64,65,127,128,129,430,630,1001]);
        const before=regs.slice(), input=Buffer.from(data);
        retired+=compare(lap);
        regs.set(before);
        input.copy(data);
        retired+=compare(budget);
      }
    } catch (cause) {
      throw Error("PULMU_CYCLE_SEED="+seed+" PULMU_CYCLE_CASES=1",{cause});
    }
  }
  t.diagnostic(count+" paired paths, "+retired+" retired instructions");
});
