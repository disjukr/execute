// SPDX-License-Identifier: MIT
import { Compiler } from "./compiler.mjs";
import { validPulmuGraph } from "../../tier2/graph.mjs";
import { pulmuPassBudget, pulmuPassResult, validPulmuCalls, validPulmuPlan } from "../../tier3/specialize/function-options.mjs";

// Keep only the current upload in each of 64 slots. No live guest
// memory, layout hints or module references are retained. The id is
// unique on this worker and is acknowledged after an actual upload.
export function resolvePulmuInput(windows, data) {
  const slot=data.inputSlot;
  if (slot===undefined) return {};
  if (!Number.isInteger(slot) || slot<0 || slot>=64 || data.windows ||
      data.inputHash===undefined) return {missingInput:true};
  if (data.inputId!==undefined) {
    const saved=windows[slot];
    if (!saved || saved.id!==data.inputId || saved.hash!==data.inputHash)
      return {missingInput:true};
    data.bytes=saved.bytes;
    return {};
  }
  if (!(data.bytes instanceof Uint8Array) || data.bytes.length>4110) return {missingInput:true};
  windows[slot]={id:data.id,hash:data.inputHash,bytes:data.bytes};
  return {retainedInput:true};
}

// Ask the browser to prepare a freshly generated entry on the compiler
// worker. A zero budget returns before any frame, page or observer access.
// Even a malformed access cannot see a CPU or any guest bytes here.
let pulmuPreparationImports;
export function preparePulmuEntry(module) {
  if (!pulmuPreparationImports) {
    const unused = () => { throw Error("Pulmu zero-budget entry called a service"); };
    const env = {memory:new WebAssembly.Memory({initial:0n, maximum:0n, address:"i64", shared:true}),
      leaseTags:new WebAssembly.Global({value:"i32",mutable:true},0),
      lowPages:0n, epochAddress:0n, page:unused, fp:unused, fpMeta:unused, assist:unused, version:unused, probe:unused};
    for (let i = 0; i < 10; ++i) env["m" + i] = unused;
    pulmuPreparationImports = {env};
  }
  const entry = new WebAssembly.Instance(module, pulmuPreparationImports).exports.f;
  if (entry(0n, 0n, 0n, 0n, 0n) !== 0n) throw Error("Invalid zero-budget Pulmu entry");
}

