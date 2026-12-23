// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { oracleModule } from "./pulmu-harness.mjs";
import { bridge, fixture, initialize, names } from "./pulmu-moonbit-fixtures.mjs";

const unsigned = value => BigInt.asUintN(64, value);
const full = process.env.PULMU_FULL === "1";
const modules = ["wasm", "wasm-gc"].map(target => [target, bridge(target)]);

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
  const engines = modules.map(([target, mod]) => [target, initialize(mod, input)]);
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
