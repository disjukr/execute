// SPDX-License-Identifier: MIT
import { pulmuCallPolicies, pulmuFunctionBits } from "../../tier2/specialize/function-options.mjs";

// The sharing mode is part of the page cache key. 0 and 1 are private
// and word-locked pages. Versioned pages use an aligned i64 per stripe.
export const VERSIONED_LOCKS = 2;

function loopBodyFlags(mode) {
  if (!mode) return 0;
  const count=mode==="count" || (typeof mode==="string" && mode.startsWith("count-"));
  const flag=count ? 2 : 1;
  switch(count && mode!=="count" ? mode.slice(6) : mode) {
    case true: case "count": return flag;
    case "shared": return flag | 4;
    case "window": return flag | 4 | 8;
    case "fields": return flag | 4 | 8 | 16;
    case "carry": return flag | 4 | 8 | 16 | 32;
    case "slp": return flag | 4 | 8 | 64;
    case "slp-carry": return flag | 4 | 8 | 16 | 32 | 64;
    default: return 0;
  }
}

// Each instance owns an immutable snapshot until load() replaces it.
// Guest state and the guest's Memory64 are separate from compiler memory.
export class Compiler {
  #vm;
  #profiles;
  static #observer;
  static #engines = new WeakMap();

  static execution(module) {
    if (!this.#engines.has(module)) {
      const sections = WebAssembly.Module.customSections(module, "pulmu.execution");
      if (sections.length !== 1) throw Error("Expected one Pulmu execution module");
      this.#engines.set(module, new WebAssembly.Module(sections[0]));
    }
    return this.#engines.get(module);
  }

  constructor(module, {readProfile, epochAddress = 0n, tagOffset = 0} = {}) {
    this.#vm = new WebAssembly.Instance(module).exports;
    this.#vm.traceX87?.();
    this.#profiles = !!readProfile;
    if (readProfile) {
      this.#vm.connectProfile(readProfile);
      this.#vm.configureProcess(epochAddress, tagOffset);
    }
  }

  load(bytes, base, longMode = true, inputHash) {
    const vm = this.#vm;
    vm.beginCode(bytes.length);
    // Keep the compiler independent of the guest's shared Memory64.
    // Transfer four words per call, including for unaligned PE slices.
    let i = 0;
    if (ArrayBuffer.isView(bytes) && bytes.BYTES_PER_ELEMENT === 1 && bytes.length >= 16) {
      const src = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
      for (; i + 16 <= bytes.length; i += 16)
        vm.putWords(i, src.getUint32(i, true), src.getUint32(i+4, true),
          src.getUint32(i+8, true), src.getUint32(i+12, true));
    }
    for (; i < bytes.length; ++i) vm.putCode(i, bytes[i]);
    if (inputHash !== undefined && vm.sealWorker) return vm.sealWorker(base, Number(longMode), inputHash);
    vm.seal(base, Number(longMode));
    return 0;
  }

  // Flat translations use the compiler's arithmetic instance.
  get arithmetic() {
    const { fp, fpMeta, assist } = this.#vm;
    return { fp, fpMeta, assist };
  }

