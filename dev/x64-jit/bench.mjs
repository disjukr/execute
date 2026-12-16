import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { cpus } from "node:os";
import { join, resolve } from "node:path";

const out = resolve(import.meta.dirname, "../../build/x64-jit");
const read = name => readFileSync(join(out, name));
const sha = bytes => createHash("sha256").update(bytes).digest("hex");
const now = () => performance.now();
const trap = name => () => { throw Error("Unexpected helper " + name); };
const kwModule = new WebAssembly.Module(read("kwemu.wasm"));
const vModule = new WebAssembly.Module(read("v64.wasm"));
const probe = new WebAssembly.Module(read("trace.wasm"));

const base = 0x10000, end = base + 4096, dataAddress = 0x20000;
const count = 4096, start = 0x234567890abcdn, key = 0x1122334455667788n;
const u64 = x => BigInt.asUintN(64, x);
const values = BigUint64Array.from({ length: 512 }, (_, i) => u64(0x8754321000003n * BigInt(i + 1)));
const vectors = {
  scalar: [1.5, 0.25, 0.5].map(x => Float64Array.of(x, 0)),
  packed: [
    BigUint64Array.of(0x100000009n, 0x7700000001n),
    BigUint64Array.of(0x333333330004n, 0x600000005n),
    BigUint64Array.of(0x123456789n, 0x999999999n),
  ],
  float4: [
    Float32Array.of(1, 2, -1, -2),
    Float32Array.of(0.9999, 1.0001, 0.9998, 1.0002),
    Float32Array.of(0.125, -0.25, 0.5, -1),
  ],
};

// Independent reference, evaluated once outside any measurement.
function expected(name) {
  let ax = start;
  const [acc, a, b] = vectors[name] ?? [];
  let lanes = acc?.slice();
  for (let i = count; i > 0; i--) {
    const n = BigInt(i);
    switch (name) {
      case "integer": ax = u64(ax * 1664525n + 1013904223n) ^ key; break;
      case "branch": ax = u64((i & 1 ? ax ^ key : ax) + n); break;
      case "read": ax = u64(ax + values[i & 511]) ^ key; break;
      case "write": ax = u64(ax + key + n); break;
      case "scalar": lanes[0] += a[0] + b[0]; break;
      case "packed": lanes = lanes.map((x, j) => u64(x + a[j]) ^ b[j]).reverse(); break;
      case "float4": lanes = lanes.map((x, j) => Math.fround(x * a[j]) + b[j]); break;
      default: throw Error(name);
    }
  }
  return { ax, lanes };
}

const binary = read("kernels.bin");
let offset = 0;
// The conditional XOR in "branch" runs on half the iterations.
const cases = [
  ["integer", 5], ["branch", 5.5], ["read", 6], ["write", 7],
  ["scalar", 4], ["packed", 5], ["float4", 4],
].map(([name, ops]) => {
  const length = binary[offset++];
  const bytes = binary.subarray(offset, offset + length);
  offset += length;
  assert.equal(bytes.length, length);
  assert.equal(bytes.at(-1) - 256, -length, "expected final JNZ to the start");
  return { name, bytes, pc: end - length, instructions: count * ops, ...expected(name) };
});
assert.equal(offset, binary.length);

function state(test, buffer, data, xmm, stride) {
  const words = new BigUint64Array(buffer, data, 512);
  words.set(values);
  const inputs = vectors[test.name];
  inputs?.forEach((v, i) => new Uint8Array(buffer, xmm + i * stride, 16).set(new Uint8Array(v.buffer)));
  const lanes = inputs && new inputs[0].constructor(buffer, xmm, inputs[0].length);
  return {
    reset() {
      if (inputs) lanes.set(inputs[0]);
    },
    verify(ip, cx, ax) {
      assert.equal(ip, BigInt(end), test.name + " instruction pointer");
      assert.equal(cx, 0n, test.name + " loop counter");
      assert.equal(u64(ax), test.ax, test.name + " accumulator");
      if (lanes) assert.deepEqual([...lanes], [...test.lanes], test.name + " XMM result");
      if (test.name === "write") {
        for (let i = 0; i < 512; i++) assert.equal(words[i], key + BigInt(i || 512));
      } else if (test.name === "read") {
        assert.deepEqual([...words], [...values]);
      }
    },
  };
}