// A private compiler per background worker, with no guest memory imports.
// The virtual base is an arbitrary origin. Relocations are applied at run time.
export function createPulmuOptimizer(module, {foldRegion = false, pruneStores = false, arrayWalks:walks = false,
  extendExit = false, frameCells = false, floatArms = false, loopBodies = false, fpFunctions = false, byteFills:fills = false} = {}) {
  const compiler = new Compiler(module);
  const base = 0x10000000n;
  return function optimize(job) {
    const {bytes, entries, maximum, longMode, shared, measure, hints, weights, installed,
      tier: requested, windows, edges, atomicEpoch, inputHash, advice, callLoop, hotPath, pairCount, loopBody,
      fpFunctions: requestedFunctions, passPlan} = job;
    const graph = requested === "tier2";
    if (graph ? !validPulmuGraph(job) :
        requested!==undefined && requested!=="tier1" && requested!=="tier3") return {unsupported:true};
    const byteFills = fills || (requested === "tier1" && !longMode && job.byteFills === true);
    if ((job.directCalls || job.callPrefix || job.callRoots!==undefined || job.callChain!==undefined || job.indirectCall!==undefined || job.inlineHeat!==undefined) && (!validPulmuCalls(job) || foldRegion || pruneStores || walks ||
        extendExit || frameCells || floatArms || loopBodies || fpFunctions || byteFills))
      return {unsupported:true};
    if (passPlan && (!validPulmuPlan(job) || foldRegion || pruneStores || walks || extendExit ||
        frameCells || floatArms || loopBodies || fpFunctions || byteFills))
      return {unsupported:true};
    const report = (measure || loopBody) && compiler.measureNext();
    const start = performance.now();
    const width = longMode ? 64 : 32;
    const at = offset => BigInt.asUintN(width, base + BigInt(offset));
    // A promoted graph can carry exactly the same observations as its
    // baseline. Direct callers predating explicit tiers still use hints.
    const tier = graph ? 2 : requested === "tier3" ? 3 : requested === "tier1" ? 1 : hints ? 1 : 3;
    // Keep the profiled Tier 1 bytecode and its counters fixed in replay.
    const arrayWalks = walks === "tier3" ? tier === 3 : walks;
    let wasm, cachedSteps=0;
    if (windows) {
      const pages = windows.map(({delta,length}) => ({base:at(delta),length}));
      wasm = compiler.compileRegion(bytes, pages, edges.map(at), entries.map(at), maximum,
        graph ? {shared,longMode,atomicEpoch,tier} :
        {shared,longMode,atomicEpoch,tier,installed:installed?.map(at),advice,weights,callLoop,hotPath,pairCount,foldRegion,pruneStores,arrayWalks,extendExit,frameCells,floatArms,byteFills,
          passBudget:passPlan && pulmuPassBudget(passPlan),countPasses:job.countPasses===true,
          directCalls:job.directCalls,callPrefix:job.callPrefix,callRoots:job.callRoots,callChain:job.callChain,indirectCall:job.indirectCall,inlineHeat:job.inlineHeat,
          loopBodies:!passPlan && (loopBody || loopBodies),
          fpFunctions:(hotPath || callLoop) && (requestedFunctions ?? fpFunctions)});
    } else {
      cachedSteps=compiler.load(bytes, base, longMode, inputHash);
      wasm = compiler.compile(entries.map(at), maximum, {
        tier, shared, paged: true, relocate: true, deopt: true, hints, weights, advice, installed: installed?.map(at), arrayWalks, loopBodies, fpFunctions, byteFills,
      });
    }
    if (!wasm) {
      const hints = windows && (hotPath || callLoop) && compiler.missingLabels(width, base);
      const refusal = hotPath && job.countPasses && compiler.pathRefusal();
      return { unsupported: true, ...((hotPath || graph) && {elapsed:performance.now()-start}),
        ...(refusal && {refusal}), ...hints };
    }
    const emitted = performance.now();
    let metrics = loopBody && report(emitted);
    // A single-loop subscription must keep the measured Tier 1 on a
    // failed proof. Do not install a second copy of the general arm.
    if (loopBody && (metrics?.loopBodies!==1 || metrics.blocks!==1))
      return {unsupported:true,elapsed:emitted-start};
    const module = new WebAssembly.Module(wasm);
    const selection = passPlan && pulmuPassResult(module,passPlan);
    if (passPlan && !selection) return {unsupported:true,elapsed:performance.now()-start};
    const prepare = tier === 1;
    const built = report && prepare ? performance.now() : 0;
    if (prepare) preparePulmuEntry(module);
    const end = performance.now();
    if (!loopBody && report) metrics = report(emitted);
    if (metrics?.blocks && windows?.length > 1) {
      // This subset also contributes to the per-tier compilation totals.
      metrics.regionBlocks = metrics.blocks;
      metrics.regionWeighted = metrics.weightedBlocks ?? 0;
      metrics.regionAdvised = metrics.advisedBlocks ?? 0;
      metrics.regionPaths = metrics.preferredPaths ?? 0;
    }
    return {
      module, starts: windows ? compiler.blocks().map(pc => BigInt.asIntN(width, pc - base))
        : compiler.blocks().map(pc => Number(pc - base)).filter(pc=>pc>=0 && pc<4096),
      tier, deopt: true, wasm, wasmBytes: wasm.length,
      ...(selection && {selection}),
      // A second subscriber incurs no additional compilation time.
      // Keep the cost estimate for its independent promotion decision.
      elapsed: end - start, compileMs: end - start,
      ...(metrics && {metrics: { ...metrics, wasmBytes: wasm.length, cachedSteps,
        cachedInputs: Number(cachedSteps > 0),
        // Entry preparation is already included in browserMs.
        preparedModules: Number(prepare), entrySetupMs: prepare ? end - built : 0,
        emitMs: emitted - start, browserMs: end - emitted }}),
    };
  };
}
