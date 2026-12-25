// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { buildPulmuEngine } from "../process/pulmu-engine.js";

const module = new WebAssembly.Module(buildPulmuEngine({ inspect: true }));
const engine = new WebAssembly.Instance(module).exports;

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
