// SPDX-License-Identifier: MIT
import { Compiler } from "../../pulmu/runtime/compiler.mjs";

// A private compiler per background worker, with no guest memory imports.
// The virtual base is an arbitrary origin. Relocations are applied at run time.
export function createPulmuOptimizer(module) {
  const compiler = new Compiler(module);
  const base = 0x10000000n;
  return function optimize({ bytes, entries, maximum, longMode, shared, measure }) {
    const start = performance.now();
    compiler.load(bytes, base, longMode);
    const pcs = entries.map(offset => base + BigInt(offset));
    const wasm = compiler.compile(pcs, maximum, {tier: 2, shared, paged: true, relocate: true, deopt: true});
    if (!wasm) return { unsupported: true };
    const emitted = performance.now();
    const module = new WebAssembly.Module(wasm);
    const end = performance.now();
    return {
      module, starts: compiler.blocks().map(pc => Number(pc - base)).filter(pc=>pc>=0 && pc<4096), tier: 2, deopt: true, wasm,
      elapsed: end - start,
      ...(measure && {metrics: { emitMs: emitted - start, browserMs: end - emitted }}),
    };
  };
}
