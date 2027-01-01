// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import test from "node:test";
import { runInNewContext } from "node:vm";
import { Worker } from "node:worker_threads";
import { buildPulmuEngine } from "../../pulmu/runtime/dispatch/build.mjs";
import { compareInstructions, comparePreparedBlocks } from "./pulmu-differential.mjs";
import { baselineProfile, bindEngine, keepPage } from "../../pulmu/runtime/js/engine.mjs";

const module = new WebAssembly.Module(buildPulmuEngine({ inspect: true }));
const entryFixture = new WebAssembly.Module(execFileSync("wat2wasm", [
  join(import.meta.dirname, "pulmu-entry.wat"), "--enable-threads", "--enable-memory64", "-o", "-",
]));
const entries = e => new WebAssembly.Instance(entryFixture, { env: { memory: e.memory } }).exports;
function instantiate(options = {}) {
  const memory = new WebAssembly.Memory({ address: "i64", initial: 1n, maximum: 1n, shared: true });
  const env = { memory, page: () => -1n, heat: () => -1, codeCurrent: () => false,
    version: () => 1n, mappingEpoch: () => 0n, clock: () => 0, sample: () => 0,
    sharing: 2, sole: 0, trace: 0, tagOffset: 0, lowPages: 0n, epochAddress: 0n, chaining: 1, ...options };
  return new WebAssembly.Instance(module, { env }).exports;
}

const engine = instantiate();

function bytes(hex) {
  const code = Buffer.from(hex.replaceAll(" ", ""), "hex");
  const ptr = engine.reserveCode(code.length);
  new Uint8Array(engine.state.buffer, ptr, code.length).set(code);
  return code.length;
}

function decode(hex, wide = true, offset = 0) {
  bytes(hex);
  return engine.inspectDecode(offset, wide);
}

function operand(hex, wide = true) {
  bytes(hex);
  return BigInt.asUintN(64, engine.inspectOperand(0, wide));
}

function address(hex, wide = true) {
  const bits = operand(hex, wide);
  const low = Number(bits & 0xffffffffn);
  return [(low & 31) - 1, ((low >> 8) & 31) - 1, (low >> 16) & 3,
    Number(BigInt.asIntN(32, bits >> 32n)), low >>> 24, (low >> 20) & 7];
}

test("decoder distinguishes REX, REP, segment, LOCK and width overrides", () => {
  assert.equal(decode("48 66 89 c1"), 16 * 256 + 4);
  assert.equal(decode("66 48 89 c1"), 64 * 256 + 4);
  assert.equal(decode("40 88 e0", false), 32 * 256 + 1);
  assert.equal(operand("40 88 e0"), 4n);
  assert.equal(operand("88 e0"), 16n);
  assert.equal(operand("4d 41 89 c1"), 0n);
  assert.equal(decode("f0 01 08"), (1 << 24) + 32 * 256 + 3);
  assert.equal(decode("f0 01 c8"), -5);
  assert.equal(decode("f2 f3 0f 10 c1"), decode("f3 0f 10 c1") + 1);
  assert.deepEqual(address("65 2e 8b 00"), [0, -1, 0, 0, 64, 0]);
  assert.deepEqual(address("64 65 8b 00"), [0, -1, 0, 0, 64, 6]);
});

test("decoder resolves ModR/M, SIB, signed displacement and address width", () => {
  assert.deepEqual(address("4c 8d 05 fc ff ff ff"), [16, -1, 0, -4, 64, 0]);
  assert.deepEqual(address("48 8d 04 25 fc ff ff ff"), [-1, -1, 0, -4, 64, 0]);
  assert.deepEqual(address("65 4b 8b 44 a5 fc"), [13, 12, 2, -4, 64, 6]);
  assert.deepEqual(address("67 8b 05 01 00 00 80"), [16, -1, 0, -2147483647, 32, 0]);
  assert.deepEqual(address("67 8b 06 ff 80", false), [-1, -1, 0, -32513, 16, 4]);
  const pairs = [[3, 6], [3, 7], [5, 6], [5, 7], [6, -1], [7, -1], [5, -1], [3, -1]];
  for (const [i, [base, index]] of pairs.entries()) {
    assert.deepEqual(address(`67 8b 8${i} fe ff`, false),
      [base, index, 0, -2, 16, base === 5 ? 3 : 4]);
  }
});

test("ignored scalar repeats leave mandatory prefixes, LOCK and mode checks independent", () => {
  for (const wide of [false,true]) for (const prefix of ["f2","f3"]) {
    assert.equal(decode(prefix+"03944878563412",wide)&255,8);
    assert.equal(decode(prefix+"039448785634",wide),-2);
    assert.equal(decode(prefix+"f001ca",wide),-5);
    assert.equal(decode(prefix+"f0010a",wide)>>>24,1);
    assert.equal(decode(prefix.repeat(13)+"01ca",wide)&255,15);
    assert.equal(decode(prefix.repeat(14)+"01ca",wide),-3);
  }
  assert.equal(decode("82c101",true),-5);
  assert.equal(decode("82c101",false)&255,3);
  assert.equal(decode("63ca",false),16*256+2); // ARPL
  assert.equal(decode("6663ca",false),16*256+3);
  assert.equal(decode("63ca",true),32*256+2); // MOVSXD
  assert.equal(decode("6361",true),-2);
  assert.equal(decode("6663ca",true),16*256+3);
  assert.equal(decode("4863ca",true),64*256+3);
});

test("decoder reads little-endian immediates from unaligned windows", () => {
  assert.equal(operand("48 b8 91 82 73 64 55 46 37 f8"), 0xf837465564738291n);
  assert.equal(operand("b8 91 82 73 64"), 0x64738291n);
  assert.equal(operand("66 b8 91 82"), 0x8291n);
  assert.equal(operand("b0 91"), 0x91n);
  assert.equal(decode("cc cc 48 89 c1", true, 2), 64 * 256 + 3);
  assert.equal(engine.inspectDecode(-1, true), -2);
  assert.equal(engine.inspectDecode(5, true), -2);
});

test("decoder reports the first missing byte, with a hard limit of 15", () => {
  for (const hex of ["48b8feffffffffffffff", "4881842400000010ffffffff", "660f7f442408",
    "0f8401020304", "64678b0501020304", "0f1f840000000000", "65c4017e6f4cacfc",
    "c5edefcb", "66".repeat(14) + "90"]) {
    assert.equal(decode(hex) & 255, hex.length / 2, hex);
    for (let n = 0; n < hex.length; n += 2)
      assert.equal(decode(hex.slice(0, n)), -2, hex.slice(0, n));
  }
  assert.equal(decode("66".repeat(15) + "90"), -3);
  assert.equal(decode("66".repeat(15)), -3);
  assert.equal(decode("66".repeat(13) + "b801"), -3);
  assert.equal(decode("66".repeat(13) + "b8"), -2);
  assert.equal(decode("c5f077"), -5);
  assert.equal(decode("c4e07defc0"), -4);
});

test("one adapter supports private, word-locked and versioned frames", () => {
  const va = 0x12345003n;
  for (const sharing of [0, 1, 2]) {
    const e = instantiate({ sharing, trace: 1, page: (addr, access) => {
      assert.equal(addr, va);
      return access === 1 ? 8192n : 8193n;
    }});
    const frame = new BigUint64Array(e.memory.buffer);
    frame[126] = 2048n;
    const lock = sharing === 2 ? 80n : 0xa5a5a5a500000000n;
    frame[256] = lock;
    assert.notEqual(e.state, e.memory);
    assert.equal(e.save, undefined);
    assert.equal(e.restore, undefined);
    for (let i = 0; i < 4; i++) {
      const n = 0x44332211ffeeddccn;
      assert.deepEqual(e["m" + (4 + i)](0n, va, n), [1n, 0n]);
      assert.deepEqual(e["m" + i](0n, va, 0n), [BigInt.asUintN(8 << i, n), 0n]);
      assert.equal(e["a" + String.fromCharCode(65 + i)].value, 1n);
    }
    assert.equal(frame[256], sharing === 2 ? lock + 8n : lock);
    assert.equal(e.aK.value, 6n);
    assert.equal(e.aP.value, 4n);
  }
});

test("an adapter miss preserves the faulting address or the split instruction PC", () => {
  const e = instantiate({ trace: 1 });
  const frame = new BigUint64Array(e.memory.buffer);
  frame[16] = 0xcafe1234n;
  assert.deepEqual(e.m3(0n, 100n, 0n), [100n, 7n]);
  assert.deepEqual(e.m7(0n, 200n, 9n), [200n, 8n]);
  assert.deepEqual(e.m7(0n, 4092n, 9n), [frame[16], 26n]);
  assert.equal(e.aL.value, 1n);
  assert.equal(e.aO.value, 2n);
  assert.equal(frame[0], 0n);
});

test("a frame-local translation validates permissions, tag and stripe generation", () => {
  const e = instantiate({ tagOffset: 2048, trace: 1 });
  const words = new BigUint64Array(e.memory.buffer);
  const va = 0x12345000n, i = 256 + Number(((va >> 12n) ^ (va >> 18n)) & 63n);
  words[i] = va | 1n;
  words[i + 64] = 8192n;
  words[i + 128] = 1024n;
  words[1024] = 123n;
  assert.equal(e.cpuProbe(0n, va | 1n), 8192n);
  assert.equal(e.cpuProbe(0n, va | 3n), -1n);
  assert.deepEqual(e.m3(0n, va, 0n), [123n, 0n]);
  assert.deepEqual(e.m7(0n, va, 9n), [va, 8n]);
  words[i] |= 2n;
  assert.deepEqual(e.m7(0n, va, 9n), [0n, 0n]);
  assert.equal(words[128], 2n);
  words[128] = 0xfffffffffffffffen;
  assert.deepEqual(e.m3(0n, va, 0n), [9n, 0n]);
  assert.equal(words[128], 0xfffffffffffffffen);
  assert.equal(e.aS.value, 1n);
  assert.equal(e.transferFrame(0n, va, 8, 3n), 1n);
  assert.equal(words[3], 9n);
  assert.equal(words[128], 0xfffffffffffffffen);
  words[i] ^= 1n << 36n;
  assert.equal(e.cpuProbe(0n, va | 1n), -1n);
});

test("checked addresses report the first invalid page, unaligned and wrapping operands", () => {
  const calls = [];
  const e = instantiate({ page(va, access) {
    calls.push([va, access]);
    return va < 4096n ? 8192n : -1n;
  }});
  const slot = e.reserveCode(16);
  const frame = new BigUint64Array(e.memory.buffer);
  assert.equal(e.operandCheck(0n, -2n, 4, 0, slot), 7);
  assert.equal(frame[125], 0xfffffffffffffffen);
  assert.equal(e.operandCheck(0n, 4092n, 16, 3, slot), 6);
  assert.equal(frame[125], 4092n);
  assert.deepEqual(calls, []);
  frame[1535] = 111n;
  assert.equal(e.operandCheck(0n, 4092n, 8, 1, slot), 8);
  assert.deepEqual(calls, [[4092n, 2], [4096n, 2]]);
  assert.equal(frame[125], 4096n);
  assert.equal(frame[1535], 111n);
});

test("split operands lock physical stripes in order and publish both halves together", () => {
  for (const [first, last] of [[8192n, 24576n], [24576n, 8192n], [8192n, 8192n]]) {
    const e = instantiate({ page: va => va < 4096n ? first : last | 1n });
    const slot = e.reserveCode(16);
    const words = new BigUint64Array(e.memory.buffer);
    words[126] = 1024n;
    words[127] = 448n;
    const lock = p => Number((1024n + (((p >> 6n) ^ (p >> 14n)) & 448n)) / 8n);
    assert.equal(e.operandCheck(0n, 4093n, 16, 1, slot), 9);
    assert.equal(e.operandRead(0n, slot, 0, 8, 1), 0n);
    for (const p of [first, last]) assert.equal(words[lock(p)], 1n);
    const n = 0x123456789abcdef0n;
    e.operandWrite(0n, slot, 0, 8, 1, n);
    e.operandWrite(0n, slot, 8, 8, 1, n + 1n);
    for (const p of [first, last]) assert.equal(words[lock(p)], 1n);
    e.operandRelease();
    for (const p of [first, last]) assert.equal(words[lock(p)], 2n);
    assert.equal(words[Number(first / 8n) + 511], (n & 0xffffffn) << 40n);
    assert.equal(words[Number(last / 8n)] & 0xffffffffffn, n >> 24n);
    assert.equal(e.operandRead(0n, slot, 0, 8, 0), n);
    assert.equal(e.operandRead(0n, slot, 8, 8, 0), n + 1n);
    for (const p of [first, last]) assert.equal(words[lock(p)], 6n);
  }
});

function instructionCPU(options = {}) {
  const e = instantiate(options);
  const words = new BigUint64Array(e.memory.buffer);
  const regs = words.subarray(0, 128);
  regs[16] = 0x110001000n;
  regs[58] = 0x1f80n;
  regs[126] = 1024n;
  regs[127] = 448n;
  return { regs, words, bytes: new Uint8Array(e.memory.buffer), step(hex, wide = true) {
    const code = Buffer.from(hex.replaceAll(" ", ""), "hex");
    const ptr = e.reserveCode(code.length);
    new Uint8Array(e.state.buffer, ptr, code.length).set(code);
    const result = Number(e.inspectInstruction(0n, regs[16], wide));
    return [result & 1, result >>> 1];
  }};
}

for (const wide of [true, false]) {
  test((wide ? "AMD64" : "i386") + " bound handlers agree with the reference even for fast forms", () => {
    compareInstructions(module, wide, process.env.PULMU_FULL === "1", { handlersOnly:true });
  });
  if (process.env.PULMU_FORM_SWEEP === "1") {
    test((wide ? "AMD64" : "i386") + " handler prefix, group and immediate sweep", () => {
      compareInstructions(module, wide, true, { handlersOnly:true, sweep:true, seed:8858811 });
    });
  }
}

test("x87 saves the decoded opcode before FNSAVE or FNINIT clears it", () => {
  const { regs, step, bytes } = instructionCPU({ page: () => 8192n });
  assert.deepEqual(step("d9 e8"), [1, 0]); // fld1
  assert.equal(regs[70], 0x1e8n);
  assert.deepEqual(step("dd 33"), [1, 0]); // fnsave [rbx]
  assert.deepEqual([...bytes.slice(8192 + 18, 8192 + 20)], [0xe8, 1]);
  assert.equal(regs[70], 0n);
  assert.deepEqual(step("d9 43 00"), [1, 0]); // fld dword [rbx+0]
  assert.equal(regs[70], 0x143n);
  assert.deepEqual(step("db e3"), [1, 0]); // fninit
  assert.equal(regs[70], 0n);
});

test("general instruction commits simultaneous writes and reports synchronous traps", () => {
  const { regs, step } = instructionCPU();
  regs[0] = 0x12345678ff00n;
  regs[1] = 7n;
  assert.deepEqual(step("86 e0"), [1, 0]); // xchg al, ah
  assert.equal(regs[0], 0x1234567800ffn);
  assert.deepEqual(step("48 87 c8"), [1, 0]); // xchg rax, rcx
  assert.deepEqual([...regs.slice(0, 2)], [7n, 0x1234567800ffn]);
  regs[1] = 0n;
  const before = regs.slice(0, 124);
  assert.deepEqual(step("48 f7 f1"), [0, 17]); // div rcx
  assert.deepEqual(regs.slice(0, 124), before);
  assert.equal(regs[125], regs[16]);
  assert.deepEqual(step("0f 0b"), [0, 23]);
  assert.equal(regs[125], regs[16]);
  assert.deepEqual(step("0f 05"), [1, 12]);
  assert.equal(regs[125], 0n);
  assert.equal(regs[16], before[16] + 2n);
});

test("general instruction handles 32-bit registers and PC wraparound", () => {
  const { regs, step } = instructionCPU();
  regs[16] = 0xfffffffen;
  regs[0] = 0xffffffffn;
  regs[17] = 1n;
  assert.deepEqual(step("83 d0 00", false), [1, 0]); // adc eax, 0
  assert.equal(regs[0], 0n);
  assert.equal(regs[16], 1n);
  assert.deepEqual([...regs.slice(17, 23)], [1n, 1n, 1n, 1n, 0n, 0n]);
  regs[1] = 0x7fffffffn;
  assert.deepEqual(step("41", false), [1, 0]);
  assert.equal(regs[1], 0x80000000n);
  assert.equal(regs[22], 1n);
  assert.equal(regs[17], 1n);
});

