import assert from "node:assert/strict";
import test from "node:test";
import { compare, compile, oracle, regs, reset, tryCompile } from "./pulmu-harness.mjs";

function generator(seed) {
  let state = Math.imul(seed, 0x9e3779b9);
  const random = () => state = (Math.imul(1664525,state) + 1013904223) >>> 0;
  const byte = () => random() >>> 24;
  const word = () => (BigInt(random()) << 32n) | BigInt(random());
  const pick = values => values[byte() % values.length];
  return {random, byte, word, pick};
}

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
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)), 4096);
  const vectors = new BigUint64Array(regs.buffer,regs.byteOffset + oracle.ymmOffset(),64);
  let translated = 0, ran = 0, retired = 0;
  for (let i = 0; i < count; ++i) {
    const seed = (from + i) >>> 0;
    const {random, byte, word} = generator(seed ^ 0x5eed1234);
    const bytes = candidate(byte);
    try {
      const fn = tryCompile(bytes);
      if (!fn) continue;
      ++translated;
      let instructions = 0;
      for (const pointers of [false,true]) {
        reset(Array.from({length:16},word), BigInt(0x202 | (random() & 0x108d5)));
        for (let j = 0; j < vectors.length; ++j) vectors[j] = word();
        if (pointers) {
          const mask = seed & 1 ? 0xf0 : 0xff;
          for (let j = 0; j < 16; ++j) regs[j] = va + 0x600n + BigInt(byte() & mask);
        }
        regs[4] = va + 2048n;
        regs[19] = 16n;
        regs[20] = 32n;
        data.fill(byte());
        oracle.probe(va,0);
        oracle.probe(va,1);
        instructions += compare(fn,32,undefined,data);
      }
      if (instructions) ++ran;
      retired += instructions;
    } catch (cause) {
      throw Error("PULMU_FUZZ_SEED=" + seed + " PULMU_FUZZ_CASES=1, bytes " + bytes.toString("hex"), {cause});
    }
  }
  t.diagnostic(count + " samples, " + translated + " translated, " + ran + " executed, " + retired + " retired");
  if (count >= 4096) assert.ok(ran > count / 3, "too few samples reached guest execution");
});

// Longer paths exercise values shared by branches, flag computations and
// guard recovery. Restrict most operands to the same four registers and
// a small set of overlapping memory addresses to force aliases.
function mixedInstruction(byte, pick) {
  const op = byte() % 21, reg = byte() & 3, rm = byte() & 3;
  const pair = 0xc0 | reg << 3 | rm;
  const mem = 0x47 | reg << 3; // [rdi + disp8]
  const disp = pick([0,-8,-1,1,4,8,16,48,64,byte()]);
  const prefix = pick([[],[],[0x48],[0x66]]);
  switch (op) {
    case 0: return [...prefix, 0x01 + (byte() & 3), pair];
    case 1: return [...prefix, 0x80, 0xc0 | (byte() & 63), byte()];
    case 2: return [...prefix, 0x83, 0xc0 | (byte() & 0x38) | rm, byte()];
    case 3: return [...prefix, 0x10 + (byte() & 3), mem, disp];
    case 4: return [0x0f, 0x90 + (byte() & 15), 0xc0 | (byte() & 7)];
    case 5: return [...prefix, 0x0f, 0x40 + (byte() & 15), pair];
    case 6: return [...prefix, 0x0f, pick([0xb6,0xb7,0xbe,0xbf]), mem, disp];
    case 7: return [...prefix, pick([0xc0,0xc1]), 0xc0 | (byte() & 0x38) | rm, byte()];
    case 8: return [...prefix, pick([0xd2,0xd3]), 0xc0 | (byte() & 0x38) | rm];
    case 9: return [...prefix, 0xf7, 0xe0 | (byte() & 8) | rm];
    case 10: return [...prefix, 0x6b, pair, byte()];
    case 11: return [...prefix, 0x28 + (byte() & 3), pair];
    case 12: return [0x66, 0x0f, pick([0xef,0xdf,0xeb,0xdb]), pair];
    case 13: return [0xf3, 0x0f, pick([0x6f,0x7f]), mem, disp];
    case 14: return [0x66, 0x48, 0x0f, pick([0x6e,0x7e]), pair];
    case 15: return [0xf2, 0x0f, pick([0x10,0x11]), mem, disp];
    case 16: return [0x0f, pick([0x10,0x11]), pair];
    case 17: return [0x86, 0xc0 | (byte() & 63)];
    case 18: return [0x48, 0x8d, mem, disp];
    case 19: return [...prefix, 0x88 + (byte() & 3), mem, disp];
    default: return [...prefix, pick([0,1,0x29,0x31,0x38,0x39,0x84,0x85]), mem, disp];
  }
}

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
  const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(va,6)), 4096);
  const vectors = new BigUint64Array(regs.buffer,regs.byteOffset + oracle.ymmOffset(),64);
  let retired = 0, backward = 0;
  for (let i = 0; i < count; ++i) {
    const seed = (from + i) >>> 0;
    const {random, byte, word, pick} = generator(seed ^ 0xa19715fc);
    const {bytes, offset} = mixedFunction(byte, pick);
    try {
      const fn = compile(bytes, offset);
      if (fn.prefix) ++backward;
      for (let k = 0; k < 4; ++k) {
        reset(Array.from({length:16},word), BigInt(0x202 | (random() & 0x108d5)));
        regs[6] = 0x5f0000000n;
        regs[7] = va + BigInt(pick([512,513,4090,1]));
        regs[16] += BigInt(offset);
        for (let j = 0; j < vectors.length; ++j) vectors[j] = word();
        data.fill(byte());
        if (k === 3) oracle.flush(va);
        else {
          oracle.probe(va,0);
          oracle.probe(va,1);
        }
        retired += compare(fn, pick([15,62,63,64,65,128,255]), undefined, data);
      }
    } catch (cause) {
      throw Error("PULMU_MIXED_SEED=" + seed + " PULMU_MIXED_CASES=1, offset " + offset, {cause});
    }
  }
  t.diagnostic(count + " functions, " + backward + " with reachable prefixes, " + retired + " retired");
  if (count >= 256) assert.ok(backward && retired > count, "too few mixed paths executed");
});