  probe(pc) { return this.#vm.probe(pc); }

  // WasmGC accepts a typed function reference. Wrap the optional JS
  // observer once per worker, leaving ordinary compiler instances free
  // of timing imports. The two i32 arguments are a stage and a counter.
  measureNext() {
    const timings = {}, metrics = {timings};
    const stages = ["input","discover","prepare","layout","specialize","describe","emit","assemble"];
    const counts = ["nodes","checks","loops","branches","writes","instructions","live","guards","groups","hoisted",
      "pointerLoops","reads","loads","stores","helpers",
      "weightedBlocks","slowBlocks","weightedInstructions","sampledBranches","preferredPaths",
      "mixedBlocks","mixedStack","forwardedLoads","reusedLoads",
      "integerPaths","pathBlocks","pathGuards","pathLoops","inductions",
      "sampledIndirect","twoDestinations","directDispatch","guardedDispatch",
      "backwardDispatch","generalDispatch","frameInputs","frameOutputs","cachedBlocks","cachedGroups",
      "restoredRanges","x87Groups","x87Steps","wasmLocals","indexedLabels",
      "mixedPolicy","mixedCold","mixedShape","mixedBarrier","mixedAddress",
      "mixedExtent","mixedAccess","mixedOverlap","mixedEffect","cachedMixed",
      "sampledLoops","sampledTrips","sustainedLoops",
      "unrolledLoops","unrolledTrips","unrolledDeadWrites","nonCountedLoops",
      "shortLoops","largeLoops","effectLoops","changedCounters","restrictedLoops",
      "arrayLoops","alignedArrays","sampledArrays","skippedArrays","vectorReductions",
      "recordPaths","recordBlocks","recordCalls","deadStores","recordLoops",
      "advisedBlocks","avoidedMixed","avoidedArrays","failedGuards","avoidedPaths",
      "profiledReadGroups","profiledWriteGroups","profiledSections","profiledChecksSaved",
      "singleGroups","singleSteps","singleReadsSaved","affineLoops","affineUnrolled",
      "traceCalls","traceX87","traceLoops","flagRecipes","recoveryOps","regionAddresses","regionLoads","regionAliasGuards","regionRanges","regionScans",
      "regionExpressions","regionDeadNodes","regionBranches","loopBodies","loopPacks","floatLeaves","leafExits","leafChecks","flagHelpers","wordOps","wordLocals","realLoads","realOps","realBits","realStores","foldedWords","inlineWordOps","stackUses","savedLoads",
      "x87BoundInputs","x87Proven","x87Simple","x87Full","x87ProductLocals",
      "privateRecords","privateChecksSaved","privateSpanBlocks","wideX87Groups","wideX87Steps",
      "deferredPCs","deferredFlagSets","lazyFlagInputs","branchLoops","directCallChains","orderedX87Windows","forwardedX87Loads",
      "callerX87Frames","wideX87Frames","deferredX87Tags","hoistedX87Guards"];
    let last;
    if (this.#vm.measureCompile) {
      // (module (import "e" "t" (func (param i32 i32))) (export "t" (func 0)))
      Compiler.#observer ??= new WebAssembly.Module(Uint8Array.of(
        0,97,115,109,1,0,0,0, 1,6,1,96,2,127,127,0,
        2,7,1,1,101,1,116,0,0, 7,5,1,1,116,0,0));
      const { t } = new WebAssembly.Instance(Compiler.#observer, {e:{t(stage, count) {
        if (stage >= stages.length) {
          metrics[counts[stage - stages.length]] = count;
          return;
        }
        const now = performance.now();
        if (stage === 1) metrics.blocks = count;
        timings[stages[stage]] = now - last;
        last = now;
      }}}).exports;
      this.#vm.measureCompile(t);
    }
    last = performance.now();
    return end => {
      timings.output = end - last;
      return metrics;
    };
  }

  releaseInput() { this.#vm.releaseInput(); }
  clearTemplates() { this.#vm.clearTemplates(); }

  blocks() {
    const vm = this.#vm;
    return Array.from({ length: vm.blockCount() }, (_, i) => BigInt.asUintN(64, vm.blockPc(i)));
  }

  // The last attempted spine is diagnostic only. A fallback component
  // may still compile. Older compiler images do not report a stop.
  pathRefusal() {
    return [
      "spineBadHead","spineNoLabel","spineInteriorCycle","spineLowWeight",
      "spineNoBlock","spineSplitPrefix","spineColdCall","spineNoVotes",
      "spineWeakBranch","spineWeakPath","spineSideEntry","spineAmbiguousReturn",
      "spineUnknownExit","spineEarlyCycle","spineLimit","spineHotTail",
    ][this.#vm.pathRefusal?.()-1];
  }

  missingLabels(width, base) {
    const vm = this.#vm;
    // Pinned replay builds may predate the discovery hints.
    const count = vm.missingLabelCount?.();
    if (!count || count > 2) return;
    const missing = Array.from({length:count}, (_, i) => BigInt.asIntN(width, vm.successor(i)-base));
    return {missing, waitingForLabels:!!vm.waitingForLabels()};
  }

  discover(entries, installed = []) {
    const vm = this.#vm;
    for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    const count = vm.discover();
    return { starts: this.blocks(), successors: Array.from({length: count},
      (_, i) => BigInt.asUintN(64, vm.successor(i))) };
  }

  // Load the origin last. Its base is the relocation anchor for all
  // emitted code, including calls made through a different page.
  compileRegion(bytes, windows, edges, entries, maximum, { shared, longMode, atomicEpoch, tier = 2, installed, advice, weights, callLoop, hotPath, pairCount, foldRegion, pruneStores, arrayWalks, extendExit, frameCells, floatArms, loopBodies, fpFunctions, byteFills, passBudget, countPasses, directCalls, callPrefix, callRoots, callChain, indirectCall, inlineHeat }) {
    const vm = this.#vm;
    let end = bytes.length;
    try {
      for (let i = windows.length - 1; i >= 0; --i) {
        const { base, length } = windows[i];
        this.load(bytes.subarray(end - length, end), base, longMode);
        vm.regionPage(Number(!!atomicEpoch));
        end -= length;
      }
      for (let i = 0; i < edges.length; i += 2) vm.regionJump(edges[i], edges[i+1]);
      const regionProfile = tier === 2 && advice instanceof Uint32Array && weights instanceof BigUint64Array &&
        advice.length === weights.length && advice.length <= 128 ? {advice,weights} : undefined;
      return this.compile(entries, maximum, { tier, shared, paged: true, relocate: true, deopt: true,
        installed, weights:inlineHeat, advice:tier === 1 ? advice : false, regionProfile, callLoop, hotPath, pairCount, foldRegion, pruneStores, arrayWalks, extendExit, frameCells, floatArms, loopBodies, fpFunctions, byteFills, passBudget, countPasses, directCalls, callPrefix, callRoots, callChain, indirectCall });
    } finally {
      vm.clearRegion();
    }
  }

  compile(entries, maximum, { follow = true, tier = 1, shared = false, paged = false, relocate = false,
    deopt = false, privateMemory = false, installed, hints, weights, advice, regionProfile, across = false, regroup = false,
    bindTemplates = false, planRegion = false, splitRepair = false, callLoop = false, hotPath = false, pairCount = 0,
    foldRegion = false, pruneStores = false, arrayWalks = false, extendExit = false, frameCells = false, floatArms = false, loopBodies = false, fpFunctions = false, byteFills = false, passBudget = 0, countPasses = false, directCalls = false, callPrefix = false, callRoots = 1, callChain = false, indirectCall = false } = {}) {
    const vm = this.#vm;
    if (hints) for (const hint of hints) vm.applyBaselineHint(hint);
    if (weights && vm.applyWeight) for (const weight of weights) vm.applyWeight(weight);
    if (vm.applyAdvice) {
      if (tier === 1 && (advice === true || advice === "returns")) vm.applyAdvice(0);
      else if (tier === 2 && advice instanceof Uint32Array && advice.length <= 128)
        for (const word of advice) vm.applyAdvice(word);
    }
    if (installed) for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    if (regionProfile) {
      for (let i = 0; i < regionProfile.advice.length; ++i)
        vm.applyRegionProfile(regionProfile.advice[i], regionProfile.weights[i]);
    }
    if (follow === "observed" && this.#profiles)
      vm.observeBranches(Number(across && paged && tier <= 2), Number(regroup));
    // Bits 3..9 count initial owner labels ahead of a borrowed suffix.
    // Only explicit comparisons request the passes in bits 10..31.
    const passes = (foldRegion === true ? 1024 : 0) |
      (pruneStores === true ? 2048 : 0) | (arrayWalks === true ? 4096 : 0) |
      (extendExit === true ? 8192 : 0) | (frameCells === true ? 16384 : 0) |
      (floatArms === true ? 32768 : 0) | (frameCells === "transient" ? 65536 : 0) |
      (tier === 2 ? loopBodyFlags(loopBodies) << 17 : 0) |
      (tier === 2 ? pulmuFunctionBits(fpFunctions,hotPath,callLoop,!hotPath && !callLoop) << 24 : 0);
    const initial = hotPath && Number.isInteger(pairCount) && pairCount >= 2 &&
      pairCount < entries.length && pairCount < 128 ? pairCount : 0;
    const transfer = directCalls===false ? 0 : pulmuCallPolicies.indexOf(directCalls)+1;
    if (!transfer && directCalls!==false) throw Error("Unknown direct call policy");
    const pair=indirectCall==="pair";
    if (indirectCall && (tier!==2 || callPrefix || callChain || callRoots!==1 ||
        (pair?entries.length!==3 || directCalls!=="return":
          indirectCall!==true || entries.length!==2 ||
          !["dispatch","call","return","values","live","adaptive"].includes(directCalls))))
      throw Error("Invalid predicted indirect call");
    if (callChain && (callChain!==true || tier!==2 || callPrefix || callRoots!==1 ||
        entries.length<3 || entries.length>5 || !["dispatch","return","live"].includes(directCalls)))
      throw Error("Invalid two-level direct call");
    if (callRoots!==1 && (!transfer || !callPrefix || !Number.isInteger(callRoots) ||
        callRoots<2 || callRoots>4 || callRoots>=entries.length)) throw Error("Invalid direct call roots");
    const size = vm.compile(Number(!!follow), maximum, tier, Number(shared), Number(paged), Number(relocate),
      Number(deopt), Number(privateMemory), Number(bindTemplates), Number(planRegion), Number(splitRepair),
      Number(!!callLoop) | (hotPath ? 2 : 0) | (tier === 1 && advice === "returns" ? 4 : 0) | initial << 3 | passes,
      Number(byteFills === true) | (tier === 2 ? passBudget << 1 : 0) |
      (countPasses && (tier === 1 ? !!advice : tier === 2 && (passBudget || transfer)) ? 16 : 0) |
      // Keep bit 8 and the next two bits for the prefix and root count.
      (callChain ? 65536 : 0) | (indirectCall ? 131072 : 0) | (pair ? 262144 : 0) |
      (tier === 2 ? ((transfer & 7) << 5) | ((transfer >> 3) << 11) : 0) |
      (tier === 2 && transfer && callPrefix ? 256 | ((callRoots - 1) << 9) : 0));
    if (planRegion && size === 0 && vm.blockCount()) return { planned:true };
    // Only a live Tier 1 caller can opt in to a batch of private
    // bindings. A zero-length body refers to an existing instance.
    if (size < 0) {
      const templates = [];
      let length = 0;
      for (let i = 0; i < -size; ++i) {
        const n = vm.templateCode(i);
        length += n;
        const pcs = Array.from({ length: vm.templateCount(i) }, (_, k) => BigInt.asUintN(64, vm.templatePc(i, k)));
        const origins = new BigUint64Array(pcs.length), args = new BigUint64Array(pcs.length);
        for (let k = 0; k < pcs.length; ++k) {
          origins[k] = vm.templateBinding(i, k, true);
          args[k] = vm.templateBinding(i, k, false);
        }
        templates.push({ key: vm.templateId(i), pcs, origins, args, bytes: n ? this.#output(n) : null });
      }
      vm.finishTemplates();
      return { templates, length };
    }
    return size ? this.#output(size) : null;
  }

  #output(size) {
    const vm = this.#vm;
    const bytes = new Uint8Array(size);
    const view = new DataView(bytes.buffer);
    let i = 0;
    for (; i + 4 <= size; i += 4) view.setUint32(i, vm.outputWord(i), true);
    for (; i < size; ++i) bytes[i] = vm.output(i);
    return bytes;
  }
}