test("general instruction holds LOCK until both split halves commit", () => {
  let permit = false;
  const { regs, words, bytes, step } = instructionCPU({
    page: va => va < 4096n ? 24576n : permit ? 8193n : -1n,
  });
  regs[3] = 4094n;
  regs[0] = 2n;
  words[3583] = 0xffff000000000000n;
  const before = regs.slice(0, 124);
  assert.deepEqual(step("f0 48 0f c1 03"), [0, 8]); // lock xadd [rbx],rax
  assert.deepEqual(regs.slice(0, 124), before);
  assert.equal(regs[125], 4096n);
  assert.equal(words[3583], 0xffff000000000000n);
  permit = true;
  assert.deepEqual(step("f0 48 0f c1 03"), [1, 9]);
  assert.equal(regs[0], 65535n);
  assert.equal(bytes[28670], 1);
  assert.equal(bytes[28671], 0);
  assert.equal(words[1024], 1n);
  assert.equal(words[128 + 16], 2n);
  assert.equal(words[128 + 48], 2n);
  assert.equal(regs[125], 0n);
});

test("general instruction executes one REP iteration or skips a zero count", () => {
  const calls = [];
  const { regs, bytes, step } = instructionCPU({ page(va, access) {
    calls.push([va, access]);
    return va < 4096n ? 8192n : 24576n;
  }});
  const start = regs[16];
  regs[6] = 8n;
  regs[7] = 4098n;
  bytes[8200] = 0x55;
  assert.deepEqual(step("f3 a4"), [1, 0]); // rep movsb
  assert.equal(regs[16], start + 2n);
  assert.deepEqual(calls, []);
  regs[1] = 2n;
  assert.deepEqual(step("f3 a4"), [1, 0]);
  assert.equal(regs[16], start + 2n);
  assert.equal(regs[1], 1n);
  assert.equal(regs[6], 9n);
  assert.equal(regs[7], 4099n);
  assert.equal(bytes[24578], 0x55);
  assert.deepEqual(calls, [[8n, 1], [4098n, 2]]);
  assert.deepEqual(step("f3 a4"), [1, 0]);
  assert.equal(regs[16], start + 4n);
});

test("general instruction covers SSE lanes, AVX upper halves and x87 extended precision", () => {
  const { regs, bytes, step } = instructionCPU({ page: () => 8192n });
  regs[26] = regs[27] = 0x3f8000003f800000n;
  regs[28] = regs[29] = 0x4000000040000000n;
  assert.deepEqual(step("0f 58 c1"), [1, 0]); // addps xmm0,xmm1
  assert.equal(regs[26], 0x4040000040400000n);
  assert.equal(regs[27], regs[26]);
  regs[88] = 0xdeadbeefn;
  regs[89] = 0x1234n;
  assert.deepEqual(step("c5 fd ef c0"), [1, 0]); // vpxor ymm0,ymm0,ymm0
  for (const i of [26, 27, 88, 89]) assert.equal(regs[i], 0n);
  for (const op of ["db e3", "d9 e8", "d9 e8", "de c1", "db 3b"])
    assert.deepEqual(step(op), [1, 0]); // finit, fld1, fld1, faddp, fstp tbyte [rbx]
  assert.deepEqual([...bytes.slice(8192, 8202)], [0,0,0,0,0,0,0,128,0,64]);
  assert.equal(regs[61], 65535n);
});

test("an unmasked exception in the final SSE lane rolls back the whole instruction", () => {
  const { regs, step } = instructionCPU();
  regs[26] = regs[27] = 0x3f8000003f800000n;
  regs[28] = 0x4000000040000000n;
  regs[29] = 0x0000000040000000n;
  regs[58] &= ~(1n << 9n);
  const before = regs.slice(0, 124);
  assert.deepEqual(step("0f 5e c1"), [0, 19]); // divps xmm0,xmm1
  assert.deepEqual(regs.slice(0, 124), before);
  assert.equal(regs[125], regs[16]);
  regs[58] |= 1n << 9n;
  assert.deepEqual(step("0f 5e c1"), [1, 0]);
  assert.equal(regs[26], 0x3f0000003f000000n);
  assert.equal(regs[27], 0x7f8000003f000000n);
  assert.equal(regs[58], 0x1f84n);
});

function blockCPU(hex, options = {}, wide = true, base = 0x1000n) {
  const e = instantiate({ trace: 1, ...options });
  e.configure(options.trace !== 0, !!options.heat, -1);
  const code = Buffer.from(hex.replaceAll(" ", ""), "hex");
  const ptr = e.reserveCode(code.length);
  new Uint8Array(e.state.buffer, ptr, code.length).set(code);
  e.keepPage(base, 1n, wide, false);
  const regs = new BigUint64Array(e.memory.buffer, 0, 128);
  regs[16] = base;
  regs[58] = 0x1f80n;
  regs[126] = 1024n;
  regs[127] = 448n;
  return { e, regs, base, bytes: new Uint8Array(e.memory.buffer),
    run: (budget, threshold = 0) => e.f(0n, base, 1n, BigInt.asUintN(32, BigInt(threshold)), BigInt(budget)) };
}

test("Tier 0 elides only flags whose complete overwrite is guaranteed", () => {
  function plan(hex, index = 0) {
    const {e, run} = blockCPU(hex + " cc");
    assert.equal(run(1), 1n);
    return e.inspectFlagDistance(0, index);
  }
  assert.equal(plan("01d0 85c9"), 1);
  assert.equal(plan("01d0 89d1 90 83f901"), 3);
  assert.equal(plan("01d0 ffc1 0fafc2"), 2);     // INC preserves CF until IMUL
  assert.equal(plan("01d0 ffc1 0f92c1 85d2"), 1);
  assert.equal(plan("01d0 ffc1 0f92c1 85d2", 1), 2);
  assert.equal(plan("01d0 83d101 85d2"), 1);     // ADC gets the forwarded CF
  assert.equal(plan("01d0 c1e120"), -1);         // 32-bit shift by zero
  assert.equal(plan("01d0 c1e101"), 1);
  assert.equal(plan("01d0 d3e1"), -1);
  assert.equal(plan("01d0 488b03 85c0"), -1);    // possible fault
  assert.equal(plan("f7d0 85c9"), 0);            // NOT always preserves flags
});

test("Tier 0 forwards carry and computes only the live flags at every slice length", () => {
  // The plan distinguishes an architectural carry (1), a local one
  // (2), ZF (64) and the pair read by SETBE (65).
  const cases = [
    ["01d0 ffc1 ffcb 11d1",2,3],
    ["29d0 ffcb ffd1 19d1",1,1], // indirect CALL is a barrier
    ["29d0 ffc1 0f92c3 19d1",1,1],
    ["01d0 0f94c3 11d1",65,2],
    ["21d0 ffcb 0f94c3 11d1",2,3],
    ["31d0 0f94c3 85c9",64,2],
    ["83c001 0f96c3 85c9",65,2],
    ["11d0 11d1 19c2",2,1],
    ["00d4 fec1 10c1",2,2],
    ["6601d0 66ffc1 6619d1",2,2],
    ["01d0 d3e1 11d1",1,2], // variable count can preserve or replace CF
    ["01d0 8b03 11d1",-1,-1],
    ["01d0 ffc1 8b03 11d1",1,1],
    ["01d0 0f42ca 11d1",1,2], // CMOVB reads CF
    ["01d0 90 89c0 f7d1 11d1",2,4],
  ];
  for (const wide of [true,false]) {
    const all = wide ? [...cases,["4801d0 48ffc1 4819c2",2,2]] : cases;
    for (const [hex,mask,distance] of all) {
      const body=hex+" cc";
      const {e,regs,run}=blockCPU(body,{},wide);
      const step=blockCPU(body,{},wide);
      const initial=regs.slice();
      for (const n of [0n,1n,0xffn,0xffffn,0x7fffffffn,0xffffffffn,0xffffffffffffffffn]) {
        for (const count of [0n,1n,33n]) for (const carry of [0n,1n]) {
          initial.set([n,count,n^1n,0x5000n,0x6000n]);
          initial.set([carry,1n,0n,1n,0n,1n],17);
          step.regs.set(initial);
          for (let budget=1;budget<=body.split(" ").length;budget++) {
            regs.set(initial);
            const single=step.run(1);
            assert.equal(run(budget),BigInt(budget-1)+single,hex);
            assert.deepEqual(regs,step.regs,hex+" budget "+budget);
            if (regs[124]) break;
          }
        }
      }
      assert.equal(e.inspectFlagPlan(0,0),mask,hex);
      assert.equal(e.inspectFlagDistance(0,0),distance,hex);
    }
  }
});

test("Tier 0 uses the common entry ABI and one live frame for both instruction forms", () => {
  const { e, regs, base, run } = blockCPU("b8 2a000000 b9 07000000 48 87 c1 48 01 c8 0f 05");
  assert.equal(e.f.length, 5);
  assert.equal(run(3), 3n);
  assert.equal(regs[0], 7n);
  assert.equal(regs[1], 42n);
  assert.equal(regs[16], base + 13n);
  assert.equal(regs[124], 0n);
  assert.equal(e.directMetric(2), 1n);
  assert.equal(run(5), 2n);
  assert.equal(regs[0], 49n);
  assert.equal(regs[1], base + 18n);
  assert.equal(regs[16], base + 18n);
  assert.equal(regs[124], 12n);
  assert.equal(regs[125], 0n);
  assert.equal(e.jitCounter(8) + e.jitCounter(9), 0n);
});

test("a batched countdown charges each original warmup band before and after saturation", () => {
  for (const threshold of [21,8192]) {
    const { e, regs, run } = blockCPU("01d0 4831d3 ffc9 75f7 cc");
    regs[1] = 2112n;
    assert.equal(run(4*2112,threshold),4n*2112n);
    assert.equal(regs[1],0n);
    assert(e.jitCounter(14)>8000n);
    const visits = threshold === 21 ? [3,12,2096,0,0,0,0,0] : [3,12,48,192,256,512,1024,64];
    assert.deepEqual(visits.map((_,i)=>e.jitCounter(48+i)), visits.map(n=>4n*BigInt(n)));
  }
});

test("Tier 0 charges partial slices and suspends promotion while the compiler owns a PC", () => {
  const { e, regs, base, run } = blockCPU("ff c0 eb fc");
  assert.equal(run(100, 3), 6n);
  assert.equal(regs[0], 3n);
  assert.equal(regs[124], 22n);
  assert.equal(regs[16], base);
  assert.equal(e.directMetric(3), 1n);
  assert.notEqual(e.blockWeight(base, 0), 0n);
  e.deferJit(base, base, true);
  assert.equal(run(7, 3), 7n);
  assert.equal(regs[0], 7n);
  assert.equal(regs[16], base + 2n);
  assert.equal(e.jitCounter(13), 7n);
  assert.equal(e.jitCounter(18), 1n);
  assert.equal(e.blockWeight(base, 0), 0n);
  e.deferJit(base, base, false);
  assert.equal(run(100, 3), 7n);
  assert.equal(regs[0], 10n);
  assert.equal(regs[124], 22n);
  assert.equal(e.directMetric(3), 2n);
  const before = regs.slice();
  assert.equal(e.f(0n, base, 1n, 0x100000003n, 10n), 0n);
  assert.deepEqual(regs, before);
});

test("heat prices a decoded path once without changing its visit counts or slow hint", () => {
  for (const wide of [true, false]) for (const limit of [512, 2048]) for (const busy of [true, false]) {
    const checks = [];
    const { e, regs, base } = blockCPU("ffc0 eb00 ffc3 ebf8", {
      trace: 0, heat(pc, visits, work, threshold, extra) {
        checks.push([pc - base, visits, work, threshold, extra]);
        return visits + 64;
      },
    }, wide);
    assert.equal(e.runPage(4n * 96n, limit, false), 384n);
    if (busy) e.deferJit(base, base + 4n, true);
    assert.equal(e.runPage(4n * 64n, limit, false), 256n);
    const price = limit < 1024 ? 0 : 2 + (busy ? 0 : 2);
    assert.deepEqual(checks.filter(v => !v[0]), [
      [0n, 64, 2, limit, 0], [0n, 128, 2, limit, price],
    ]);
    assert.equal(checks.length, busy ? 3 : 4);
    assert.equal(regs[16], base);
    assert.equal(regs[0], 160n);
    assert.equal(regs[3], 160n);
    const row = e.blockWeight(base, 0);
    assert.equal(row >> 12n & 16383n, 160n);
    assert.equal(row >> 26n & 255n, 2n);
    assert.equal(row >> 34n & 1n, 0n);
  }
});

test("the path estimate includes only a stable branch arm with its own real visits", () => {
  for (const wide of [true, false]) for (const taken of [0, 32, 33, 64, 95, 96, 128]) {
    const checks = [];
    const { e, regs, base } = blockCPU("85c0 7404 ffc1 ebf8 ffc3 ebf4", {
      trace: 0, heat(pc, visits, _work, _threshold, extra) {
        if (pc === base && visits === 128) checks.push(extra);
        return visits + 64;
      },
    }, wide);
    for (let i = 0; i < 129; i++) {
      regs[0] = BigInt(i >= taken);
      assert.equal(e.runPage(4n, 2048, false), 4n);
    }
    // TEST costs two. A stable arm contributes half its instruction
    // count if it has fewer visits than the branch.
    const expected = taken === 0 || taken === 128 ? 4 : taken <= 32 || taken >= 96 ? 3 : 2;
    assert.deepEqual(checks, [expected], String(taken));
    assert.equal(regs[1], BigInt(129 - taken));
    assert.equal(regs[3], BigInt(taken));
  }
});

test("a ready PE32 branch keeps observations through pending, partial and cancelled visits", () => {
  const { e, regs, base, run } = blockCPU("85 c0 74 02 90 90 cc", { trace: 0 }, false, 0xfff00000n);
  function visit(taken, budget = 2) {
    regs[16] = base;
    regs[0] = taken ? 0n : 1n;
    assert.equal(run(budget, 8), BigInt(budget));
    assert.equal(regs[16], base + (budget === 1 ? 2n : taken ? 6n : 4n));
  }
  function weight(visits, taken, samples) {
    assert.equal(e.blockWeight(base, 0),
      visits << 12n | 2n << 26n | taken << 35n | samples << 49n);
  }
  for (let i = 0; i < 6; ++i) visit(i < 2);
  weight(6n, 2n, 6n);
  e.deferJit(base, base, true);
  for (let i = 0; i < 10; ++i) visit(i < 7);
  visit(true, 1);
  assert.equal(e.blockWeight(base, 0), 0n);
  e.deferJit(base, base, false);
  // Cancellation restarts the heat counter. Only completed branches
  // contribute to the history, including those run by the pending PC.
  visit(false);
  weight(1n, 9n, 17n);
  visit(true, 1);
  for (let i = 0; i < 6; ++i) visit(i < 3);
  weight(8n, 12n, 23n);
  regs[16] = base;
  assert.equal(run(2, 8), 0n);
  assert.equal(regs[124], 22n);
  weight(8n, 12n, 23n);
});

