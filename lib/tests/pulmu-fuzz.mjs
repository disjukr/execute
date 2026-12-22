import assert from "node:assert/strict";
import test from "node:test";
import { compare, oracle, regs, reset, tryCompile } from "./pulmu-harness.mjs";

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
    let state = Math.imul(seed ^ 0x5eed1234, 0x9e3779b9);
    const random = () => state = (Math.imul(1664525,state) + 1013904223) >>> 0;
    const byte = () => random() >>> 24;
    const word = () => (BigInt(random()) << 32n) | BigInt(random());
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
          for (let j = 0; j < 16; ++j) regs[j] = va + 0x600n + BigInt(byte() & (i & 1 ? 0xff : 0xf0));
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
