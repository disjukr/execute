// SPDX-License-Identifier: MIT
import { Compiler } from "../../pulmu/runtime/compiler.mjs";

// A private compiler per background worker, with no guest memory imports.
// The virtual base is an arbitrary origin. Relocations are applied at run time.
export function createPulmuOptimizer(module) {
  const compiler = new Compiler(module);
  const base = 0x10000000n;
  return function optimize({ bytes, entries, maximum, longMode, shared, measure, hints, weights, installed,
    tier: requested, windows, edges, atomicEpoch, inputHash }) {
    const report = measure && compiler.measureNext();
    const start = performance.now();
    const width = longMode ? 64 : 32;
    const at = offset => BigInt.asUintN(width, base + BigInt(offset));
    // A promoted graph can carry exactly the same observations as its
    // baseline. Direct callers predating explicit tiers still use hints.
    const tier = requested === "tier2" ? 2 : requested === "tier1" ? 1 : hints ? 1 : 2;
    let wasm, cachedSteps=0;
    if (windows) {
      const pages = windows.map(({delta,length}) => ({base:at(delta),length}));
      wasm = compiler.compileRegion(bytes, pages, edges.map(at), entries.map(at), maximum,
        {shared,longMode,atomicEpoch,tier,installed:installed?.map(at)});
    } else {
      cachedSteps=compiler.load(bytes, base, longMode, inputHash);
      wasm = compiler.compile(entries.map(at), maximum, {
        tier, shared, paged: true, relocate: true, deopt: true, hints, weights, installed: installed?.map(at),
      });
    }
    if (!wasm) return { unsupported: true };
    const emitted = performance.now();
    const module = new WebAssembly.Module(wasm);
    const end = performance.now();
    return {
      module, starts: windows ? compiler.blocks().map(pc => BigInt.asIntN(width, pc - base))
        : compiler.blocks().map(pc => Number(pc - base)).filter(pc=>pc>=0 && pc<4096),
      tier, deopt: true, wasm, wasmBytes: wasm.length,
      // A second subscriber incurs no additional compilation time.
      // Keep the cost estimate for its independent promotion decision.
      elapsed: end - start, compileMs: end - start,
      ...(report && {metrics: { ...report(emitted), wasmBytes: wasm.length, cachedSteps,
        cachedInputs: Number(cachedSteps > 0),
        emitMs: emitted - start, browserMs: end - emitted }}),
    };
  };
}