test("PE32 resumes pending returns, indirect jumps and calls without sampling faults or retries", () => {
  for (const trace of [0,1,2]) for (const op of ["c3 90","ff 20","ff 10"]) {
    const call=op==="ff 10",ret=op==="c3 90",sp=call?0x4004n:0x3000n;
    let fault=false;
    function page(va,access) {
      if (va===0x3000n && access===1 && (call || !fault)) return 8192n;
      if (va===0x4000n && access===2 && call && !fault) return 12288n;
      return -1n;
    }
    const {e,regs,base,run,bytes}=blockCPU("90 90 "+op+" cc 90 cc",
      {trace,page},false,0xfffff000n);
    const memory=new DataView(bytes.buffer);
    function setup(offset,target) {
      regs[16]=base+BigInt(offset);
      regs[0]=0x3000n;
      regs[4]=sp;
      memory.setUint32(8192,Number(base)+target,true);
      memory.setUint32(12288,0,true);
    }
    // The suffix and the longer entry share one indirect history.
    setup(2,4);
    assert.equal(run(1,96),1n);
    for (let i=0;i<6;i++) {
      setup(0,4);
      assert.equal(run(3,96),3n);
    }
    const history=()=>e.blockWeight(base,2)>>35n;
    assert.equal(e.indirectSite(base,0),2);
    assert.equal(history(),7n | 7n<<14n);
    e.deferJit(base,base,true);
    setup(0,6);
    assert.equal(run(2,96),2n);
    assert.equal(regs[16],base+2n);
    // CALL can read the target, then fail to push the return address.
    fault=true;
    assert.equal(run(1,96),0n);
    assert.equal(regs[124],call ? 8n : 7n);
    assert.equal(regs[125],call ? 0x4000n : 0x3000n);
    assert.equal(regs[4],sp);
    assert.equal(memory.getUint32(12288,true),0);
    assert.equal(regs[16],base+2n);
    fault=false;
    assert.equal(run(1,-1),1n);
    assert.equal(regs[16],base+6n);
    assert.equal(regs[4],ret ? sp+4n : call ? sp-4n : sp);
    if (call) assert.equal(memory.getUint32(12288,true),Number(base)+4);
    assert.equal(history(),7n | 7n<<14n);
    setup(0,4);
    fault=true;
    assert.equal(run(3,96),2n);
    assert.equal(regs[16],base+2n);
    assert.equal(regs[4],sp);
    // A successful retry must read and sample the current target.
    memory.setUint32(8192,Number(base)+6,true);
    fault=false;
    assert.equal(run(1,96),1n);
    assert.equal(regs[16],base+6n);
    setup(0,6);
    assert.equal(run(3,96),3n);
    assert.equal(e.blockWeight(base,0),0n);
    assert.equal(history(),7n | 9n<<14n);
    e.deferJit(base,base,false);
    setup(0,4);
    assert.equal(run(3,96),3n);
    assert.equal(e.blockWeight(base,0)>>35n,8n | 10n<<14n);
    assert.equal(history(),8n | 10n<<14n);
  }
});

test("colliding direct branches retain heat across selective and forced tape eviction", () => {
  const code = Buffer.alloc(4096, 0x90);
  // 0 and 257 alias when the two parts of the page offset are XORed.
  code.set([0xff, 0xc0, 0x85, 0xc0, 0xe9], 0);
  code.writeInt32LE(257 - 9, 5);
  code.set([0xff, 0xc1, 0x85, 0xc9, 0xe9], 257);
  code.writeInt32LE(-266, 262);
  for (const wide of [true, false]) for (const repeated of [false, true]) {
    const { e, regs, base, run } = blockCPU(code.toString("hex"), { trace: 0 }, wide);
    const visits = at => e.blockWeight(base, at) >> 12n & 16383n;
    assert.equal(run(480, 512), 480n);
    assert.deepEqual([visits(0), visits(257), regs[0], regs[1]], [80n, 80n, 80n, 80n]);
    // Two overlapping suffixes exhaust the quota of 4096 instructions.
    // With a single-use suffix both branches survive. When every
    // tape is hot, the final pass starts with the colliding branches.
    for (let i = 0; i < (repeated ? 80 : 1); ++i) {
      regs[16] = base + 512n;
      assert.equal(run(1, 512), 1n);
    }
    assert.equal(regs[16], base + 513n);
    assert.equal(run(1, 512), 1n);
    assert.equal(e.resident(4), repeated ? 3583 : 3589);
    assert.equal(e.inspectFlagDistance(0, 0), repeated ? -1 : 1);
    assert.equal(e.inspectFlagDistance(257, 0), repeated ? -1 : 1);
    regs[16] = base;
    assert.equal(run(40, 85), 30n);
    assert.deepEqual([regs[16], regs[124]], [base, 22n]);
    assert.deepEqual([visits(0), visits(257), regs[0], regs[1]], [85n, 85n, 85n, 85n]);
    assert.equal(e.inspectFlagDistance(0, 0), 1);
    assert.equal(e.inspectFlagDistance(257, 0), 1);
  }
});

test("an installed target cuts a warm two-block path after branch sampling saturates", () => {
  for (const wide of [true, false]) for (const dense of [false, true]) {
    const { e, regs, base, run } = blockCPU("85c0 7404 ffc1 ebf8 ffc3 ebf4", { trace: 0 }, wide);
    const target = base + 8n;
    assert.equal(run(1200, 1024), 1200n);
    assert.equal(regs[3], 300n);
    assert.equal(e.blockWeight(base, 0) >> 12n & 16383n, 300n);
    e.deferJit(base, target, true);
    assert.equal(run(64, 1024), 64n);
    assert.equal(regs[3], 316n);
    assert.equal(e.linkPage(base, 1n, e.f, dense, false), Number(dense));
    e.markJit(base, target, e.f, 0n, dense ? 3 : 1, dense, false, 0);
    assert.equal(run(40, 1024), 2n);
    assert.deepEqual([regs[124], regs[16], regs[3]], [22n, target, 316n]);
    // The other arm is still interpreted even though the branch
    // has been taken on every sampled visit so far.
    regs[16] = base;
    regs[0] = 1n;
    assert.equal(run(40, 1024), 40n);
    assert.deepEqual([regs[16], regs[1], regs[3]], [base, 10n, 316n]);
    e.markJit(base, base, e.f, 0n, 1, false, false, 0);
    assert.equal(run(5, 1024), 0n);
    assert.equal(regs[124], 22n);
    assert.equal(regs[16], base);
  }
});

test("warm streams share the visit cell, heat checks and the lifetime of their snapshot", () => {
  for (const wide of [true, false]) {
    const checks = [];
    const { e, regs, base } = blockCPU("ffc0 eb00 ffc3 ebf8", {
      trace: 0, heat(pc, count) {
        checks.push([pc, count]);
        return count < 80 ? 80 : count;
      },
    }, wide);
    assert.equal(e.runPage(1000n, 512, false), 320n);
    assert.equal(regs[124], 22n);
    assert.equal(regs[16], base);
    assert.deepEqual(checks, [[base, 64], [base + 4n, 64], [base, 80]]);
    for (const i of [0, 3]) assert.equal(regs[i], 80n);
    for (const offset of [0, 4]) assert.equal(e.blockWeight(base, offset) >> 12n & 16383n, 80n);
    e.deferJit(base, base, true);
    e.deferJit(base, base + 4n, true);
    assert.equal(e.runPage(4n, 1, false), 4n);
    e.deferJit(base, base, false);
    e.deferJit(base, base + 4n, false);
    assert.equal(e.runPage(200n, 11, false), 44n);
    assert.deepEqual([regs[0], regs[3]], [92n, 92n]);
    const replace = (hex, epoch) => {
      const next = Buffer.from(hex, "hex");
      const dst = e.reserveCode(next.length);
      new Uint8Array(e.state.buffer, dst, next.length).set(next);
      e.keepPage(base, epoch, wide, false);
      regs[16] = base;
    };
    replace("ffc1ebfc", 2n);
    assert.equal(e.runPage(40n, 128, false), 40n);
    assert.deepEqual([regs[0], regs[1]], [92n, 20n]);
    e.trimCold();
    assert.equal(e.runPage(4n, 128, false), 4n);
    e.trimCold();
    assert(e.selectPage(base));
    assert.equal(e.park(), 1);
    replace("ffc2ebfc", 3n);
    assert.equal(e.runPage(6n, 128, false), 6n);
    assert.deepEqual([regs[0], regs[1], regs[2]], [92n, 22n, 3n]);
    e.dropPage(base);
    replace("ffc7ebfc", 4n);
    assert.equal(e.runPage(200n, 7, false), 14n);
    assert.deepEqual([regs[2], regs[7]], [3n, 7n]);
  }
});

test("Tier 0 shares the first failing instruction across scalar and split accesses", () => {
  let mapped = false;
  const { e, regs, bytes, base, run } = blockCPU("ff c2 48 89 03 48 8b 0b 0f 0b", {
    page: va => va < 4096n ? 8192n : mapped ? 16384n : -1n,
  });
  regs[3] = 4092n;
  regs[0] = 0x1122334455667788n;
  assert.equal(run(10), 1n);
  assert.equal(regs[16], base + 2n);
  assert.equal(regs[124], 8n);
  assert.equal(regs[125], 4096n);
  assert.equal(regs[2], 1n);
  assert.equal(bytes[12284], 0);
  mapped = true;
  assert.equal(run(10), 2n);
  assert.equal(regs[1], regs[0]);
  assert.equal(regs[2], 1n);
  assert.equal(regs[16], base + 8n);
  assert.equal(regs[124], 23n);
  assert.equal(regs[125], base + 8n);
  assert.equal(bytes[12284], 0x88);
  assert.equal(bytes[16384], 0x44);
  assert.equal(e.directMetric(2), 2n);
});

test("Tier 0 stops at decode faults only after the preceding operations retire", () => {
  const { regs, base, run } = blockCPU("90 ff c0 48 8b");
  assert.equal(run(1), 1n);
  assert.equal(regs[124], 0n);
  assert.equal(run(8), 1n);
  assert.equal(regs[16], base + 3n);
  assert.equal(regs[124], 2n);
  assert.equal(regs[125], 0n);
  assert.equal(regs[0], 1n);
  const over = blockCPU("66".repeat(16));
  assert.equal(over.run(3), 0n);
  assert.equal(over.regs[124], 3n);
  assert.equal(over.regs[16], over.base);
});

function cachePage(e, va, host, rights = 3n) {
  const words = new BigUint64Array(e.memory.buffer);
  const off = 256 + Number(((va >> 12n) ^ (va >> 18n)) & 63n);
  const stripe = words[126] + (((host >> 6n) ^ (host >> 14n)) & words[127]);
  words[off] = va | rights;
  words[off + 64] = host;
  words[off + 128] = stripe;
  return Number(stripe / 8n);
}

test("nonblocking page probes count usable permissions without measuring an ordinary move", () => {
  const va = 0x940006000n, host = 16384n;
  for (const trace of [0, 1]) {
    const e = instantiate({ trace, tagOffset: 2048, page: () => assert.fail("blocking lookup") });
    for (const rights of [1n, 2n, 3n]) {
      cachePage(e, va, host, rights);
      for (const access of [1n, 2n, 3n]) {
        const allowed = (rights & access) === access;
        assert.equal(e.cpuProbe(0n, va | access), allowed ? host : -1n);
      }
    }
    assert.equal(e.cpuProbe(0n, (va + 4096n) | 1n), -1n);
    cachePage(e, va, host | 1n);
    assert.equal(e.cpuProbe(0n, va | 2n), host | 1n);
    const counts = [..."UVWXYZ"].map(key => e["a" + key].value);
    assert.deepEqual(counts, [2n, 2n, 1n, 2n, 2n, 2n].map(n => n * BigInt(trace)));
    for (const key of "ABCDEFGHIJKLMNOPQRST") assert.equal(e["a" + key].value, 0n);
  }
});

test("Tier 0 streams refer only to operands from their current snapshot", () => {
  const { e, regs, base } = blockCPU("48 87 c1", { trace:0 }); // xchg rax, rcx
  const other = base + 0x4000n;
  function step(pc, source) {
    assert(e.selectPage(pc & ~4095n));
    regs.set([1n, 2n, 3n]);
    regs[16] = pc;
    assert.equal(e.f(0n, pc & ~4095n, 1n, 0n, 1n), 1n);
    assert.equal(regs[0], source);
    assert.equal(regs[16], pc + 3n);
  }
  const swap = Buffer.from("4887d0", "hex"); // xchg rax, rdx
  keepPage(e, Buffer.from("904887d0", "hex"), other, 1n, true);
  for (let i=0; i<5; ++i) {
    step(base, 2n);
    step(other + 1n, 3n);
  }
  step(base, 2n);
  keepPage(e, swap, base, 1n, true);
  step(base, 3n);
  assert.equal(e.park(), 2);
  assert.equal(e.resident(4), 0);
  keepPage(e, Buffer.from("4887c1", "hex"), base, 1n, true);
  step(base, 2n);
  e.dropPage(base);
  keepPage(e, swap, base, 1n, true);
  step(base, 3n);
});

test("retry runs stop at a different successor, a short tail, a changed epoch or a trap", () => {
  for (const [body,initial,epoch,budget,retired,pc,stop] of [
    ["ffc9 75fc cc", 4n, 1n, 256n, 8n, 4n, 1n],
    ["ffc9 75fc cc", 9n, 1n, 7n, 7n, 2n, 0n],
    ["ffc9 75fc cc", 9n, 2n, 256n, 2n, 0n, 1n],
    ["ffc9 cc", 9n, 1n, 256n, 2n, 3n, 11n],
  ]) {
    const {e,regs,base}=blockCPU(body,{epochAddress:2048n});
    new BigUint64Array(e.memory.buffer,2048,1)[0]=epoch;
    regs[1]=initial;
    assert.equal(e.retryBlock(base,budget,7),retired);
    assert.equal(regs[16],base+pc);
    assert.equal(regs[124],stop);
    assert.equal(regs[1],initial-(retired+1n)/2n);
  }
});

test("retry links expire on collisions, budget exits, code changes and exceptions", () => {
  let epoch=1n;
  const {e,regs,base}=blockCPU("ffc1 ebfc",{version:()=>epoch,codeCurrent:()=>true});
  const {f,stop}=entries(e), alias=base+0x4001n;
  const page=alias & ~4095n;
  e.bindFrame(0n);
  e.markJit(base,base,stop,0n,1,false,false,0);
  e.linkPage(page,epoch,f,false,false);
  e.markJit(page,alias,f,0n,1,false,false,17);
  function fail() {
    regs[16]=base;
    assert.equal(e.runChain(0n,64n,epoch,base),0n);
    assert.equal(regs[124],25n);
    assert.equal(e.emptyEntry(base),1);
  }
  fail();
  // A collision must discard the delay without erasing the new entry.
  regs[16]=alias;
  regs[5]=base;
  assert.equal(e.retryChain(1n,epoch,alias,base,7),1n);
  assert.equal(regs[3],17n);
  assert.equal(e.retryVisits(),0);
  assert.equal(e.inspectLink(alias,4),17n);
  fail();
  regs[1]=0n;
  assert.equal(e.retryChain(3n,epoch,base,base,7),3n);
  assert.equal(e.retryVisits(),2);
  assert.equal(regs[1],2n);
  assert.equal(regs[16],base+2n);
  assert.equal(regs[124],0n);
  fail();
  // A new code epoch between two edges terminates the replay too.
  ++epoch;
  assert.equal(e.retryChain(64n,epoch-1n,base,base,7),2n);
  assert.equal(e.retryVisits(),1);
  assert.equal(regs[1],3n);
  fail();
  // Stop on the original fault even if the delay had room for more.
  e.dropPage(base);
  keepPage(e,Buffer.from("cc","hex"),base,epoch,true);
  e.markJit(base,base,stop,0n,1,false,false,0);
  fail();
  assert.equal(e.retryChain(64n,epoch,base,base,7),1n);
  assert.equal(e.retryVisits(),1);
  assert.equal(regs[124],11n);
  assert.equal(regs[16],base+1n);
  fail();
});

test("short budget and guard retries reuse a bounded private tape without charging heat", () => {
  const { e, regs, base } = blockCPU("4887c1 4887d0 eb f8");
  const budget = -1, guard = -2;
  for (let i = 0; i < 50; i++) {
    regs.set([1n, 2n, 3n]);
    regs[16] = base;
    assert.equal(e.runPage(1n, budget, false), 1n);
    assert.deepEqual([...regs.slice(0, 3)], [2n, 1n, 3n]);
    assert.equal(e.runPage(4096n, guard, false), 2n);
    assert.deepEqual([...regs.slice(0, 3)], [3n, 1n, 2n]);
    assert.equal(regs[16], base);
  }
  assert.equal(e.directMetric(5), 2n);
  assert.equal(e.resident(2), 0);
  assert.equal(e.resident(4), 5);
  assert.equal(e.blockWeight(base, 0), 0n);
  assert.equal(e.runPage(3n, 1, false), 3n);
  assert.equal(e.runPage(3n, 1, false), 0n);
  assert.equal(regs[124], 22n);
  assert.equal(e.resident(2), 1);
  assert.equal(e.park(), 1);
  assert.equal(e.resident(4), 0);
  keepPage(e, Buffer.from("4887d0ebfb", "hex"), base, 2n, true);
  regs.set([1n, 2n, 3n]);
  regs[16] = base;
  assert.equal(e.runPage(1n, budget, false), 1n);
  assert.deepEqual([...regs.slice(0, 3)], [3n, 2n, 1n]);
  assert.equal(e.directMetric(5), 3n);
});

