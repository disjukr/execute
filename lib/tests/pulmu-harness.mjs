// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../build-tools.js";
import { materializeKwemu } from "../kwemu/materialize.js";
import { compilePulmu } from "../pulmu/compile.js";

function modules() {
  const load = dir => ["pulmu", "pulmu-oracle"].map(name =>
    new WebAssembly.Module(readFileSync(join(dir, name + ".wasm"))));
  if (process.env.PULMU_TEST_BIN) return load(process.env.PULMU_TEST_BIN);
  const work = mkdtempSync(join(tmpdir(), "execute-pulmu-test-"));
  try {
    const vendor = materializeKwemu(resolve(import.meta.dirname, "../.."), work);
    runCommand([process.env.ZIG ?? "zig", "build", "pulmu-test"], vendor);
    return load(join(vendor, "zig-out/bin"));
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

export const [compilerModule, oracleModule] = modules();
export const compiler = new WebAssembly.Instance(compilerModule).exports;
export const oracle = new WebAssembly.Instance(oracleModule).exports;
export const regsPtr = oracle.init();
export const cpu = oracle.cpu();
export const base = 0x140002000n;
export const codePtr = oracle.page(base, 10);
export const memory = oracle.memory;
export const regs = new BigUint64Array(memory.buffer, Number(regsPtr), oracle.regsSize() / 8);
export const code = new Uint8Array(memory.buffer, Number(codePtr), 4096);
const initial = regs.slice();
export const hex = s => Buffer.from(s.replaceAll(" ", ""), "hex");
export const fib = hex("31c0 ba01000000 85c9 7409 4801d0 4892 ffc9 75f7 c3");

const defaults = {tier:process.env.PULMU_TEST_TIER ?? "tier1"};

export function compile(bytes, offset = 0, options = defaults) {
  const fn = tryCompile(bytes, offset, options);
  assert.ok(fn, "no translation for " + bytes.toString("hex"));
  return fn;
}

export function tryCompile(bytes, offset = 0, options = defaults) {
  const product = compilePulmu(compiler, bytes, offset, options);
  if (!product) return null;
  const mod = new WebAssembly.Module(product.wasm);
  const f = new WebAssembly.Instance(mod, { env: { memory } }).exports.f;
  code.set(bytes);
  const live = codePtr + BigInt(offset - product.prefix);
  const attempt = budget => Number(f(regsPtr, cpu, live, BigInt(budget), oracle.markEpoch(), oracle.stripes(), oracle.pairLock()));
  return {
    ...product, f, attempt,
    run(budget) {
      const result = attempt(budget);
      return result === -1 ? 0 : result;
    },
  };
}

export function reset(gpr = [], flags = 0x202n) {
  regs.set(initial);
  regs.set(gpr);
  regs[16] = base;
  regs[17] = flags;
}

export function compare(fn, budget, expected, data) {
  const before = regs.slice();
  const input = data?.slice();
  const retired = fn.run(budget);
  if (expected !== undefined) assert.equal(retired, expected);
  assert.ok(retired >= 0 && retired <= budget);
  const actual = regs.slice();
  const output = data?.slice();
  regs.set(before);
  if (data) data.set(input);
  if (retired) assert.equal(oracle.interpret(retired), retired);
  assert.deepEqual(actual, regs.slice(), "machine state after " + retired + " instructions");
  if (data) assert.deepEqual(output, data.slice(), "guest memory after " + retired + " instructions");
  return retired;
}