function kwemu(test) {
  const memory = new WebAssembly.Memory({ initial: 256n, maximum: 262144n, address: "i64", shared: true });
  const { buffer } = memory;
  const pending = [], installed = new Map();
  const browser = {
    memory,
    retireSharedJit: trap("JIT eviction"),
    publishSharedJit(slot, gen, pc, ptr, len) {
      const bytes = new Uint8Array(buffer, Number(ptr), Number(len)).slice();
      pending.push({ slot, gen, pc: Number(pc), bytes });
    },
  };
  const core = new WebAssembly.Instance(kwModule, { browser }).exports;
  core.initializeProcessMemory();
  core.jitTable.grow(core.slots());
  core.setup();
  core.setSharedJitThreshold(32768); // lib/browser/run.js
  new Uint8Array(buffer, core.source(), 4096).set(test.bytes, test.pc - base);
  const regs = state(test, buffer, core.data(), core.xmm(), 32);
  function go() {
    core.reset(test.pc, test.trips ?? count, start, key, dataAddress);
    regs.reset();
    const rc = core.run(test.instructions);
    if (rc) throw Error("kwemu event " + rc + " at " + core.ip().toString(16));
  }
  function verify() {
    regs.verify(core.ip(), core.cx(), core.ax());
    assert.equal(core.remaining(), 0n);
  }
  let bytes = 0, wasmMs = 0, elapsed = 0, readyMs = 0, firstMs = 0, heat = 0;
  for (let i = 1; i <= 30; i++) {
    const begin = now();
    go();
    elapsed += now() - begin;
    if (i === 1) firstMs = elapsed;
    verify();
    while (pending.length) {
      const item = pending.shift();
      const t = now();
      const mod = new WebAssembly.Module(item.bytes);
      const env = { memory, table: core.__indirect_function_table };
      const jit = new WebAssembly.Instance(mod, { env }).exports.f;
      core.jitTable.set(item.slot, jit);
      core.install(item.slot, item.gen);
      wasmMs += now() - t;
      bytes += item.bytes.length;
      installed.set(item.pc, { ...item, jit });
      readyMs = elapsed + wasmMs;
      heat = i;
    }
    if (installed.has(test.pc) && i >= 16 && i >= heat + 4) break;
  }
  assert.ok(installed.has(test.pc), "kwemu did not compile the loop entry");

  // Observe one invocation after timing. Do not instrument the hot path.
  function trace() {
    let calls = 0, sideExits = 0, handbacks = 0;
    for (const { slot, jit } of installed.values()) {
      function observe(...args) {
        const result = jit(...args);
        const exit = Number(result & 255n);
        calls++;
        if (exit < 64) handbacks++;
        if (exit >= 128) sideExits++;
        return result;
      }
      core.jitTable.set(slot, new WebAssembly.Instance(probe, { env: { observe } }).exports.f);
    }
    try {
      go();
      verify();
      assert.ok(calls > 0);
      assert.equal(handbacks, 0, "kwemu returned to the interpreter");
      assert.equal(pending.length, 0, "kwemu compiled more code during measurement");
      return { calls, sideExits, handbacks };
    } finally {
      for (const { slot, jit } of installed.values()) core.jitTable.set(slot, jit);
    }
  }
  return { go, verify, trace, info: { bytes, modules: installed.size, wasmMs, readyMs, firstMs, heat } };
}

function v64(test) {
  const env = Object.fromEntries(WebAssembly.Module.imports(vModule).map(({ name }) => [name, trap(name)]));
  const core = new WebAssembly.Instance(vModule, { env }).exports;
  const { memory } = core;
  const data = core.bench_setup(BigInt(dataAddress));
  new Uint8Array(memory.buffer, core.bench_source(), 4096).set(test.bytes, test.pc - base);
  const begin = now();
  const ptr = core.bench_compile(test.pc - base);
  const [instructions, templated, blocks, bytes] = new Uint32Array(memory.buffer, ptr, 4);
  assert.equal(templated, instructions, test.name + " must be fully compiled");
  const copy = new Uint8Array(memory.buffer, core.bench_bytes(), bytes).slice();
  const t = now();
  const mod = new WebAssembly.Module(copy);
  const e = { m: memory };
  for (const { name, kind } of WebAssembly.Module.imports(mod)) {
    if (kind === "function") e[name] = name === "x64_page_flags" ? core[name] : trap(name);
  }
  const page = new WebAssembly.Instance(mod, { e }).exports.f;
  const wasmMs = now() - t, readyMs = now() - begin;
  const regs = state(test, memory.buffer, data, core.bench_xmm(), 16);
  function go() {
    core.bench_reset(test.pc, test.trips ?? count, start, key, dataAddress);
    regs.reset();
    const retired = page(test.instructions);
    if (retired !== test.instructions || core.bench_exit()) {
      throw Error("Unexpected v64 page exit after " + retired + " instructions");
    }
  }
  function verify() {
    regs.verify(core.bench_ip(), core.bench_cx(), core.bench_ax());
  }
  const first = now();
  go();
  const firstMs = readyMs + now() - first;
  verify();
  const info = { bytes, modules: 1, blocks, instructions, templated, wasmMs, readyMs, firstMs };
  return { go, verify, info };
}