test("retry eviction gives the full tape budget back to normal warmup", () => {
  const { e, regs, base } = blockCPU("90".repeat(4096));
  for (const offset of [4088, 4080, 4072, 4064, 4056, 4048, 4040, 4032, 4024, 4016]) {
    regs[16] = base + BigInt(offset);
    assert.equal(e.runPage(1n, -1, false), 1n);
    assert(e.resident(4) <= 8 * 80);
  }
  assert(e.resident(4) > 0);
  regs[16] = base;
  assert.equal(e.runPage(1n, 4, false), 1n);
  assert.equal(e.resident(4), 4096);
  const decoded = e.directMetric(3);
  regs[16] = base + 4088n;
  assert.equal(e.runPage(1n, -1, false), 1n);
  assert.equal(e.resident(4), 4096);
  regs[16] = base;
  assert.equal(e.runPage(1n, 4, false), 1n);
  assert.equal(e.directMetric(3), decoded + 1n);
});

test("overlapping entry tapes are bounded without resetting branch history or heat", () => {
  const { e, regs, base, run } = blockCPU("75fe" + "90".repeat(4094));
  assert.equal(run(3, 4), 3n);
  const weight = e.blockWeight(base, 0);
  assert.equal(weight >> 49n, 3n);
  for (const offset of [2, 3, 20, 100]) {
    regs[16] = base + BigInt(offset);
    assert.equal(run(1, 4), 1n);
    assert.equal(regs[16], base + BigInt(offset + 1));
    assert(e.resident(4) <= 4096);
    assert.equal(e.blockWeight(base, 0), weight);
  }
  const prepared = e.directMetric(3);
  regs[16] = base;
  assert.equal(run(2, 4), 1n);
  assert.equal(e.directMetric(3), prepared);
  assert.equal(regs[124], 22n);
  assert.equal(e.blockWeight(base, 0) >> 49n, 4n);
});

test("Tier 0 evicts a hot stream only when the new tape cannot fit alongside it", () => {
  // The first NOP forces a cold 4096-instruction entry. The hot suffix
  // cannot remain live, even if installed in a ready slot.
  for (const trace of [0,1]) for (const wide of [false,true]) {
    const { e, base, regs, run } = blockCPU("90".repeat(4095)+"cc", { trace }, wide);
    const enter = offset => {
      regs[16] = base + BigInt(offset);
      assert.equal(run(1), 1n);
      assert.equal(regs[16], base + BigInt(offset + 1));
      assert(e.resident(4) <= 4096);
    };
    for (let i = 0; i < 8; ++i) enter(4092);
    assert.equal(e.resident(4), 4);
    enter(0);
    assert.equal(e.resident(4), 4096);
    enter(4092);
    assert.equal(e.resident(4), 4);
    if (trace) assert.equal(e.directMetric(3), 3n);
    for (const at of [4000,3500,3290,2240,1200,800]) enter(at);
    const prepared = e.directMetric(3);
    enter(4092);
    assert.equal(e.directMetric(3), prepared);
  }
});

for (const wide of [true, false]) {
  test((wide ? "AMD64" : "i386") + " shared tapes match the reference after eviction and remapping", () => {
    comparePreparedBlocks(module, wide, process.env.PULMU_FULL === "1", { sharedTapes:true });
  });
}

function sharedDecoder(memory, trace=1) {
  const cpu = instantiate({memory, trace});
  cpu.configure(trace,0,-1);
  cpu.useDecodeCache(4096n);
  return cpu;
}

test("shared tapes bind private operands, validate all bytes and keep mode and PC separate", () => {
  const memory = new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const control = new BigUint64Array(memory.buffer,4096,1);
  const regs = new BigUint64Array(memory.buffer,0,128);
  const creator = sharedDecoder(memory), peer = sharedDecoder(memory);
  const code = Buffer.from("4887c1b87856341283c00fcc","hex");
  const pc = 0x400000n;
  function run(e, body=code, wide=true, at=pc, n=50n, track=0n) {
    e.dropPage(at & ~4095n);
    keepPage(e,body,at & ~4095n,1n,wide);
    regs.fill(0n);
    regs.set([42n,12n,23n]);
    regs[16]=at;
    const retired=e.f(0n,at&~4095n,1n,track,n);
    return [retired,regs.slice()];
  }
  const initial=run(creator);
  assert.equal(initial[0],4n);
  assert.equal(initial[1][0],0x12345687n);
  assert.equal(initial[1][1],42n);
  assert.equal(initial[1][124],11n);
  assert.equal(creator.decodeMetric(0),0n);
  Atomics.store(control,0,8192n);
  assert.deepEqual(run(creator),initial);
  assert.equal(creator.decodeMetric(2),1n);
  assert.deepEqual(run(peer),initial);
  assert.equal(peer.decodeMetric(1),1n);
  for (const budget of [1n,2n,3n]) {
    assert.deepEqual(run(creator,code,true,pc,budget),run(peer,code,true,pc,budget));
  }
  const hits=peer.decodeMetric(1);
  const changed=Buffer.from(code);
  changed[2]=0xd0; // XCHG RAX,RDX
  assert.equal(run(peer,changed)[1][2],42n);
  assert.equal(peer.decodeMetric(1),hits);
  assert.deepEqual(run(creator),initial);
  assert.equal(run(peer,code,false)[0],5n);
  assert.equal(run(peer,code,true,pc+(1n<<32n))[1][16],pc+(1n<<32n)+12n);
  assert.equal(peer.decodeMetric(1),hits);
  assert.deepEqual(run(peer),initial);
  assert.equal(peer.decodeMetric(1),hits+1n);
  // A busy set is a local decode. No wait or unprotected publication.
  const guard=new Int32Array(memory.buffer,8192,1);
  Atomics.store(guard,0,1);
  assert.deepEqual(run(peer),initial);
  assert.equal(peer.decodeMetric(1),hits+1n);
  assert(peer.decodeMetric(3)>0n);
  assert.equal(Atomics.exchange(guard,0,0),1);
  assert.deepEqual(run(peer),initial);
  assert.equal(peer.decodeMetric(1),hits+2n);
});

test("a shared tape compares its exact instruction span including a discontiguous tail", () => {
  const memory = new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  new BigUint64Array(memory.buffer)[512]=8192n|3n;
  const cpu=sharedDecoder(memory), peer=sharedDecoder(memory);
  const base=0x401000n, regs=new BigUint64Array(memory.buffer,0,128);
  function enter(e, code, offset, budget=1n) {
    e.dropPage(base);
    keepPage(e, code, base, 1n, true);
    regs.fill(0n);
    regs[16]=base+BigInt(offset);
    return e.f(0n,base,1n,0n,budget);
  }
  const bytes=Buffer.alloc(4100,0x90);
  bytes.write("b878563412",4095,"hex");
  assert.equal(enter(cpu,bytes,4095),1n);
  assert.equal(enter(peer,bytes,4095),1n);
  assert.equal(regs[0],0x12345678n);
  assert.equal(peer.decodeMetric(1),1n);
  assert.equal(enter(peer,bytes.subarray(0,4099),4095),0n);
  assert.equal(regs[124],2n);
  assert.equal(peer.decodeMetric(1),1n);
  bytes[4099]^=0x80;
  assert.equal(enter(peer,bytes,4095),1n);
  assert.equal(regs[0],0x92345678n);
  assert.equal(peer.decodeMetric(1),1n);
  for (const length of [1,2,3,4,5,7,8,9,15,16,17,23,31,32,33,96,211,399]) {
    const code=Buffer.alloc(length+1,0x90);
    code[length-1]=0xcc;
    const budget=BigInt(length+1), n=BigInt(length);
    assert.equal(enter(cpu,code,0,budget),n);
    const hits=peer.decodeMetric(1);
    code[length]=0xcc; // outside the terminal instruction
    assert.equal(enter(peer,code,0,budget),n);
    assert.equal(peer.decodeMetric(1),hits+1n);
    code[length-1]=0x90;
    assert.equal(enter(peer,code,0,budget),n+1n);
    assert.equal(peer.decodeMetric(1),hits+1n);
  }
});

test("a cached x87 span samples each CPU's own control word", () => {
  const memory = new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  new BigUint64Array(memory.buffer)[512]=8192n;
  const base=0x410000n, regs=new BigUint64Array(memory.buffer,0,128);
  const body=Buffer.from("d9e8d9e0ddd8cc","hex"); // FLD1, FCHS, FSTP ST(0)
  for (const [i,cw] of [0x7f,0x37f,0x7e,0x7f].entries()) {
    const cpu=sharedDecoder(memory);
    keepPage(cpu,body,base,1n,false,true);
    regs.fill(0n);
    regs[16]=base;
    regs[59]=BigInt(cw);
    regs[60]=0x20n;
    regs[61]=0xffffn;
    assert.equal(cpu.f(0n,base,1n,12n,4n),4n);
    assert.equal(regs[124],11n);
    assert.equal(cpu.decodeMetric(1),i ? 1n : 0n);
    assert.equal(cpu.localEdges(base),1);
    assert.equal(cpu.baselineHint(0),0x4003000 | (cw===0x7e ? 0x20000 : cw===0x37f ? 0x10000 : 0));
  }
});

test("the shared decoder ages cold ways and ignores oversized blocks", () => {
  const memory = new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  new BigUint64Array(memory.buffer)[512]=8192n;
  const regs=new BigUint64Array(memory.buffer,0,128);
  const e=sharedDecoder(memory);
  const simple=Buffer.from("ffc0cc","hex");
  function visit(i, code=simple) {
    const pc=0x1000n*BigInt(i+1);
    e.dropPage(pc);
    keepPage(e,code,pc,1n,true);
    regs.fill(0n);
    regs[16]=pc;
    assert.equal(e.f(0n,pc,1n,0n,2n),2n);
    if (code===simple) assert.equal(regs[0],1n);
  }
  for (let i=0;i<16;i++) visit(i);
  assert.equal(e.decodeMetric(2),16n);
  assert.equal(e.decodeMetric(4),0n);
  for (let i=0;i<16;i++) visit(0);
  assert.equal(e.decodeMetric(1),16n);
  assert.equal(e.decodeMetric(5),15n);
  visit(16);
  assert.equal(e.decodeMetric(4),1n);
  visit(0);
  assert.equal(e.decodeMetric(1),17n);
  visit(1);
  assert.equal(e.decodeMetric(1),17n);
  const fills=e.decodeMetric(2);
  visit(0,Buffer.alloc(4096,0x90));
  assert.equal(e.decodeMetric(2),fills);
  visit(0);
  assert.equal(e.decodeMetric(1),18n);
});

test("workers racing to replace one decode set never execute another CPU's handler arguments", {timeout:30000}, async t => {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  new BigUint64Array(memory.buffer)[512]=8192n;
  const shared=new Int32Array(memory.buffer,2048,4);
  const workers=[0,1].map(id => new Worker(`
    const {workerData, parentPort}=require("node:worker_threads");
    {
    const {module,memory,id}=workerData;
    const shared=new Int32Array(memory.buffer,2048,4);
    const frame=id*1024, f=new BigUint64Array(memory.buffer,frame,128);
    const instantiate=${instantiate.toString()};
    const cpu=(${sharedDecoder.toString()})(memory);
    const keepPage=${keepPage.toString()};
    const pc=0x1000n;
    const code=Buffer.from(id ? "4887c1b834120000cc" : "4887d0b8efbe0000cc","hex");
    if (Atomics.add(shared,0,1)===1) Atomics.notify(shared,0);
    while (Atomics.load(shared,0)<2) Atomics.wait(shared,0,1,500);
    for (let n=0;n<5000;n++) {
      cpu.dropPage(pc);
      code[4]=n>>3;
      keepPage(cpu,code,pc,1n,true);
      f.set([42n,56n,71n]);
      f[16]=pc;
      if (cpu.f(BigInt(frame),pc,1n,0n,3n)!==3n || f[124]!==11n || f[16]!==pc+9n ||
          f[0]!==BigInt((id?0x1200:0xbe00)|((n>>3)&255)) || f[1]!== (id?42n:56n) || f[2]!== (id?71n:42n))
        throw Error("mixed decode at " + n);
    }
    parentPort.postMessage([cpu.decodeMetric(0),cpu.decodeMetric(1)]);
    }
  `,{eval:true,workerData:{id,module,memory}}));
  t.after(()=>Promise.all(workers.map(w=>w.terminate())));
  await Promise.all(workers.map(worker=>new Promise((resolve,reject)=>{
    let probes;
    worker.on("message",value=>{probes=value;});
    worker.on("error",reject);
    worker.on("exit",status=>status===0 && probes?.[0]===5000n && probes[1]>0n ? resolve() : reject(Error("missing decode probes")));
  })));
  assert.equal(new Int32Array(memory.buffer,8192,1)[0],0);
});

test("Tier 0 summarizes only complete countdown trips before a promotion boundary", () => {
  const { e, regs, base, run } = blockCPU("48 01 c8 48 ff c9 75 f8 90");
  regs[1] = 100n;
  assert.equal(run(1000, 20), 60n);
  assert.equal(regs[124], 22n);
  assert.equal(regs[16], base);
  assert.equal(regs[1], 80n);
  assert.equal(regs[0], 1810n);
  assert.equal(e.jitCounter(14), 42n);
  e.deferJit(base, base, true);
  assert.equal(run(240, 20), 240n);
  assert.equal(regs[16], base + 8n);
  assert.equal(regs[0], 5050n);
  assert.equal(regs[1], 0n);
  assert.equal(regs[20], 1n);
  assert.equal(e.jitCounter(13), 240n);
  assert.equal(e.jitCounter(22), 100n);
});

test("short independent countdowns saturate heat and report every observed branch", () => {
  // ADD EAX,EDX / XOR RBX,RDX / DEC ECX / JNZ header
  for (const budget of [27, 28]) {
    const { e, regs, base, run } = blockCPU("01d0 4831d3 ffc9 75f7 cc");
    regs[0] = 0xfffffffdn;
    regs[1] = 7n;
    regs[2] = 3n;
    regs[3] = 1n;
    const complete = budget === 28;
    assert.equal(run(budget, 2), complete ? 28n : 8n);
    assert.equal(regs[16], complete ? base + 9n : base);
    assert.equal(regs[0], complete ? 18n : 3n);
    assert.equal(regs[1], complete ? 0n : 5n);
    assert.equal(regs[3], complete ? 2n : 1n);
    assert.equal(regs[124], complete ? 0n : 22n);
    const weight = e.blockWeight(base, 0);
    assert.equal((weight >> 12n) & 16383n, 2n);
    assert.equal((weight >> 35n) & 16383n, complete ? 6n : 2n);
    assert.equal(weight >> 49n, complete ? 7n : 2n);
    assert.equal(e.jitCounter(14), complete ? 20n : 0n);
  }
});

test("Tier 0 releases a leased record at a precise budget and before a tag miss", () => {
  let locked;
  const { e, regs, base, run } = blockCPU("48 8b 03 48 ff c9 75 f8 90", {
    tagOffset: 2048, page() { locked = words[stripe] & 1n; return -1n; },
  });
  const words = new BigUint64Array(e.memory.buffer);
  const stripe = cachePage(e, 0x3000n, 8192n);
  regs[3] = 0x3000n;
  regs[1] = 100n;
  words[1024] = 0xcafen;
  assert.equal(run(90), 90n);
  assert.equal(regs[16], base);
  assert.equal(regs[0], 0xcafen);
  assert.equal(regs[1], 70n);
  assert.equal(words[stripe], 2n);
  assert.equal(e.jitCounter(14), 75n);
  regs[3] = 0x4000n;
  assert.equal(run(90), 0n);
  assert.equal(locked, 0n);
  assert.equal(regs[124], 7n);
  assert.equal(regs[125], 0x4000n);
  assert.equal(words[stripe], 2n);
});

