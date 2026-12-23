// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { once } from "node:events";
import { Worker } from "node:worker_threads";
import { Compiler } from "../../pulmu/runtime/compiler.mjs";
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

test("four threads exchange and add on aligned and split addresses", { timeout: 30000 }, async t => {
  const loop = snippet("b801000000 f0480fc103 4801c2 ffc9 75ef");
  const compiler = new Compiler(modules[0][1]);
  compiler.load(loop.bytes, loop.start);
  for (const variable of [0n, 4093n]) {
    const tier = variable ? 2 : 1;
    const module = new WebAssembly.Module(compiler.compile([loop.start], 1n, { shared: true, tier }));
    const memory = new WebAssembly.Memory({ initial: 1n, maximum: 1n, address: "i64", shared: true });
    const iterations = 30000n, lock = 4096n, ready = 4100, offset = 8192n;
    const gate = new Int32Array(memory.buffer, ready, 1);
    const workers = Array.from({ length: 4 }, (_, i) => {
      const worker = new Worker(new URL("./pulmu-moonbit-worker.mjs", import.meta.url), {
        workerData: { module, memory, frame: BigInt(i * 512), iterations, variable, base: loop.dataBase, offset, lock, ready },
      });
      t.after(() => worker.terminate());
      return worker;
    });
    const started = await Promise.all(workers.map(worker => once(worker, "message")));
    assert.ok(started.every(([message]) => message === "ready"));
    const done = Promise.all(workers.map(worker => once(worker, "message")));
    Atomics.store(gate, 0, 1);
    Atomics.notify(gate, 0);
    let sum = 0n;
    for (const [[retired, partial, reason]] of await done) {
      assert.equal(retired, 5n * iterations);
      assert.equal(reason, 0n);
      sum += partial;
    }
    const total = 4n * iterations;
    assert.equal(new DataView(memory.buffer).getBigUint64(Number(offset + variable), true), total);
    assert.equal(sum, total * (total - 1n) / 2n);
    assert.equal(Atomics.load(new Int32Array(memory.buffer, Number(lock), 1), 0), 0);
  }
});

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

test("compare-exchange, implicit LOCK, fences and precise unlock on faults", () => {
  const ops = ["f0480113", "f0fe0b", "f0660fc113", "488713", "f0480fb113", "488b03",
    "f0480fb113", "0faef0", "0faee8", "0faef8", "0fc1c2", "0fb1d1", "89d1", "0fb1ca"];
  for (const delta of [0n, 7n]) {
    const input = snippet(ops.join(" "));
    const oracle = reference(input);
    const mod = modules[1][1];
    const engines = [initialize(mod, input), translated(mod, input, { lock: 1024n }),
      translated(mod, input, { lock: 1024n, tier: 2 })];
    const values = [0xff00000000000023n, 0x0123456789abcdefn, 0x1020304050607080n, input.dataBase + delta];
    oracle.regs.set(values);
    for (const vm of engines) values.forEach((n, i) => vm.put(i, n));
    for (const op of ops) {
      assert.equal(oracle.ref.interpret(1), 1, op);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, oracle, op);
      }
    }
  }
  const input = snippet("f048ff03");
  const cpu = translated(modules[0][1], input, { lock: 1024n });
  const lock = new Int32Array(cpu.memory.buffer, 1024, 1);
  cpu.put(3, input.dataBase + 4093n);
  assert.equal(cpu.run(1n), 0n);
  assert.equal(cpu.stop(), 8);
  assert.equal(Atomics.load(lock, 0), 0);
  cpu.put(3, input.dataBase);
  assert.equal(cpu.run(1n), 1n);
  assert.equal(cpu.getData(0), 1);
  assert.equal(Atomics.load(lock, 0), 0);
});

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

test("legacy SSE lanes and scalar move upper halves agree across tiers", () => {
  const ops = [
    "660f54c1", "660fdbc1", "660f55c1", "660fdfc1", "660f56c1", "660febc1",
    "660f57c1", "660fefc1", "660ffcc1", "660ffdc1", "660ffec1", "660fd4c1",
    "660ff8c1", "660ff9c1", "660ffac1", "660ffbc1", "660fd5c1", "660f3840c1",
    "660f74c1", "660f75c1", "660f76c1", "660f3829c1", "660f64c1", "660f65c1",
    "660f66c1", "660f3837c1", "660fdac1", "660fdec1", "660feac1", "660feec1",
    "660fe0c1", "660fe3c1", "660fdcc1", "660fddc1", "660fd8c1", "660fd9c1",
    "660fecc1", "660fedc1", "660fe8c1", "660fe9c1",
    "0f57c1", "f30f10c1", "f20f11c8", "f30f7ec1", "660fd6c8",
    "0f1003", "0f2803", "660f2903", "f30f1003", "f20f1103", "660ffe03",
  ];
  const input = snippet(ops.join(" "));
  const oracle = reference(input);
  const mod = modules[1][1];
  const engines = [initialize(mod, input), translated(mod, input), translated(mod, input, { tier: 2 })];
  let state = 0xeec54903cfeda44en;
  const random = () => state = unsigned(state * 6364136223846793005n + 1n);
  oracle.regs[3] = input.dataBase;
  for (const vm of engines) vm.put(3, input.dataBase);
  for (let trial = 0; trial < 12; ++trial) {
    oracle.regs[16] = input.entry;
    for (const vm of engines) vm.put(16, input.entry);
    for (const op of ops) {
      for (let i = 0; i < 4; ++i) {
        const value = trial ? random() : 0x80ff00017fff0000n;
        oracle.xmm[(i >> 1) * 4 + (i & 1)] = value;
        for (const vm of engines) vm.put(26 + i, value);
      }
      assert.equal(oracle.ref.interpret(1), 1, op);
      for (const vm of engines) {
        assert.equal(vm.run(1n), 1n, op);
        compare(vm, oracle, op + " trial " + trial);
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