function median(numbers) {
  const values = [...numbers].sort((a, b) => a - b);
  return (values[(values.length - 1) >> 1] + values[values.length >> 1]) / 2;
}

function stats(samples) {
  const center = median(samples);
  return { median: center, mad: median(samples.map(x => Math.abs(x - center))), samples };
}

function run({ go, verify }, calls) {
  const t = now();
  for (let i = 0; i < calls; i++) go();
  const elapsed = now() - t;
  verify();
  return elapsed * 1e6 / (count * calls);
}

function compare(test, order, rounds) {
  const [a, b] = order ? [v64(test), kwemu(test)] : [kwemu(test), v64(test)];
  const [k, v] = order ? [b, a] : [a, b];
  const ks = [], vs = [];
  const detail = { name: test.label ?? test.name, hex: test.bytes.toString("hex"), instructions: test.instructions };
  if (rounds === 0) {
    run(a, 1);
    run(b, 1);
    return { ...detail, kwemu: { ...k.info, ...k.trace() }, v64: v.info };
  }
  // Warm V8 itself, then choose a common batch size of at least ~30 ms on the faster engine.
  run(a, 256);
  run(b, 256);
  const ns = Math.min(run(a, 384), run(b, 384));
  const calls = Math.max(128, Math.min(8192, Math.ceil(30e6 / (count * ns))));
  for (let i = 0; i < rounds; i++) {
    if ((i + order) % 2 === 0) {
      ks.push(run(k, calls));
      vs.push(run(v, calls));
    } else {
      vs.push(run(v, calls));
      ks.push(run(k, calls));
    }
  }
  return {
    ...detail, callsPerSample: calls,
    kwemu: { ...k.info, ...k.trace(), ...stats(ks) },
    v64: { ...v.info, ...stats(vs) },
    v64Speedup: stats(ks.map((n, i) => n / vs[i])),
  };
}

// Repeat only register arithmetic, keeping its dependency chain. The total work stays at
// 4096 copies of the body. Only the loop counter and JNZ run less often.
function loopCases() {
  const tests = [];
  for (const test of cases.filter(t => vectors[t.name])) {
    const body = test.bytes.subarray(0, -4);
    assert.equal(test.bytes.subarray(-4, -1).toString("hex"), "ffc975");
    const ops = test.instructions / count - 2;
    for (const copies of [1, 4, 8]) {
      for (const sub of [false, true]) {
        const tail = Buffer.from(sub ? "83e9017500" : "ffc97500", "hex");
        const bytes = Buffer.concat([...Array(copies).fill(body), tail]);
        assert.ok(bytes.length <= 128);
        bytes[bytes.length - 1] = 256 - bytes.length;
        const trips = count / copies;
        tests.push({ ...test, bytes, trips, pc: end - bytes.length,
          instructions: (ops * copies + 2) * trips,
          label: test.name + "/" + (sub ? "sub" : "dec") + "/" + copies });
      }
    }
  }
  return tests;
}

const coldCase = process.argv.find(arg => arg.startsWith("--first="))?.slice(8);
const smoke = process.argv.includes("--smoke") || coldCase !== undefined;
const reverse = process.argv.includes("--reverse");
const rounds = smoke ? 0 : 12;
const loops = process.argv.includes("--loops");
const selected = coldCase !== undefined ? cases.filter(t => t.name === coldCase) : loops ? loopCases() : cases;
assert.ok(selected.length, "unknown first-run case");
const results = [];
for (const [i, test] of (reverse ? [...selected].reverse() : selected).entries()) {
  results.push(compare(test, (i + Number(reverse)) % 2, rounds));
}
const report = {
  build: JSON.parse(read("build.json")),
  sha256: Object.fromEntries(["kwemu.wasm", "v64.wasm", "kernels.bin"].map(name => [name, sha(read(name))])),
  node: process.version, v8: process.versions.v8, cpu: cpus()[0].model,
  iterations: count, rounds, reverse, unit: "ns per copy of kernel body", results,
};
if (coldCase !== undefined) {
  console.log(JSON.stringify(results[0]));
} else if (smoke) {
  console.log("Verified", results.map(row => row.name).join(", "));
} else {
  console.log("Warm ns per iteration. v64 speedup > 1 favors v64.");
  console.table(results.map(({ name, kwemu: k, v64: v, v64Speedup: s }) => ({
    name, kwemu: k.median.toFixed(2), v64: v.median.toFixed(2),
    "v64 speedup": s.median.toFixed(2), "speedup MAD": s.mad.toFixed(3),
    "kwemu bytes": k.bytes, "v64 bytes": v.bytes,
  })));
  const file = join(out, (loops ? "loops-" : "") + (reverse ? "reverse.json" : "results.json"));
  writeFileSync(file, JSON.stringify(report, null, 2) + "\n");
  console.log("Raw measurements in", file);
}