test("Tier 0 groups consecutive PUSH and POP operations without copying registers", () => {
  const { e, regs, run } = blockCPU("53 50 59 5a c2 08 00", { tagOffset: 2048 });
  const words = new BigUint64Array(e.memory.buffer);
  const stripe = cachePage(e, 0x3000n, 8192n);
  regs[3] = 0x100n;
  regs[0] = 0x200n;
  regs[4] = 0x3100n;
  words[1056] = 0xb000n;
  assert.equal(run(12), 5n);
  assert.equal(regs[1], 0x200n);
  assert.equal(regs[2], 0x100n);
  assert.equal(regs[4], 0x3110n);
  assert.equal(regs[16], 0xb000n);
  assert.equal(regs[124], 1n);
  assert.equal(words[stripe], 2n);
  assert.equal(e.directMetric(2), 0n);
});

test("Tier 0 hands cached groups to compiled entries even after snapshot eviction", () => {
  const code = Buffer.alloc(4096, 0xcc);
  const offsets = [63n, 64n, 127n, 128n, 4095n];
  for (const pc of offsets) code[Number(pc)] = 0x90;
  for (const dense of [false, true]) {
    const { e, regs, base, run } = blockCPU(code.toString("hex"), { trace: 0 });
    const { f } = entries(e);
    e.linkPage(base, 1n, f, dense, false);
    for (const pc of offsets) {
      regs[16] = base + pc;
      assert.equal(run(1), 1n);
      regs[16] = base + pc;
      assert.equal(run(1), 1n);
      e.markJit(base, base + pc, f, 0n, dense ? 3 : 1, dense, false, 0);
      regs[16] = base + pc;
      assert.equal(run(2), 0n);
      assert.equal(regs[124], 22n);
    }
    assert.equal(e.park(), 1);
    const ptr = e.reserveCode(4096);
    new Uint8Array(e.state.buffer, ptr, 4096).set(code);
    e.keepPage(base, 1n, true, false);
    for (const pc of offsets) {
      regs[16] = base + pc;
      assert.equal(run(2), 0n);
      assert.equal(regs[124], 22n);
      assert.equal(run(1, -1), 1n);
      assert.equal(regs[16], base + pc + 1n);
    }
  }
});

test("registry reuses slots and invalidates the exact PC at unchanged epoch", () => {
  const e = instantiate();
  const other = instantiate();
  const base = 0x5000n, pc = base + 19n;
  assert.equal(e.linkPage(base, 42n, e.f, false, false), 0);
  e.markJit(base, pc, e.f, 5n, 1, false, false, 12);
  const id = e.refill(pc, 42n, 0n);
  assert.equal(e.targets.get(id), e.f);
  assert.equal(e.inspectLink(pc, 4), 12n);
  e.markRegion(base, pc, other.f, 0x2000n, 26);
  assert.equal(e.inspectLink(pc, 5), 0n);
  assert.equal(e.refill(pc, 42n, 0n), id);
  assert.equal(e.targets.get(id), other.f);
  assert.equal(e.inspectLink(pc, 3), 0x2000n);
  assert.equal(e.inspectLink(pc, 4), 26n);
  e.dropPage(base);
  assert.equal(e.targets.get(id), null);
  assert.equal(e.refill(pc, 42n, 0n), 0);
  e.linkPage(base, 43n, e.f, false, false);
  e.markBound(base, pc, e.f, 0x140n, 0x180n, 7n);
  assert.equal(e.refill(pc, 43n, 0n), id);
  assert.equal(e.boundValue(base, pc, true), 0x140n);
  assert.equal(e.boundValue(base, pc, false), 0x180n);
  e.clearPages();
  assert.equal(e.targets.get(id), null);
  assert.equal(e.resident(3), 0);
});

test("dispatch preserves full origins and arguments through accounting and same-address relinking", () => {
  const e = instantiate({ trace: 1 });
  e.configure(true, false, -1);
  const { f } = entries(e);
  const base = 0x14000d000n, pc = base + 53n;
  const regs = new BigUint64Array(e.memory.buffer, 1024, 128);
  regs[5] = regs[16] = pc;
  e.bindFrame(1024n);
  e.linkPage(base, 1n, f, false, false);
  for (const [origin, arg] of [
    [base, 0n], [base, 65535n], [base, 65536n], [base, 0x8000000000000001n],
    [base + 1n, 0n], [base - 4096n, 17n], [base + 8192n, 0xffffffffffffffffn],
    [base, 37n],
  ]) {
    e.markBound(base, pc, f, origin, arg, 2n);
    assert.equal(e.runChain(1024n, 4n, 1n, pc), 4n);
    assert.deepEqual([...regs.slice(1, 5)], [origin, 1n, arg, 1n]);
    assert.equal(BigInt.asUintN(64, e.inspectLink(pc, 3)), origin);
    assert.equal(BigInt.asUintN(64, e.inspectLink(pc, 4)), arg);
  }
  e.markJit(base, pc, f, 1n, 1, false, true, 65535);
  assert.equal(e.runChain(1024n, 4094n, 1n, pc), 4094n);
  assert.deepEqual([...regs.slice(1, 5)], [base, 1n, 65535n, 1n]);
  assert.equal(e.jitCounter(1), 4094n + 8n * 4n);
});

test("colliding dispatch targets keep exact budgets and retire the right entry after replacement", () => {
  let epoch = 1n;
  const e = instantiate({ trace: 1, version: () => epoch, codeCurrent: () => true });
  e.configure(true, false, -1);
  const { f, stop } = entries(e);
  const regs = new BigUint64Array(e.memory.buffer, 1024, 128);
  e.bindFrame(1024n);
  // These addresses map to the same first slot.
  const a = 0x140000123n, b = 0x140004122n;
  const pa = a & ~4095n, pb = b & ~4095n;
  for (const [pc, base, label] of [[a, pa, 17], [b, pb, 32]]) {
    e.linkPage(base, epoch, f, false, false);
    e.markJit(base, pc, f, 2n, 1, false, false, label);
  }
  function run(pc, base, arg) {
    regs[5] = regs[16] = pc;
    assert.equal(e.runChain(1024n, 1n, epoch, pc), 1n);
    assert.deepEqual([...regs.slice(1, 5)], [base, epoch, arg, 1n]);
  }
  run(a, pa, 17n);
  run(b, pb, 32n);
  run(a, pa, 17n);
  run(b, pb, 32n);
  assert.equal(e.jitCounter(4), 4n);
  assert.equal(e.jitCounter(1), 4n);
  assert.equal(e.jitMetric(0, 0), 2n);
  assert.equal(e.jitMetric(1, 0), 2n);
  epoch = 2n;
  run(a, pa, 17n);
  run(b, pb, 32n);
  e.markRegion(pa, a, stop, pb, 0);
  regs[16] = a;
  assert.equal(e.runChain(1024n, 1n, epoch, a), 0n);
  assert.equal(regs[124], 25n);
  run(b, pb, 32n);
  e.dropPage(pa);
  assert.equal(e.refill(a, epoch, 0n), 0);
  run(b, pb, 32n);
  e.dropPage(pb);
  assert.equal(e.refill(b, epoch, 0n), 0);
  assert.equal(e.jitMetric(0, 0), 3n);
  assert.equal(e.jitMetric(1, 0), 5n);
});

test("registry shares dense AOT targets and repairs a single entry independently", () => {
  const e = instantiate();
  const base = 0x10000n;
  assert.equal(e.linkPage(base, 2n, e.f, true, false), 1);
  for (const off of [0n, 64n, 4095n])
    e.markJit(base, base + off, e.f, 0n, 3, true, false, 0);
  const id = e.refill(base, 2n, 0n);
  assert.equal(e.refill(base + 4095n, 2n, 0n), id);
  assert.equal(e.refill(base + 64n, 2n, 0n), id);
  e.markJit(base, base + 64n, e.f, 0n, 1, false, false, 0);
  const repair = e.refill(base + 64n, 2n, 0n);
  assert.notEqual(repair, id);
  assert.equal(e.refill(base, 2n, 0n), id);
  assert.equal(e.resident(3), 3);
  e.dropPage(base);
  for (const slot of [id, repair]) assert.equal(e.targets.get(slot), null);
});

test("registry validates every dependency before reusing a mapping proof", () => {
  let valid = false;
  const seen = [];
  const e = instantiate({ codeCurrent(base, epoch) {
    seen.push([base, epoch]);
    return base !== 0x9000n || valid;
  }});
  const base = 0x8000n;
  e.linkPage(base, 7n, e.f, false, true);
  e.markRegion(base, base, e.f, base, 0);
  e.borrow(base, 0x9000n);
  assert.equal(e.refill(base, 8n, 2n), 0);
  assert.deepEqual(seen, [[base, 7n], [0x9000n, 7n]]);
  valid = true;
  assert.ok(e.refill(base, 8n, 2n) > 0);
  assert.equal(seen.length, 4);
  assert.ok(e.refill(base, 9n, 2n) > 0);
  assert.equal(seen.length, 4);
  valid = false;
  assert.equal(e.refill(base, 10n, 3n), 0);
  assert.equal(seen.length, 6);
});

test("short installed entries follow the actual return PC, current slot and live epoch", () => {
  let mapping = 17n;
  const e = instantiate({
    epochAddress: 2048n, mappingEpoch: () => mapping, codeCurrent: () => mapping === 17n,
    version() { assert.fail("unexpected version callback"); },
  });
  const { edge, stop } = entries(e);
  const frame = new BigUint64Array(e.memory.buffer);
  const a = 0x140000123n, b = 0x140002843n, c = 0x24000f123n;
  const colliding = 0x140004122n; // same link slot as a
  function install(pc, next, delay = 0n) {
    const page = pc & ~4095n;
    e.linkPage(page, 1n, edge, false, false);
    e.markBound(page, pc, edge, pc + 12n, next, delay);
  }
  // Two independent callers, a colliding caller and a shared callee.
  for (const pc of [a, c, colliding]) install(pc, b);
  install(b, 0n);
  function run(caller, budget, signal = 0n) {
    frame.fill(0n, 0, 128);
    frame[16] = frame[5] = caller;
    frame[6] = signal;
    frame[256] = 1n;
    return e.runChain(0n, budget, 1n, caller);
  }
  for (const caller of [a, a, c, a, colliding, a, c]) {
    for (const budget of [0n, 1n, 2n, 3n, 64n, 65n, 4095n]) {
      assert.equal(run(caller, budget), budget);
      assert.equal(frame[0], budget);
      if (budget) assert.deepEqual([...frame.slice(1, 5)], [
        (budget % 2n ? caller : b) + 12n, 1n, budget % 2n ? b : 0n, 1n,
      ]);
      assert.equal(frame[16], budget % 2n ? b : caller);
      assert.equal(frame[124], 0n);
    }
  }
  for (const after of [1n, 2n, 3n, 65n, 4094n]) {
    assert.equal(run(c, 10000n, after), after);
    assert.equal(frame[0], after);
    assert.equal(frame[16], after % 2n ? b : c);
    assert.equal(frame[4], 10001n - after);
    assert.equal(frame[124], 1n);
  }
  // Replacing a target reuses its function slot at the very same epoch.
  e.markRegion(b & ~4095n, b, stop, b, 0);
  assert.equal(run(c, 20n), 1n);
  assert.equal(frame[16], b);
  assert.equal(frame[124], 25n);
  assert.equal(e.emptyEntry(b), 1);
  install(b, 0n, 4n);
  assert.equal(run(c, 7n), 7n);
  assert.equal(e.hotCount(), 0);
  assert.equal(run(c, 2n), 2n);
  assert.equal(e.hotCount(), 1);
  assert.equal(e.takeHot(), b);
  e.dropPage(b & ~4095n);
  assert.equal(run(c, 20n), 1n);
  assert.equal(frame[16], b);
  mapping++;
  frame[256] = 2n;
  frame[16] = c;
  assert.equal(e.runChain(0n, 20n, 2n, c), 0n);
});

test("unmetered calls still sample both directions of a repeated pair", () => {
  const e = instantiate();
  const { edge } = entries(e);
  const a = 0x12000n, b = 0x16000n;
  const regs = new BigUint64Array(e.memory.buffer);
  for (const [pc, next] of [[a, b], [b, a]]) {
    e.linkPage(pc, 1n, edge, false, false);
    e.markJit(pc, pc, edge, 0n, 1, false, true, Number(next));
  }
  const n = 16n * 4093n + 1n;
  regs[16] = a;
  assert.equal(e.runChain(0n, n, 1n, a), n);
  assert.equal(regs[16], b);
  assert.equal(e.pairCount(), 2);
  assert.deepEqual([e.takePair(), e.takePair(), e.takePair(), e.takePair()], [a, b, b, a]);
});

test("only successful linked edges advance the sample period across slices", () => {
  const e = instantiate({
    epochAddress: 2048n, mappingEpoch: () => 3n, codeCurrent: () => true,
    version() { assert.fail("unexpected version callback"); },
  });
  const { edge } = entries(e);
  const a = 0xf1000000n, b = a + 0x2000n, period = 4093n;
  const regs = new BigUint64Array(e.memory.buffer);
  regs[256] = 1n;
  for (const [pc, next] of [[a, b], [b, a]]) {
    e.linkPage(pc, 1n, edge, false, false);
    e.markJit(pc, pc, edge, 0n, 1, false, true, Number(next));
  }
  function run(pc, n) {
    regs[16] = pc;
    return e.runChain(0n, n, regs[256], pc);
  }
  // The last body retires, but its successor is in a different epoch.
  regs[6] = period;
  assert.equal(run(a, period + 3n), period);
  assert.equal(regs[256], 2n);
  assert.equal(regs[16], b);
  assert.equal(e.exitEntry(), a);
  assert.equal(run(b, 0n), 0n);
  assert.equal(run(b, 1n), 1n);
  // One more transition samples a -> b. The next fourteen periods
  // alternate, so only that direction has eight observations.
  const n = 14n * period + 2n;
  assert.equal(run(a, n), n);
  assert.equal(e.pairCount(), 1);
  assert.deepEqual([e.takePair(), e.takePair()], [b, a]);
  assert.equal(run(a, period), period);
  assert.equal(e.pairCount(), 0);
  assert.equal(run(b, 2n), 2n);
  assert.equal(e.pairCount(), 1);
  assert.deepEqual([e.takePair(), e.takePair()], [a, b]);
});

test("unmetered calls keep full arguments across reuse of the last link slot", () => {
  const e = instantiate({ epochAddress: 2048n, mappingEpoch: () => 2n, codeCurrent: () => true });
  const { f } = entries(e);
  const regs = new BigUint64Array(e.memory.buffer);
  const base = 0x3000n, pc = 0x3fffn;
  e.linkPage(base, 7n, f, false, false);
  for (const arg of [0n, 65535n, 65536n, 0xffffffffffff0001n, 0xffffffffffffffffn, 19n]) {
    const origin = 0x4000100000000000n | arg;
    e.markBound(base, pc, f, origin, arg, 0n);
    for (const epoch of [7n, 8n]) {
      regs[256] = epoch;
      regs[5] = regs[16] = pc;
      assert.equal(e.runChain(0n, 8194n, epoch, pc), 8194n);
      assert.deepEqual([...regs.slice(1, 5)], [origin, epoch, arg, 1n]);
      assert.equal(BigInt.asUintN(64, e.inspectLink(pc, 4)), arg);
    }
  }
});

test("a return through an unresolved link can subsequently resolve PC zero", () => {
  const e = instantiate();
  const { edge } = entries(e);
  const frame = new BigUint64Array(e.memory.buffer);
  const a = 0x12000n, b = 0x14000n, missing = 0x19400n;
  for (const [pc, target] of [[a, b], [b, 0n], [0n, a]]) {
    e.linkPage(pc, 1n, edge, false, false);
    e.markBound(pc, pc, edge, pc + 17n, target, 0n);
  }
  for (let i = 0; i < 4; ++i) {
    frame[16] = a;
    frame[5] = missing;
    assert.equal(e.runChain(0n, 5n, 1n, a), 2n);
    assert.equal(frame[16], missing);
    frame[16] = a;
    frame[5] = 0n;
    assert.equal(e.runChain(0n, 3n, 1n, a), 3n);
    assert.equal(frame[16], a);
    assert.deepEqual([...frame.slice(1, 4)], [17n, 1n, a]);
  }
});

