// SPDX-License-Identifier: MIT
import { Compiler } from "../../pulmu/runtime/compiler.mjs";

// A private compiler per background worker, with no guest memory imports.
// The virtual base is an arbitrary origin. Relocations are applied at run time.
export function createPulmuOptimizer(module) {
  const compiler = new Compiler(module);
  const base = 0x10000000n;
  return function optimize({ bytes, entries, maximum, longMode, shared, measure, hints, installed }) {
    const start = performance.now();
    compiler.load(bytes, base, longMode);
    const at = offset => base + BigInt(offset);
    const tier = hints ? 1 : 2;
    const wasm = compiler.compile(entries.map(at), maximum, {
      tier, shared, paged: true, relocate: true, deopt: true, hints, installed: installed?.map(at),
    });
    if (!wasm) return { unsupported: true };
    const emitted = performance.now();
    const module = new WebAssembly.Module(wasm);
    const end = performance.now();
    return {
      module, starts: compiler.blocks().map(pc => Number(pc - base)).filter(pc=>pc>=0 && pc<4096),
      tier, deopt: true, wasm, wasmBytes: wasm.length,
      // A second subscriber incurs no additional compilation time.
      // Keep the cost estimate for its independent promotion decision.
      elapsed: end - start, compileMs: end - start,
      ...(measure && {metrics: { emitMs: emitted - start, browserMs: end - emitted }}),
    };
  };
}
