// SPDX-License-Identifier: MIT
// Exercise the Windows host and its linked CPU entry. The Wasm body
// consumes the whole slice so this measures the fixed cost per crossing.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { guestCore } from "../lib/tests/guest-memory.mjs";

function assemble(input) {
  return new WebAssembly.Module(execFileSync("wat2wasm",
    ["--enable-memory64", "--enable-threads", "-", "-o", "-"], { input, windowsHide: true }));
}

const roots = process.argv.slice(2);
if (!roots.length) throw Error("Pass one or more --pulmu-cpu build directories");

const yieldCpu = new WebAssembly.Instance(assemble(`(module (func (export "yield")))`)).exports.yield;
const driver = assemble(`(module
  (import "env" "step" (func $step (result i32)))
  (func (export "run") (param $count i32)
    loop $again
      (if (call $step) (then unreachable))
      (br_if $again (local.tee $count (i32.sub (local.get $count) (i32.const 1))))
    end))`);
const linked = assemble(`(module
  (import "env" "memory" (memory i64 256 262144 shared))
  (func (export "chain") (param $f i64) (param $budget i64) (param $epoch i64) (param $pc i64)
      (result i64)
    (i64.store offset=128 (local.get $f) (i64.add (local.get $pc) (i64.const 1)))
    (i64.store (local.get $f) (i64.xor (i64.load (local.get $f)) (local.get $pc)))
    (i64.store offset=136 (local.get $f) (i64.xor (i64.load offset=136 (local.get $f)) (i64.const 1)))
    (i64.store offset=208 (local.get $f) (i64.add (i64.load offset=208 (local.get $f)) (i64.const 1)))
    local.get $budget))`);

function measure(root) {
  const image = new WebAssembly.Module(readFileSync(join(root, "assets/process.wasm")));
  // All the timed calls, including the yield at the end of a slice, stay in Wasm.
  const core = guestCore(image, undefined, { yieldCpu });
  const { chain } = new WebAssembly.Instance(linked, { env: { memory: core.memory } }).exports;
  core.pulmuChains.set(2, chain); // x64, only the main guest thread
  const { run } = new WebAssembly.Instance(driver, { env: { step: core.step } }).exports;
  let pc = core.pc();
  return count => {
    const start = performance.now();
    run(count);
    const elapsed = performance.now() - start;
    pc += BigInt(count);
    assert.equal(core.pc(), pc);
    return 1e6 * elapsed / count;
  };
}

const engines = roots.map(measure);
const samples = engines.map(() => []);
for (const run of engines) run(90000);
for (let round = 0; round < 21; round++) {
  for (let step = 0; step < engines.length; step++) {
    const i = (round + step) % engines.length;
    samples[i].push(engines[i](225000));
  }
}
const median = series => series.toSorted((a, b) => a - b)[series.length >> 1];
console.table(samples.map((series, i) => ({
  root: roots[i],
  medianNs: +median(series).toFixed(2),
  pairedRatio: +median(series.map((v, j) => v / samples[0][j])).toFixed(3),
  fasterRounds: i ? series.filter((v, j) => v < samples[0][j]).length : undefined,
})));