test("dispatcher passes origin, epoch, argument and budget through a bounded typed loop", () => {
  const e = instantiate({ trace: 1 });
  e.configure(true, false, -1);
  const { f, stop } = entries(e);
  const base = 0x23000n, pc = base + 19n;
  const regs = new BigUint64Array(e.memory.buffer, 1024, 128);
  regs[5] = regs[16] = pc;
  e.bindFrame(1024n);
  e.linkPage(base, 1n, f, false, false);
  e.markJit(base, pc, f, 5n, 1, false, true, 17);
  assert.equal(e.runChain(1024n, 10000n, 1n, pc), 10000n);
  assert.deepEqual([...regs.slice(0, 5)], [10000n, base, 1n, 17n, 1n]);
  assert.equal(e.jitCounter(0), 10000n);
  assert.equal(e.jitCounter(1), 10000n);
  assert.equal(e.jitCounter(4), 1n);
  assert.equal(e.hotCount(), 1);
  assert.equal(e.takeHot(), pc);
  assert.equal(e.edgeCount(), 2);
  assert.equal(e.jitMetric(0, 0), 10000n);
  e.markRegion(base, pc, stop, base - 4096n, 0);
  assert.equal(e.runChain(1024n, 30n, 1n, pc), 0n);
  assert.equal(regs[124], 25n);
  assert.equal(e.jitMetric(1, 3), 1n);
  e.markRegion(base, pc, f, base - 4096n, 3);
  assert.equal(e.runChain(1024n, 2n, 1n, pc), 2n);
  assert.equal(regs[1], base - 4096n);
  assert.equal(regs[3], 3n);
  assert.equal(e.jitCounter(2), 2n);
  assert.equal(e.runWarm(1024n, 2n, 1n, pc), 0n);
});

test("a paid link regains the same dispatch permissions as a fresh refill", () => {
  const base = 0x23000n, pc = base + 19n, fast = 1n << 45n;
  for (const mode of ["fixed", "shared", "polling", "trace", "local"]) {
    const trace = mode === "trace";
    const e = instantiate({
      epochAddress: mode === "local" ? 0n : 2048n, mappingEpoch: () => 4n,
      trace: Number(trace), codeCurrent: () => mode === "fixed" || trace,
    });
    e.configure(trace, false, -1);
    const { f } = entries(e), regs = new BigUint64Array(e.memory.buffer);
    regs[5] = regs[16] = pc;
    regs[256] = 1n;
    e.linkPage(base, 1n, f, false, false);
    e.markJit(base, pc, f, 3n, 1, false, false, 0, mode === "polling");
    const run = n => assert.equal(e.runChain(0n, n, 1n, pc), n, mode);
    run(2n);
    assert.equal(e.inspectLink(pc, 5) & fast, 0n, mode);
    assert.equal(e.hotCount(), 0);
    run(1n);
    assert.equal(e.takeHot(), pc);
    const paid = e.inspectLink(pc, 5);
    assert.equal(paid & fast, trace || mode === "shared" ? 0n : fast, mode);
    // A mutable mapping without a polling callee must still stop at 64.
    regs[5] = base + 8192n;
    assert.equal(e.runChain(0n, 4096n, 1n, pc), 1n);
    assert.equal(regs[4], mode === "shared" ? 64n : 4096n, mode);
    assert(e.refill(pc, 1n, 4n) > 0);
    assert.equal(e.inspectLink(pc, 5), paid, mode);
    if (trace) assert.equal(e.jitMetric(0, 0), 4n);
    // Rebinding starts a new balance at the same address.
    e.markJit(base, pc, f, 8n, 1, false, false, 0);
    assert.equal(e.inspectLink(pc, 5), 0n);
    assert(e.refill(pc, 1n, 4n) > 0);
    assert.equal(e.inspectLink(pc, 5) & fast, 0n);
  }
});

test("only proven immutable entries and all of their inlined pages can skip epoch polls", () => {
  for (const mode of ["private", "mutable", "unknown", "mixed", "stable"]) {
    const seen = [], base = 0x23000n;
    const e = instantiate({
      epochAddress: 2048n, mappingEpoch: () => 5n,
      version() { assert.fail("unexpected version callback"); },
      codeCurrent(at, epoch) {
        seen.push([at, epoch]);
        return mode !== "mutable" && !(mode === "mixed" && at !== base);
      },
    });
    const { f } = entries(e);
    const regs = new BigUint64Array(e.memory.buffer);
    const deps = !["private", "mutable"].includes(mode);
    e.linkPage(base, 7n, f, false, deps);
    e.markRegion(base, base, f, base, 0);
    if (deps && mode !== "unknown") e.borrow(base, base + 4096n);
    const stable = mode === "private" || mode === "stable";
    for (const n of [17n, 64n, 65n, 4096n]) {
      regs[16] = base;
      regs[5] = base + 8192n;
      regs[256] = 7n;
      assert.equal(e.runChain(0n, n, 7n, base), 1n, mode);
      assert.equal(regs[4], stable || n < 64n ? n : 64n, mode);
      assert.equal(e.inspectLink(base, 2), stable ? 5n : 0n, mode);
    }
    assert.deepEqual(seen, deps && mode !== "unknown"
      ? [[base, 7n], [base + 4096n, 7n]] : [[base, 7n]], mode);
  }
});

test("the polling budget preserves replenishment, exact traps and the last partial trip", () => {
  for (const stable of [false, true]) {
    const opts = { epochAddress: 2048n, mappingEpoch: () => 4n, codeCurrent: () => stable };
    const { e, regs, base } = blockCPU("ff c1 eb fc", opts);
    const word = new BigUint64Array(e.memory.buffer, 2048, 1);
    word[0] = 1n;
    assert.equal(e.runPage(257n, 0, false), stable ? 257n : 64n);
    assert.equal(regs[124], stable ? 0n : 1n);
    regs[1] = 0n;
    regs[16] = base;
    assert.equal(e.runPage(257n, 0, true), 257n);
    assert.equal(regs[1], 129n);
    assert.equal(regs[16], base + 2n);
    assert.equal(regs[124], 0n);
    const trap = blockCPU("90".repeat(63) + "cc", opts);
    new BigUint64Array(trap.e.memory.buffer, 2048, 1)[0] = 1n;
    assert.equal(trap.e.runPage(3072n, 0, true), 64n);
    assert.equal(trap.regs[16], trap.base + 64n);
    assert.equal(trap.regs[124], 11n);
  }
});

test("dispatcher checks the live epoch between entries and drains pending work first", () => {
  const e = instantiate({ epochAddress: 1024n, version() { assert.fail("direct epoch missed"); } });
  const { f } = entries(e);
  const regs = new BigUint64Array(e.memory.buffer);
  const pc = 0xabc000n;
  regs[16] = regs[5] = pc;
  e.linkPage(pc, 9n, f, false, false);
  e.markBound(pc, pc, f, pc + 12n, 77n, 0n);
  regs[128] = 9n;
  assert.equal(e.runWarm(8n, 100n, 9n, pc), 0n);
  e.pendingLinks(true);
  assert.equal(e.runWarm(0n, 100n, 9n, pc), 0n);
  e.pendingLinks(false);
  assert.equal(e.runWarm(0n, 3n, 9n, pc), 3n);
  assert.equal(regs[3], 77n);
  regs[128] = 10n;
  assert.equal(e.runChain(0n, 8n, 9n, pc), 1n);
  assert.equal(e.runChain(0n, 8n, 10n, pc), 0n);
  e.validatePage(pc, 10n, 0n);
  assert.equal(e.runChain(0n, 8n, 10n, pc), 8n);
  assert.equal(regs[0], 12n);
  assert.equal(regs[2], 10n);
});

test("dispatcher alternates Tier 0 and compiled entries without saving register banks", () => {
  const { e, regs, base } = blockCPU("ff c6 e9 f9 0f 00 00"); // inc esi, jmp 0x2000
  const { f } = entries(e);
  const peer = base + 4096n;
  regs[5] = base;
  e.linkPage(peer, 1n, f, false, false);
  e.markJit(peer, peer, f, 0n, 3, false, false, 0);
  assert.equal(e.runPage(30n, 0, true), 30n);
  assert.equal(regs[6], 10n);
  assert.equal(regs[0], 10n);
  assert.equal(regs[16], base);
  assert.equal(e.directMetric(0), 10n);
  assert.equal(e.directMetric(1), 20n);
  assert.equal(e.jitCounter(3), 10n);
  assert.equal(e.jitCounter(5), 9n);
  assert.equal(e.jitCounter(6), 18n);
  assert.equal(e.jitCounter(8) + e.jitCounter(9), 0n);
  assert.equal(e.park(), 1);
  assert.equal(e.runChain(0n, 5n, 1n, base), 0n);
  assert.equal(e.runChain(0n, 5n, 1n, peer), 1n);
  assert.equal(regs[16], base);
});

test("a warm link observes the live threshold and is dropped when compilation is cancelled", () => {
  for (const trace of [0, 1]) {
    const { e, regs, base } = blockCPU("ff c6 e9 f9 0f 00 00", { trace });
    const peer = base + 4096n;
    assert.equal(e.runPage(3n, 2, true), 2n);
    assert.equal(e.continuation(base, true), peer);
    regs[16] = base;
    assert.equal(e.runChain(0n, 3n, 1n, base), 2n);
    assert.equal(regs[6], 2n);
    regs[16] = base;
    regs[124] = 0n;
    const before = regs.slice();
    assert.equal(e.runChain(0n, 3n, 1n, base), 0n);
    assert.deepEqual(regs, before);
    e.deferJit(base, base, true);
    assert.equal(e.runChain(0n, 3n, 1n, base), 2n);
    assert.equal(regs[6], 3n);
    e.deferJit(base, base, false);
    regs[16] = base;
    assert.equal(e.runChain(0n, 3n, 1n, base), 0n);
    assert.equal(regs[6], 3n);
    assert.equal(e.runPage(3n, 2, true), 2n);
    assert.equal(regs[6], 4n);
  }
});

test("a linked heat decision survives the zero-retirement handoff to the compiler", () => {
  for (const trace of [0, 1]) {
    let calls = 0;
    const { e, regs, base } = blockCPU("ffc6 e9f90f0000", { trace,
      heat(_pc, visits) { return ++calls === 1 ? visits : 4096; },
    });
    for (let n = 0; n < 64; ++n) {
      regs[16] = base;
      assert.equal(e.runPage(2n, 4096, true), 2n);
    }
    regs[16] = base;
    const before = regs.slice();
    assert.equal(e.runChain(0n, 3n, 1n, base), 0n);
    assert.deepEqual(regs, before);
    assert.equal(calls, 1);
    assert.equal(e.runPage(2n, 4096, true), 0n);
    assert.equal(regs[124], 22n);
    assert.equal(calls, 1);
    e.deferJit(base, base, true);
    assert.equal(e.runPage(2n, 4096, true), 2n);
    e.deferJit(base, base, false);
    regs[16] = base;
    assert.equal(e.runPage(2n, 4096, true), 2n);
    assert.equal(calls, 1);
  }
});

test("dispatcher preserves a zero-retirement fault on a warm revisit", () => {
  const { e, regs, base } = blockCPU("48 8b 03");
  const { f } = entries(e);
  const peer = base + 4096n;
  regs[3] = 0xc000n;
  // f records the label in rbx, so the fault address must use that new value.
  regs[5] = base;
  assert.equal(e.runPage(3n, 4, true), 0n);
  assert.equal(regs[124], 7n);
  assert.equal(regs[125], 0xc000n);
  e.linkPage(peer, 1n, f, false, false);
  e.markJit(peer, peer, f, 0n, 1, false, false, 123);
  regs[16] = peer;
  assert.equal(e.runChain(0n, 3n, 1n, peer), 1n);
  assert.equal(regs[16], base);
  assert.equal(regs[124], 7n);
  assert.equal(regs[125], 123n);
});

test("dispatcher resolves a missing cross-page suffix against the actual linked page", () => {
  const { e, regs, base } = blockCPU("90".repeat(4095) + "48");
  const { f } = entries(e);
  const peer = base + 0x3000n;
  regs[5] = regs[16] = base + 4095n;
  assert.equal(e.runPage(2n, 0, true), 0n);
  assert.equal(regs[124], 2n);
  e.linkPage(peer, 1n, f, false, false);
  e.markJit(peer, peer, f, 0n, 1, false, false, 0);
  regs[16] = peer;
  assert.equal(e.runChain(0n, 2n, 1n, peer), 1n);
  assert.equal(regs[16], base + 4095n);
  assert.equal(regs[124], 10n);
  assert.equal(regs[125], base + 4096n);
});

test("dispatcher bounds promotion trials and rejects superseded results", () => {
  let time = 0, step = .125, reads = 0;
  const e = instantiate({ clock() { reads++; return time += step; } });
  const { all } = entries(e);
  const pc = 0x4000n, budget = 65536n;
  const run = () => assert.equal(e.runChain(0n, budget, 1n, pc), budget);
  e.configure(false, false, -1);
  e.timing(true, false, false);
  e.linkPage(pc, 1n, all, false, false);
  for (const replace of [false, true]) {
    step = .125;
    e.markJit(pc, pc, all, 9n * budget, 1, false, false, 0);
    const initial = reads;
    for (let i = 0; i < 9; i++) run();
    assert.equal(reads - initial, 14);
    assert.equal(e.takeHot(), pc);
    assert.equal(e.trialCount(), 0);
    step = .25;
    assert(e.inspectLink(pc, 5) & (1n << 45n));
    e.markRegion(pc, pc, all, pc, 0);
    run();
    assert.equal(e.inspectLink(pc, 5) & (1n << 45n), 0n);
    for (let i = 1; i < 9; i++) run();
    assert(e.inspectLink(pc, 5) & (1n << 45n));
    assert.equal(reads - initial, 28);
    assert.equal(e.trialCount(), 1);
    assert.equal(e.runWarm(0n, 1n, 1n, pc), 0n);
    assert.equal(e.trialCost(1), 125000 / 65536);
    assert.equal(e.trialCost(0), 250000 / 65536);
    if (replace) e.markJit(pc, pc, all, 0n, 3, false, false, 0);
    assert.equal(e.takeTrial(), replace ? -1n : pc);
    assert.equal(e.runWarm(0n, 1n, 1n, pc), 1n);
  }
});

test("dispatcher samples only adjacent calls within a single chain", () => {
  let tick = 0;
  const e = instantiate({ trace: 1, sample() { return ++tick / 1000; },
    clock() { assert.fail("promotion clock should be idle"); } });
  const { f } = entries(e);
  const pc = 0x8000n;
  new BigUint64Array(e.memory.buffer)[5] = pc;
  e.configure(true, false, -1);
  e.timing(false, false, true);
  e.linkPage(pc, 1n, f, false, false);
  e.markJit(pc, pc, f, 0n, 1, false, false, 0);
  assert.equal(e.runChain(0n, 3n, 1n, pc), 3n);
  assert.equal(e.sampleMetric(47), 3n);
  assert.equal(e.sampleMetric(2), 1n);
  assert.equal(e.sampleMetric(3), 1000n);
  assert.equal(e.sampleMetric(18), 1n);
  assert.equal(e.sampleMetric(19), 1000n);
  assert.equal(e.jitMetric(0, 5), 1n);
  assert.equal(e.jitMetric(0, 6), 1000n);
  assert.equal(e.jitMetric(0, 7), 1n);
  assert.equal(e.runChain(0n, 1n, 1n, pc), 1n);
  assert.equal(e.sampleMetric(18), 1n);
});

