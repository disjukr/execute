// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { oracleModule } from "./pulmu-harness.mjs";
import { bridge, fixture, initialize, names, translated } from "./pulmu-moonbit-fixtures.mjs";

const unsigned = value => BigInt.asUintN(64, value);
const full = process.env.PULMU_FULL === "1";
const modules = ["wasm", "wasm-gc"].map(target => [target, bridge(target)]);

function snippet(hex) {
  const start = 0x140001000n, dataBase = 0x400000000n;
  return { start, entry: start, bytes: Buffer.from(hex.replaceAll(" ", ""), "hex"),
    sp: dataBase + 0xff8n, dataBase, data: Buffer.alloc(4096) };
}

function reference({ start, bytes, entry, dataBase, data, sp }) {
  const ref = new WebAssembly.Instance(oracleModule).exports;
  const address = Number(ref.init());
  const pages = [];
  function map(base, buf, perm) {
    for (let i = 0; i < buf.length; i += 4096) {
      const offset = Number(ref.page(base + BigInt(i), perm));
      const page = new Uint8Array(ref.memory.buffer, offset, 4096);
      page.set(buf.subarray(i, i + 4096));
      if (perm === 6) pages.push(page);
    }
  }
  map(start, bytes, 10);
  map(dataBase, data, 6);
  const regs = new BigUint64Array(ref.memory.buffer, address, ref.regsSize() / 8);
  const xmm = new BigUint64Array(ref.memory.buffer, address + ref.ymmOffset(), 64);
  regs[4] = sp;
  regs[16] = entry;
  return { ref, regs, xmm, pages };
}

function compare(vm, { regs, xmm, pages }, at) {
  for (let i = 0; i < 17; ++i) assert.equal(unsigned(vm.get(i)), regs[i], at + " slot " + i);
  assert.equal(unsigned(vm.flags()), regs[17], at + " flags");
  assert.equal(unsigned(vm.get(24)), regs[19], at + " FS base");
  assert.equal(unsigned(vm.get(25)), regs[20], at + " GS base");
  for (let i = 0; i < 32; ++i)
    assert.equal(unsigned(vm.get(26 + i)), xmm[(i >> 1) * 4 + (i & 1)], at + " XMM half " + i);
  for (const [i, page] of pages.entries()) {
    const result = new Uint8Array(page.length);
    for (let j = 0; j < page.length; ++j) result[j] = vm.getData(4096 * i + j);
    assert.deepEqual(result, page.slice(), at + " data page " + i);
  }
}

for (const name of names) test(name + " AMD64 PE against the reference CPU", () => {
  const input = fixture(name);
  const oracle = reference(input);
  const engines = modules.flatMap(([target, mod]) => [
    [target, initialize(mod, input)],
    [target + " JIT", translated(mod, input)],
    [target + " SSA", translated(mod, input, { tier: 2 })],
  ]);
  let count = 0;
  for (const slice of [0, 1, 2, 3, 5, 17, 63, 4096, 100000, ...(full ? [0x7fffffff] : [])]) {
    const n = Number(engines[0][1].run(BigInt(slice)));
    assert.ok(n >= 0 && n <= slice);
    if (slice !== 0x7fffffff) assert.equal(n, slice);
    if (n) assert.equal(oracle.ref.interpret(n), n, name + " reference retired count");
    count += n;
    for (const [index, [target, vm]] of engines.entries()) {
      if (index !== 0) assert.equal(vm.run(BigInt(slice)), BigInt(n));
      compare(vm, oracle, target + " at " + count);
      assert.equal(vm.stop(), n === slice ? 0 : 1, target + " at " + count);
      if (slice === 0x7fffffff) {
        assert.equal(vm.get(16), 0n);
        assert.equal(vm.get(0), 42n);
      }
    }
  }
});

test("precise faults, unknown opcodes and invalidation at the same address", () => {
  for (const [target, mod] of modules) {
    for (const [code, status, address] of [
      ["660f7f0424", 6, 0x400000ff8n], // MOVDQA alignment
      ["f30f7f0424", 8, 0x400000ff8n], // MOVDQU crosses the mapping
      ["480f4403", 7, 0n], // CMOVZ always reads its operand
      ["0f", 2, 0n], ["0f0b", 4, 0n], ["8dc0", 5, 0n],
      ["66".repeat(15) + "90", 3, 0n],
    ]) {
      const input = snippet("48ffc0 " + code);
      for (const vm of [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })]) {
        vm.put(26, -1n);
        assert.equal(vm.run(10n), 1n, target + " " + code);
        assert.equal(vm.get(0), 1n);
        assert.equal(vm.get(16), input.start + 3n);
        assert.equal(vm.stop(), status);
        assert.equal(vm.fault(), address);
        assert.equal(vm.getData(0xff8), 0);
        assert.equal(vm.run(0n), 0n);
        assert.equal(vm.stop(), 0);
        assert.equal(vm.fault(), 0n);
      }
    }
    const input = snippet("b801000000 c3");
    const cpu = translated(mod, input);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(cpu.get(0), 1n);
    cpu.load(snippet("b802000000 c3").bytes, input.start);
    cpu.put(16, input.entry);
    assert.equal(cpu.run(1n), 1n);
    assert.equal(cpu.get(0), 2n);
  }
});

test("seeded register sequences agree with the independent CPU after every instruction", () => {
  let rng = 0x7e56a922n;
  function random() {
    rng = unsigned(rng * 6364136223846793005n + 1442695040888963407n);
    return rng;
  }
  const ops = ["4801d0", "4811d0", "4819c2", "4829c2", "10d4", "18e0", "6601c2",
    "40b4ff", "86e0", "6692", "480fca", "0fc8", "4885d2", "480f4dd0", "0f92c4",
    "6641ffc2", "49ffca", "4939c2", "4d11d1", "48f7d0", "48f7da", "4d31d1",
    "66480f6ec0", "66480f7ec2", "660f6fc8", "66410fbec1", "480fbfd0"];
  const input = snippet(ops.join(" "));
  const oracle = reference(input);
  const engines = modules.flatMap(([, mod]) => [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })]);
  const fused = modules.map(([, mod]) => translated(mod, input, { tier: 2 }));
  for (let trial = 0; trial < 32; ++trial) {
    for (let i = 0; i < 16; ++i) oracle.regs[i] = random();
    oracle.regs[16] = input.start;
    oracle.regs[17] = 0x202n | (random() & 0x8d5n);
    for (const vm of [...engines, ...fused]) {
      for (let i = 0; i < 17; ++i) vm.put(i, oracle.regs[i]);
      vm.setFlags(oracle.regs[17]);
    }
    for (const op of ops) {
      assert.equal(oracle.ref.interpret(1), 1, op);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, { ...oracle, pages: [] }, "trial " + trial + " after " + op);
      }
    }
    for (const vm of fused) {
      assert.equal(vm.run(BigInt(ops.length)), BigInt(ops.length));
      compare(vm, { ...oracle, pages: [] }, "fused trial " + trial);
    }
  }
});
