// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { buildPulmuEngine } from "../process/pulmu-engine.js";

const module = new WebAssembly.Module(buildPulmuEngine({ inspect: true }));
function instantiate(options = {}) {
  const memory = new WebAssembly.Memory({ address: "i64", initial: 1n, maximum: 1n, shared: true });
  const env = { memory, page: () => -1n, sharing: 2, trace: 0, tagOffset: 0, epochAddress: 0n, ...options };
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