test("prepared visits preserve saturated branch weights and shared indirect histories", () => {
  const snapshots = [];
  for (const trace of [0, 1]) {
    const { e, regs, base, run } = blockCPU("85 c0 74 02 90 90 ff e0", { trace });
    for (let i=0; i<320; ++i) {
      regs[0] = BigInt(i % 3);
      regs[16] = base;
      assert.equal(run(2, 320), 2n);
      assert.equal(regs[16], base + (i%3 ? 4n : 6n));
    }
    assert.equal(e.blockWeight(base, 0), 320n<<12n | 2n<<26n | 85n<<35n | 255n<<49n);
    regs[16] = base;
    assert.equal(run(2, 320), 0n);
    assert.equal(regs[124], 22n);
    for (let i=0; i<520; ++i) {
      const offset = i%2 ? 4 : 6;
      regs[16] = base + BigInt(offset);
      regs[0] = base + (i<280 ? 1n : 3n);
      assert.equal(run(offset===4 ? 3 : 1, 1024), offset===4 ? 3n : 1n);
      assert.equal(regs[16], regs[0]);
    }
    const a = e.blockWeight(base, 4), b = e.blockWeight(base, 6);
    assert.equal(a>>35n, b>>35n);
    assert.notEqual(a>>49n, 0n);
    snapshots.push([a, b]);
  }
  assert.deepEqual(snapshots[0], snapshots[1]);
});

test("baseline hints preserve the caller's selected page and both indirect destinations", () => {
  const { e, regs, base, run } = blockCPU("ff e0 eb fc eb fa"); // jmp rax, jmp 0, jmp 0
  for (const offset of [2n, 2n, 4n, 2n]) {
    regs[0] = base + offset;
    assert.equal(run(2, 20), 2n);
    assert.equal(regs[16], base);
  }
  const peer = base + 4096n;
  const ptr = e.reserveCode(2);
  new Uint8Array(e.state.buffer, ptr, 2).set([0xff, 0xc3]); // inc ebx
  e.keepPage(peer, 1n, true, false);
  assert.equal(e.baselineProfile(base, false), 4);
  assert.equal(e.rootCount(), 2);
  assert.deepEqual([e.rootPc(0), e.rootPc(1)], [base, base+2n]);
  assert.deepEqual(Array.from({length: 4}, (_, i) => e.baselineHint(i)), [0, 2, 1<<24|4, 1<<24|2]);
  assert.equal(e.localEdges(base), 2);
  assert.equal(e.regionEdges(base), 4);
  assert.deepEqual(Array.from({length: 4}, (_, i) => e.regionEdge(i)), [base,base+4n,base,base+2n]);
  regs[16] = peer;
  assert.equal(e.runPage(1n, 10, false), 1n);
  assert.equal(regs[3], 1n);
  assert.equal(e.baselineProfile(peer, false), -1);
  assert.equal(e.rootCount(), 0);
  e.park();
  assert.equal(e.baselineProfile(base, false), -1);
  assert.equal(e.regionEdges(base), 0);
});

test("baseline hints keep same-epoch private callees out of single-page requests", () => {
  const { e, regs, base } = blockCPU("ff e0");
  const peer = base + 4096n;
  regs[0] = peer;
  for (let i = 0; i < 3; ++i) {
    regs[16] = base;
    assert.equal(e.runPage(3n, 50, true), 1n);
  }
  const ptr = e.reserveCode(1);
  new Uint8Array(e.state.buffer, ptr, 1)[0] = 0x90;
  e.keepPage(peer, 1n, true, false);
  e.deferJit(peer, peer, true);
  assert.equal(e.baselineProfile(base, false), -1);
  assert.equal(e.rootCount(), 0);
  assert.equal(e.localEdges(base), 0);
  assert.equal(e.regionEdges(base), 2);
  assert.equal(e.regionEdge(1), peer);
  e.validatePage(peer, 2n, 0n);
  assert.equal(e.baselineProfile(base, false), 1);
  assert.equal(e.rootPc(0), base);
});

test("compiler views expose checked code and signed counts without page or frame references", () => {
  const {e, base, regs, run} = blockCPU("ff e0 eb fc eb fa 90 90 90 48 0f");
  regs[0] = base + 2n;
  assert.equal(run(4, 20), 4n);
  assert.equal(e.probeCode(base), 0);
  assert.equal(e.probeCode(base + 9n), 2);
  assert.equal(e.probeCode(base + 4096n), 1);
  e.deferJit(base, base + 2n, true);
  const {readProfile: read} = e;
  const snapshot = () => read(base, base, -1);
  const word = i => BigInt.asUintN(64, read(base, base, i));
  assert.equal(snapshot(), 11n | 1n<<14n | 2n<<16n | 1n<<32n);
  assert.deepEqual(Array.from({length: 6}, (_, i) => word(i)), [
    0x9090faebfcebe0ffn, 0x0f4890n, 2n, 2n<<32n|0xfffffffen, 0n, base+2n,
  ]);
  assert.equal(read(base, base+2n, -2), 7n<<32n|0xfffffffen);
  e.borrow(base, 0x8000n);
  assert.equal(read(base, base+2n, -2), 3n<<32n|0xfffffffen);
  const peer = base + 4096n;
  const p = e.reserveCode(2);
  new Uint8Array(e.state.buffer,p,2).set([0xeb,0xfe]);
  e.keepPage(peer, 2n, false, false);
  assert.equal(read(base, peer, -1), 0n);
  assert.equal(read(base, peer, -2), 0n);
  e.validatePage(peer, 1n, 0n);
  assert.equal(read(base, peer, -1), 2n);
  assert.equal(word(0), 0xfeebn);
  snapshot();
  regs[16] = peer;
  assert.equal(e.runPage(5n, 30, true), 5n);
  assert.equal(regs[16], peer);
  e.park();
  assert.equal(snapshot(), 0n);
});

test("a CPU without a generation source executes one registered body and returns its frame", () => {
  const memory = new WebAssembly.Memory({address:"i64", initial:1n, maximum:1n, shared:true});
  const env = {memory, page:() => -1n};
  const cpu = bindEngine(module, env, {trace:true, frame:1024n});
  const regs = new BigUint64Array(memory.buffer, 1024, 128);
  const pc = 0xffff800010001000n;
  regs[16] = pc;
  keepPage(cpu, Uint8Array.of(0xeb, 0xfe), pc, 0n, true);
  assert.equal(cpu.runPage(3n, 20, false), 3n);
  assert.deepEqual(baselineProfile(cpu, pc, pc, false), {entries:[0], hints:Uint32Array.of(0)});
  const {f} = entries(cpu);
  regs[5] = pc;
  cpu.linkPage(pc, 0n, f, false, false);
  cpu.markJit(pc, pc, f, 0n, 1, false, false, 42);
  assert.equal(cpu.runChain(1024n, 50n, 0n, pc), 1n);
  assert.equal(regs[3], 42n);
  assert.equal(regs[16], pc);
  assert.equal(regs[124], 1n);
  assert.equal(cpu.jitCounter(0), 1n);
  for (const name of ["fp", "fpMeta", "assist", "m0", "m9", "aA", "aT", "aU", "aZ"])
    assert.equal(env[name], cpu[name]);
  assert.equal(env.probe, cpu.cpuProbe);
});

// Use the same admission code as process workers. The synthetic entry
// retires one instruction and calls the epoch service at its boundary.
// That gives the test a point inside a live Wasm chain, before release.
function leasedChain(trace = 1, announce = true, options = {}) {
  const Execution = runInNewContext(readFileSync(join(import.meta.dirname, "../browser/threads.js"), "utf8")
    + "\nProcessExecution");
  const execution = new Execution(1);
  let visit;
  const cpu = instantiate({ tagOffset: 2048, trace, ...options, version() { visit(); return 1n; } });
  const words = new BigUint64Array(cpu.memory.buffer);
  execution.attach({ memory: cpu.memory, mappingControl: () => 12288n });
  const use = announce ? cpu.useMappingLease : word => cpu.useMappingLease(word);
  execution.bindCpuLease(use, cpu.releaseMappingLease);
  const state = execution.state;
  const pc = 0x140001000n, va = 0x12345000n;
  const i = 256 + Number(((va >> 12n) ^ (va >> 18n)) & 63n);
  words[i] = va | 3n;
  words[i + 64] = 8192n;
  words[i + 128] = 1024n;
  const { f } = entries(cpu);
  cpu.linkPage(pc, 1n, f, false, false);
  cpu.markJit(pc, pc, f, 0n, 1, false, false, 0);
  const chain = (during, budget = 2n) => {
    visit = during;
    words[16] = pc;
    words[5] = pc + 4096n;
    assert.equal(cpu.runChain(0n, budget, 1n, pc), 1n);
    assert.equal(words[16], words[5]);
  };
  return { cpu, execution, state, words, tag: i, va, pc, chain };
}

test("the shared adapter checks the live PE32 page index and revocation on every move", () => {
  const memory = new WebAssembly.Memory({address:"i64",initial:65n,maximum:65n,shared:true});
  const lowPages = 65536n, index = new Uint32Array(memory.buffer, Number(lowPages), 1<<20);
  const {cpu, state, chain, words, tag, va, pc} = leasedChain(0, true, {memory, lowPages});
  words[tag] = 0n;
  const slot = Number(va>>12n), value = 0x6afbc8d59172533cn;
  index[slot] = 2;
  state.set([1,0,0]);
  chain(() => {
    for (let i=0;i<4;i++) {
      const width = 1<<i, address = va + BigInt(4096-width);
      assert.deepEqual(cpu["m"+(4+i)](0n,address,value),[0n,0n]);
      assert.deepEqual(cpu["m"+i](0n,address,0n),[BigInt.asUintN(8*width,value),0n]);
      if (width>1) assert.deepEqual(cpu["m"+i](0n,address+1n,0n),[pc+4096n,26n]);
    }
    assert.equal(words[1535],value);
    assert.deepEqual(cpu.m6(0n,va+(1n<<32n),1n),[va+(1n<<32n),8n]);
    assert.equal(words[1024],0n);
    index[slot] = 4;
    assert.deepEqual(cpu.m7(0n,va+3n,value),[0n,0n]);
    assert.equal(new DataView(memory.buffer).getBigUint64(16387,true),value);
    index[slot] = 0;
    assert.deepEqual(cpu.m3(0n,va,0n),[va,7n]);
    index[slot] = 4;
    cpu.releaseMappingLease();
    assert.deepEqual(cpu.m3(0n,va,0n),[va,7n]);
    assert.deepEqual(cpu.m6(0n,va,1n),[va,8n]);
    assert.equal(words[128],0n);
  });
  for (const readers of [1,2]) {
    state.set([readers,0,0]);
    chain(() => assert.deepEqual(cpu.m6(0n,va,1n),[va,8n]), readers===1 ? 50001n : 2n);
  }
});

test("checked PE32 operands recheck the lease after lookup and retain locked semantics", () => {
  const memory = new WebAssembly.Memory({address:"i64",initial:65n,maximum:65n,shared:true});
  const lowPages = 65536n, index = new Uint32Array(memory.buffer, Number(lowPages), 1<<20);
  const {cpu, chain, words, tag, va, state} = leasedChain(0, true, {memory,lowPages});
  const slot = cpu.reserveCode(16), p = va + 4080n;
  words[tag] = 0n;
  words[126] = 1024n;
  index[Number(va>>12n)] = 2;
  state.set([1,0,0]);
  chain(() => {
    assert.equal(cpu.operandCheck(0n,p+1n,16,3,slot),6);
    assert.equal(cpu.operandCheck(0n,p+(1n<<32n),16,1,slot),8);
    assert.equal(cpu.operandCheck(0n,p,16,3,slot),0);
    cpu.operandWrite(0n,slot,0,8,0,5n);
    cpu.operandWrite(0n,slot,8,8,0,6n);
    assert.deepEqual([...words.slice(1534,1536)],[5n,6n]);
    assert.equal(cpu.operandRead(0n,slot,8,8,0),6n);
    assert.equal(words[128],0n);
    assert.equal(cpu.operandRead(0n,slot,0,8,1),5n);
    assert.equal(words[128],1n);
    cpu.operandWrite(0n,slot,0,8,1,7n);
    assert.equal(words[128],1n);
    cpu.operandRelease();
    assert.equal(words[128],2n);
    cpu.releaseMappingLease();
    cpu.operandWrite(0n,slot,8,8,0,8n);
    assert.equal(words[128],4n);
    assert.equal(cpu.operandRead(0n,slot,0,8,0),7n);
    assert.equal(words[1535],8n);
  });
});

test("high translations preserve stripes, split operands and permissions under a live lease", () => {
  const calls = [];
  const {cpu, chain, words, tag, va, state} = leasedChain(0, true, {
    page(p, access) {
      calls.push([p,access]);
      return 16384n;
    },
  });
  const slot = cpu.reserveCode(16);
  // Same slot as va. The high address bits must still match.
  const page = va + (1n<<32n), p = page + 4080n;
  words[126] = 1024n;
  words[tag] = page | 3n;
  state.set([1,0,0]);
  chain(() => {
    assert.equal(cpu.operandCheck(0n,p,16,3,slot),0);
    cpu.operandWrite(0n,slot,0,8,0,5n);
    cpu.operandWrite(0n,slot,8,8,0,6n);
    // A plain write publishes its generation. A read for update
    // holds the same stripe until the instruction commits.
    assert.equal(words[128],4n);
    assert.equal(cpu.operandRead(0n,slot,8,8,2),6n);
    assert.equal(words[128],5n);
    assert.equal(cpu.operandRead(0n,slot,0,8,1),5n);
    assert.equal(words[128],5n);
    cpu.operandWrite(0n,slot,0,8,1,9n);
    cpu.operandRelease();
    assert.equal(words[128],6n);
    assert.deepEqual(calls,[]);
    // A partial permission hit, a split miss and a code alias must all
    // synchronize, even if an ordinary page service returns aligned data.
    words[tag] = page | 1n;
    assert.equal(cpu.operandCheck(0n,p,16,1,slot),0);
    cpu.operandWrite(0n,slot,0,8,0,11n);
    assert.equal(words[2558],11n);
    assert.equal(words[128],8n);
    words[tag] = page | 3n;
    assert.equal(cpu.operandCheck(0n,p+8n,16,1,slot),0);
    cpu.operandWrite(0n,slot,8,8,0,17n);
    assert.equal(words[2048],17n);
    assert.equal(words[128],10n);
    // With two proven translations the two halves can have distinct
    // stripes and a single unaligned operand can touch both of them.
    const next = page + 4096n;
    const other = 256 + Number(((next>>12n)^(next>>18n)) & 63n);
    words[other] = next | 3n;
    words[other+64] = 16384n;
    words[127] = 192n;
    assert.equal(cpu.operandCheck(0n,p+12n,8,1,slot),0);
    const value = 0x123456789abcdef0n;
    cpu.operandWrite(0n,slot,0,8,0,value);
    assert.equal(cpu.operandRead(0n,slot,0,8,2),value);
    assert.deepEqual([words[128],words[144]],[13n,3n]);
    assert.equal(cpu.operandRead(0n,slot,0,8,1),value);
    assert.deepEqual([words[128],words[144]],[13n,3n]);
    cpu.operandRelease();
    assert.deepEqual([words[128],words[144]],[14n,4n]);
    words[127] = 0n;
    words[tag+64] |= 1n;
    assert.equal(cpu.operandCheck(0n,p,16,1,slot),9);
    cpu.operandWrite(0n,slot,0,8,0,18n);
    assert.equal(words[128],16n);
    words[tag+64] = 8192n;
    assert.equal(cpu.operandCheck(0n,p,16,1,slot),0);
    cpu.releaseMappingLease();
    cpu.operandWrite(0n,slot,8,8,0,22n);
    assert.deepEqual([...words.slice(1534,1536)],[18n,22n]);
    assert.equal(words[128],18n);
    assert.deepEqual(calls,[[p,2],[page+4096n,2]]);
  });
  state.set([2,0,0]);
  chain(() => {
    assert.equal(cpu.operandCheck(0n,p,8,1,slot),0);
    cpu.operandWrite(0n,slot,0,8,0,33n);
    assert.equal(words[128],20n);
  });
});

test("Tier 0 distinguishes private scalar updates from guest LOCK across lease changes", () => {
  for (const locked of [false,true]) {
    const memory = new WebAssembly.Memory({address:"i64",initial:65n,maximum:65n,shared:true});
    const lowPages = 65536n, index = new Uint32Array(memory.buffer, Number(lowPages), 1<<20);
    const code = locked ? "f0830301 ebfa" : "830301 ebfb";
    const {e,regs,base} = blockCPU(code, {memory,lowPages,tagOffset:2048,trace:0}, false);
    const va = 0x34000n, host = 8192n;
    const state = new Uint32Array(memory.buffer,12288,3);
    const words = new BigUint64Array(memory.buffer);
    const stripe = cachePage(e,va,host);
    regs[3] = va;
    e.useMappingLease(12288n,0);
    assert.equal(e.runPage(2n,0,true),2n);
    assert.equal(words[1024],1n);
    assert.equal(words[stripe],2n);
    index[Number(va>>12n)] = 2;
    words[256+Number(((va>>12n)^(va>>18n))&63n)] = 0n;
    state[0] = 1;
    assert.equal(e.runChain(0n,2n,1n,base),2n);
    assert.equal(words[1024],2n);
    assert.equal(words[stripe],locked ? 4n : 2n);
    cachePage(e,va,host);
    state[0] = 2;
    assert.equal(e.runChain(0n,2n,1n,base),2n);
    assert.equal(words[1024],3n);
    assert.equal(words[stripe],locked ? 6n : 4n);
  }
});

test("execution tracing samples the dispatcher without exporting move counts to the body", () => {
  for (const [trace, mode] of [[false, 0], [true, 1], ["execution", 2]]) {
    const memory = new WebAssembly.Memory({address:"i64", initial:1n, maximum:1n, shared:true});
    const env = {memory, page:() => -1n};
    const cpu = bindEngine(module, env, {trace, shared:2});
    assert.equal(cpu.dispatchTraceMode.value, mode);
    assert.equal("aA" in env, mode === 1);
    assert.deepEqual(cpu.m3(0n, 0x12345000n, 0n), [0x12345000n, 7n]);
    assert.equal(cpu.aD.value, mode === 1 ? 1n : 0n);
  }
});

test("only a bounded sole reader can skip stripes on a private translation", () => {
  for (const trace of [0, 1, 2]) {
    const { cpu, execution, state, words, tag, va, pc, chain } = leasedChain(trace);
    let generation = 0n;
    for (const [readers, writers, budget, lease] of [
      [1, 0, 2n, true], [2, 0, 2n, false], [1, 1, 2n, false],
      [1, 0, 50001n, false], [1, 0, 50000n, true],
    ]) {
      state.set([readers, writers, 0]);
      chain(() => {
        assert.equal(Atomics.load(state, 0), lease ? -2 : readers);
        assert.equal(cpu.leaseTags.value, lease && trace !== 1 ? 2048 : 0);
        assert.deepEqual(cpu.m7(0n, va, budget), [0n, 0n]);
        if (!lease) generation += 2n;
        assert.equal(words[128], generation);
        assert.deepEqual(cpu.m3(0n, va, 0n), [budget, 0n]);
        words[tag] = va | 1n;
        assert.deepEqual(cpu.m7(0n, va, 11n), [va, 8n]);
        assert.deepEqual(cpu.m7(0n, va + 4095n, 0n), [pc + 4096n, 26n]);
        assert.equal(words[1024], budget);
        words[tag] = va | 3n;
        words[tag + 64] |= 1n;
        assert.deepEqual(cpu.m7(0n, va, 9n), [1n, 0n]);
        words[tag + 64] = 8192n;
        generation += 2n;
        assert.equal(words[128], generation);
        assert.equal(words[1024], 9n);
      }, budget);
      assert.deepEqual([...state], [readers, writers, 0]);
      assert.equal(cpu.leaseTags.value, 0);
      assert.deepEqual(cpu.m7(0n, va, 12n), [0n, 0n]);
      generation += 2n;
      assert.equal(words[128], generation);
    }
    assert.equal(cpu.leaseRetired.value, trace ? 2n : 0n);
    assert.equal(cpu.runChain(0n, 1n, 1n, pc + 32n), 0n);
    assert.equal(Atomics.load(state, 0), 1);
    execution.release();
    assert.equal(Atomics.load(state, 0), 0);
  }
});

test("split scalar moves require both cached pages under one exclusive lease", () => {
  for (const trace of [0,1]) {
    const { cpu, execution, state, words, tag, va, pc, chain } = leasedChain(trace);
    const tail = va + 4096n, second = 256 + Number(((tail >> 12n) ^ (tail >> 18n)) & 63n);
    const data = new Uint8Array(words.buffer);
    const value = 0x71625344352617f8n;
    const retry = [pc + 4096n, 26n];
    words[tag + 64] = 28672n;
    words[second] = tail | 3n;
    words[second + 64] = 16384n;
    words[second + 128] = 1088n;
    const edge = tail - 1n;
    for (const users of [2,1]) {
      state.set([users,0,0]);
      chain(() => {
        if (users !== 1) {
          assert.deepEqual(cpu.m2(0n,edge,0n),retry);
          assert.deepEqual(cpu.m6(0n,edge,value),retry);
          return;
        }
        for (const [op,bytes] of [[1,2],[2,4],[3,8]]) {
          for (let n=1;n<bytes;n++) {
            const address = tail - BigInt(n);
            data.fill(0xa5,32760,32776);
            data.fill(0xa5,16376,16392);
            assert.deepEqual(cpu["m"+(op+4)](0n,address,value),[0n,0n]);
            for (let i=0;i<bytes;i++) {
              const at = i<n ? 32768-n+i : 16384+i-n;
              assert.equal(data[at],Number((value >> BigInt(8*i))&255n));
            }
            for (const at of [32768-n-1,32768,16383,16384+bytes-n]) assert.equal(data[at],0xa5);
            assert.deepEqual(cpu["m"+op](0n,address,0x7fn),[BigInt.asUintN(bytes*8,value),0n]);
          }
        }
        for (const i of [tag,second]) {
          const page = words[i]&~4095n;
          for (const [rights,alias] of [[1n,0n],[3n,1n]]) {
            words[i] = page|rights;
            words[i+64] |= alias;
            const before = [words[4095],words[2048]];
            assert.deepEqual(cpu.m7(0n,edge,0n),retry);
            assert.deepEqual([words[4095],words[2048]],before);
            words[i+64] &= ~1n;
          }
          words[i] = page|2n;
          assert.deepEqual(cpu.m3(0n,edge,0n),retry);
          words[i] = (page|3n) ^ (1n<<36n);
          assert.deepEqual(cpu.m3(0n,edge,0n),retry);
          assert.deepEqual(cpu.m7(0n,edge,value),retry);
          words[i] = page|3n;
        }
        assert.deepEqual(cpu.m7(0n,-1n,value),retry);
        assert.equal(words[128],0n);
        assert.equal(words[136],0n);
        cpu.releaseMappingLease();
        assert.deepEqual(cpu.m3(0n,edge,0n),retry);
        assert.deepEqual(cpu.m7(0n,edge,value),retry);
      });
      assert.equal(Atomics.load(state,0),users);
    }
    execution.release();
  }
});

test("grouped transfers retain address checks and stack order across lease changes", () => {
  for (const trace of [0, 1]) {
    const { cpu, execution, state, words, tag, va, pc, chain } = leasedChain(trace);
    const data = new DataView(words.buffer, 8192, 4096);
    const read = offset => data.getBigUint64(offset, true);
    const transfer = (dir, count, offset, regs) =>
      cpu.transferFrame(0n, va + BigInt(offset), 8 * count + dir, regs);
    for (const readers of [1, 2]) {
      state.set([readers, 0, 0]);
      chain(() => {
        for (const held of [true, false]) {
          if (!held) execution.releaseCpuLease();
          const exclusive = held && readers === 1;
          assert.equal(state[0], exclusive ? -2 : readers);
          for (const n of [1, 2, 3, 4, 5, 8, 15, 16]) for (const dir of [0, 1, 2, 3]) {
            const load = dir === 0 || dir === 3;
            const slots = n + Number(dir === 3);
            const start = 4096 - 8 * slots - 3;
            // PUSH RSP observes the pointer before its own decrement.
            const regs = Array.from({ length: n }, (_, i) => dir === 2 && i % 3 === 0 ? 4 : (i + 9) % 16);
            const mask = regs.reduceRight((m, r) => m * 16n + BigInt(r), 0n);
            for (let i = 0; i < 16; ++i) words[i] = 0x8011223344556600n + BigInt(i);
            for (let i = 0; i < slots; ++i)
              data.setBigUint64(start + 8 * i, BigInt(i) + 0x0101010101010101n, true);
            const expected = words.slice(0, 17), saved = words.slice(1024, 1536);
            const stamp = words[128];
            words[tag] = va | (load ? 2n : 1n);
            assert.equal(transfer(dir, n, start, mask), 0n);
            words[tag] = va | 3n;
            words[tag + 64] |= 1n;
            assert.equal(transfer(dir, n, start, mask), 0n);
            words[tag + 64] = 8192n;
            assert.equal(transfer(dir, n, start + 4, mask), 0n);
            assert.deepEqual(words.slice(0, 17), expected);
            assert.deepEqual(words.slice(1024, 1536), saved);
            assert.equal(words[128], stamp);

            if (dir === 3) {
              // The pattern in the return slot has noncanonical high bits.
              // Both shared and exclusive paths must reject the whole group.
              assert.equal(transfer(dir, n, start, mask), 0n);
              assert.deepEqual(words.slice(0, 17),expected);
              assert.deepEqual(words.slice(1024, 1536),saved);
              assert.equal(words[128],stamp);
              data.setBigUint64(start+8*n,pc+BigInt(n),true);
            }
            assert.equal(transfer(dir, n, start, mask), 1n);
            for (const [i, reg] of regs.entries()) {
              if (load) expected[reg] = read(start + 8 * i);
              else {
                const at = start + (dir === 2 ? n - 1 - i : i) * 8;
                assert.equal(read(at), dir === 2 && reg === 4 ? va + BigInt(at + 8) : expected[reg]);
              }
            }
            if (dir === 3) expected[16] = read(start + 8 * n);
            assert.deepEqual(words.slice(0, 17), expected);
            assert.equal(words[128], stamp + (load || exclusive ? 0n : 2n));
          }
        }
        words[5] = words[16] = pc + 4096n;
      });
      assert.equal(state[0], readers);
    }
    state[0] = 1;
    execution.release();
  }
});

test("a queued worker wakes on release and the next chain allows it to enter", async () => {
  for (const announce of [true, false]) {
    const { cpu, state, execution, chain } = leasedChain(1, announce);
    const waiters = [];
    chain(() => {
      if (announce) assert.equal(Atomics.compareExchange(state, 0, -2, -3), -2);
      for (let i = 0; i < 3; ++i) {
        const waiter = Atomics.waitAsync(state, 0, announce ? -3 : -2, 2000);
        assert(waiter.async);
        waiters.push(waiter.value);
      }
    });
    assert.deepEqual(await Promise.all(waiters), ["ok", "ok", "ok"]);
    assert.equal(cpu.leaseContended.value, 1n);
    for (let i = 0; i < 32; ++i) chain(() => assert.equal(Atomics.load(state, 0), 1));
    chain(() => assert.equal(Atomics.load(state, 0), -2));
    assert.equal(Atomics.load(state, 0), 1);
    execution.release();
  }
});

test("the last mapping reader wakes all pending writers, even after a CPU handoff", async () => {
  for (const readers of [1, 2]) {
    const { state, execution, chain } = leasedChain();
    const waiters = [];
    function queue(expected) {
      Atomics.add(state, 1, 1);
      const wait = Atomics.waitAsync(state, 0, expected, 2000);
      assert.equal(wait.async, true);
      waiters.push(wait.value);
    }
    if (readers === 1) {
      chain(() => {
        assert.equal(Atomics.compareExchange(state, 0, -2, -3), -2);
        queue(-3);
      });
    } else {
      Atomics.add(state, 0, 1);
      queue(2);
      Atomics.sub(state, 0, 1);
    }
    assert.equal(Atomics.load(state, 0), 1);
    queue(1);
    execution.release();
    assert.equal(Atomics.load(state, 0), 0);
    assert.deepEqual(await Promise.all(waiters), ["ok", "ok"]);
    assert.equal(Atomics.exchange(state, 1, 0), 2);
    execution.acquire();
    execution.release();
    assert.equal(Atomics.load(state, 0), 0);
  }
});

test("a late CPU waiter cannot block a released reader or consume a writer", () => {
  const { state, execution, chain } = leasedChain();
  const Execution = execution.constructor;
  const peer = new Execution(2);
  peer.state = state;
  // Release just before the peer attempts to mark an observed -2.
  chain(() => assert.equal(Atomics.load(state, 0), -2));
  peer.wait(0, -2);
  assert.equal(Atomics.load(state, 0), 1);
  execution.beginMapping();
  peer.wait(0, -2);
  assert.equal(Atomics.load(state, 0), -1);
  execution.endMapping();
  chain(() => {
    assert.equal(Atomics.compareExchange(state, 0, -2, -3), -2);
    execution.release();
    assert.equal(Atomics.load(state, 0), 0);
    execution.acquire();
  });
  assert.equal(Atomics.load(state, 0), 1);
  execution.release();
});

test("broker callbacks and thrown host errors relinquish an active CPU lease only once", () => {
  const { cpu, execution, state, words, va, chain } = leasedChain();
  chain(() => {
    assert.equal(state[0], -2);
    execution.releaseCpuLease();
    assert.equal(state[0], 1);
    assert.deepEqual(cpu.m7(0n, va, 7n), [0n, 0n]);
    assert.equal(words[128], 2n);
  });
  assert.equal(state[0], 1);
  assert.equal(cpu.leaseRetired.value, 0n);
  try {
    assert.throws(() => chain(() => { throw Error("epoch failed"); }), /epoch failed/);
  } finally {
    execution.releaseCpuLease();
  }
  assert.equal(state[0], 1);
  chain(() => { assert.equal(state[0], -2); });
  assert.throws(() => chain(() => {
    execution.release();
    throw Error("stopped");
  }), /stopped/);
  assert.equal(state[0], 0);
  execution.releaseCpuLease();
  assert.equal(state[0], 0);
});

test("a real process reader sees the committed store before upgrading the mapping", {timeout:15000}, async t => {
  const { cpu, state, execution, words, va, chain } = leasedChain();
  const signal = new Int32Array(cpu.memory.buffer, 16384, 4);
  const source = readFileSync(join(import.meta.dirname, "../browser/threads.js"), "utf8");
  const worker = new Worker(source + `
    const { workerData } = require("node:worker_threads");
    const signal = new Int32Array(workerData, 16384, 4);
    const words = new BigUint64Array(workerData);
    const peer = new ProcessExecution(2);
    peer.state = new Int32Array(workerData, 12288, 3);
    function announce(index) {
      Atomics.store(signal, index, 1);
      Atomics.notify(signal, index);
    }
    // The real worker marks contention before pausing its timer.
    peer.timing = {pause() { if (Atomics.load(peer.state, 0) === -3) announce(1); }};
    Atomics.wait(signal, 0, 0);
    peer.acquire();
    if (words[1024] !== 1234n) throw Error("store missing");
    announce(2);
    peer.beginMapping();
    if (peer.state[0] !== -1) throw Error("writer missing");
    words[1024] = 5678n;
    peer.endMapping();
    peer.release();
    announce(3);
  `, { eval:true, workerData:cpu.memory.buffer });
  t.after(() => worker.terminate());
  const done = new Promise((resolve, reject) => {
    worker.on("error", reject);
    worker.on("exit", resolve);
  });
  function observed(index) {
    assert.notEqual(Atomics.wait(signal, index, 0, 4000), "timed-out");
    assert.equal(Atomics.load(signal, index), 1);
  }
  try {
    chain(() => {
      assert.equal(state[0], -2);
      Atomics.store(signal, 0, 1);
      Atomics.notify(signal, 0);
      observed(1);
      assert.equal(Atomics.load(state, 0), -3);
      assert.equal(Atomics.load(signal, 2), 0);
      assert.deepEqual(cpu.m7(0n, va, 1234n), [0n, 0n]);
    });
    observed(2);
    assert.equal(Atomics.load(signal, 3), 0);
    assert.equal(words[1024], 1234n);
  } finally {
    execution.release();
  }
  assert.equal(await done, 0);
  assert.equal(state[0], 0);
  assert.equal(Atomics.load(signal, 3), 1);
  assert.equal(words[1024], 5678n);
});
