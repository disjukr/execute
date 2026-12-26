// SPDX-License-Identifier: MIT
import type { PulmuEvent } from "../browser/index";

// Leave the cross-worker telemetry disabled during normal timing runs.
export function collectPulmu(target: object) {
  type Report = Extract<PulmuEvent, {kind:"pulmuStats"}>;
  const threads = new Map<string, Report>(), details = new Map<string, Report>();
  let session:string | undefined;
  const reasons = {entry:0, pdata:0, hot:0, profile:0, builtin:0, promote:0, resume:0, follow:0};
  const startup = {ready:0, pending:0};
  const tiers = {tier1:0, tier2:0, aot:0};
  const packs = {files:[] as string[], extra:0, compressed:0, size:0, elapsed:0};
  const counts = ["nodes","live","blocks","scans","fallthroughs","constants","branches","pruned","loops",
    "reused","transfers","guards","memoryPhis","subranges","hoisted","hoistedProbes",
    "checks","writes","instructions","groups","cachedInputs","cachedSteps","pointerLoops",
    "reads","loads","stores","helpers","weightedBlocks","slowBlocks",
    "regionBlocks","regionWeighted","regionAdvised","regionPaths",
    "weightedInstructions","sampledBranches","preferredPaths","referencedInputBytes",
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
    "workerStarts","startupMs","coldJobs","preparedModules","entrySetupMs",
    "advisedBlocks","avoidedMixed","avoidedArrays","failedGuards","avoidedPaths",
    "profiledReadGroups","profiledWriteGroups","profiledSections","profiledChecksSaved"] as const;
  const empty = () => ({jobs:0, wasmBytes:0, browserMs:0, queueMs:0, peak:0, dispatchMs:0, sourceBytes:0, subscribers:0,
    ...Object.fromEntries(counts.map(name => [name,0])) as Record<typeof counts[number],number>,
    timings:{} as Record<string,number>});
  const compilation = empty(), byTier = new Map<string,typeof compilation>();
  const copy = (row:typeof compilation) => ({...row,timings:{...row.timings}});
  const pool = {jobs:0,elapsed:0,built:0,restored:0,unsupported:0,unchanged:0,failed:0,cancelled:0,abandoned:0,
    discardedMs:0, promotions:0,promotionMs:0,expectedCostMs:0,expectedSavingsMs:0};
  const cache = {joined:0, memory:0, disk:0, inline:0, pack:0, stored:0, lookups:0, lookupMs:0, traceHits:0, traceStores:0};
  let folded = 0, unrolled = 0, learned = 0, cycles = 0, paths = 0, forwards = 0, replayed = 0, precompiled = 0;
  const readings = {
    pulmuThreads(reports:Map<string, Report>) {
      return Array.from(reports, ([thread,t]) => {
        const entries = details.get(thread)?.entries ?? [];
        const attributed = entries.reduce((n,e) => n + e.retired,0n);
        return {thread,final:t.final,cpuMs:t.cpuMs,pulmuMs:t.pulmuMs,serviceMs:t.serviceMs,installMs:t.installMs,
          ...(t.baseline && {baseline:t.baseline}),
          ...(t.timings && {timings:t.timings}),
          ...(details.get(thread)?.x87 && {x87:details.get(thread)?.x87}),
          ...(details.get(thread)?.usage && {usage:details.get(thread)?.usage}),
          ...(details.get(thread)?.hostWaits && {hostWaits:details.get(thread)?.hostWaits}),
          ...(t.transfers && {transfers:t.transfers,edges:details.get(thread)?.edges}),
          entries:entries.length,charged:String(t.charged),retired:String(t.retired),attributed:String(attributed)};
      });
    },
    pulmuFunctions() {
      // The standalone CPU omits unused translations until their first
      // call. Use its stable slot even if a preceding slot just ran.
      // The classic broker appends entries in first-seen order.
      return Array.from(details, ([thread,{entries=[]}]) => entries.map((e,instance) => ({
        thread, instance:e.instance ?? instance, image:e.image, rva:e.rva, pc:String(e.pc), tier:e.tier, cache:e.cache, linked:e.linked,
        ...(e.bodyId!==undefined && {bodyId:e.bodyId, bodyBytes:e.bodyBytes, links:e.links, linkIndex:e.linkIndex}),
        ...(e.frameInputs!==undefined && {frameInputs:e.frameInputs,frameOutputs:e.frameOutputs,wasmLocals:e.wasmLocals}),
        ...(e.blockCounts && {blockCounts:e.blockCounts}),
        calls:String(e.calls), retired:String(e.retired), misses:String(e.misses), traced:String(e.traced),
        skipped:String(e.skipped ?? 0), shortBudget:String(e.shortBudget ?? 0),
        longest:String(e.longest), elapsed:e.elapsed, trial:e.trial, timing:e.timing,
        training:e.training && {...e.training,balance:String(e.training.balance)},
      }))).flat().sort((a,b) => b.elapsed-a.elapsed);
    },
    pulmuStats(reports:Map<string, Report>) {
      let retired = 0n, cycleRetired = 0n, charged = 0n, calls = 0n, builtinCalls = 0n, misses = 0n;
      let precompiledRetired = 0n, packedRetired = 0n, tier2Retired = 0n, inlinedRetired = 0n;
      const execution = {cpuMs:0, pulmuMs:0, serviceMs:0, installMs:0};
      let baseline:Report["baseline"];
      for (const t of reports.values()) {
        if (t.baseline) {
          if (!baseline) baseline={...t.baseline};
          else for (const key of Object.keys(baseline) as Array<keyof typeof baseline>)
            baseline[key] += t.baseline[key];
        }
        retired += t.retired;
        cycleRetired += t.cycleRetired;
        precompiledRetired += t.precompiledRetired;
        packedRetired += t.packedRetired ?? 0n;
        tier2Retired += t.tier2Retired ?? 0n;
        inlinedRetired += t.inlinedRetired ?? 0n;
        charged += t.charged;
        calls += t.calls;
        builtinCalls += t.builtinCalls;
        misses += t.misses;
        // A comparison runtime may predate timing telemetry.
        execution.cpuMs += t.cpuMs ?? 0;
        execution.pulmuMs += t.pulmuMs ?? 0;
        execution.serviceMs += t.serviceMs ?? 0;
        execution.installMs += t.installMs ?? 0;
      }
      return {
        retired:String(retired), cycleRetired:String(cycleRetired), charged:String(charged),
        calls:String(calls), builtinCalls:String(builtinCalls), precompiledRetired:String(precompiledRetired),
        misses:String(misses), packedRetired:String(packedRetired), tier2Retired:String(tier2Retired),
        threads:reports.size, learned, cycles, paths, forwards, inlinedRetired:String(inlinedRetired), replayed, folded, unrolled, precompiled,
        reasons:{...reasons}, startup:{...startup}, packs:{...packs,files:[...packs.files]},
        tiers:{...tiers}, cache:{...cache}, execution, pool:{...pool}, compilation:copy(compilation),
        compilationByTier:Object.fromEntries(Array.from(byTier, ([tier,row]) => [tier,copy(row)])),
        ...(baseline && {baseline}),
      };
    },
  };
  Object.assign(target, {
    pulmuThreads:() => readings.pulmuThreads(threads),
    pulmuFunctions:readings.pulmuFunctions,
    pulmuStats:() => readings.pulmuStats(threads),
    // A live CPU summary may be many slices ahead of its breakdown.
    // Keep the totals that arrived with the last rows for *each* worker.
    // Compiler events have their own clock and are always current.
    pulmuSnapshot:() => ({
      session:session ??= Array.from(crypto.getRandomValues(new Uint32Array(4))).join("-"),
      capturedMs:performance.now(),
      stats:readings.pulmuStats(details), threads:readings.pulmuThreads(details), entries:readings.pulmuFunctions(),
    }),
  });
  return (event: PulmuEvent) => {
    if (event.kind === "pulmuPack") {
      packs.files.push(event.name);
      if (event.extra) ++packs.extra;
      packs.size += event.size;
      packs.compressed += event.compressed;
      packs.elapsed += event.elapsed;
      return;
    }
    if (event.kind === "pulmuJob") {
      ++pool.jobs;
      ++pool[event.outcome];
      pool.elapsed += event.elapsed;
      if (event.outcome==="built") {
        pool.expectedCostMs+=event.costMs ?? 0;
        pool.expectedSavingsMs+=event.savedMs ?? 0;
      }
      if (event.outcome !== "built" && event.outcome !== "restored") pool.discardedMs += event.elapsed;
      if (event.promotion) {
        ++pool.promotions;
        pool.promotionMs += event.elapsed;
      }
      if (!event.metrics) return;
    }
    if ((event.kind === "pulmuCompiled" || event.kind === "pulmuCycle" || event.kind === "pulmuJob") && event.metrics) {
      const m = event.metrics;
      const tier = event.kind==="pulmuCycle" ? "cycle" : event.tier ?? "unknown";
      let row = byTier.get(tier);
      if (!row) byTier.set(tier, row=empty());
      for (const totals of [compilation,row]) {
        ++totals.jobs;
        if (event.kind === "pulmuJob") {
          totals.subscribers += event.subscribers ?? 0;
          totals.sourceBytes += event.sourceBytes ?? 0;
        }
        totals.wasmBytes += m.wasmBytes;
        totals.browserMs += m.browserMs;
        totals.queueMs += m.queueMs ?? 0;
        totals.dispatchMs += m.dispatchMs ?? 0;
        totals.peak = Math.max(totals.peak, m.parallel ?? 0);
        for (const name of counts) totals[name] += m[name] ?? 0;
        for (const [pass,ms] of Object.entries(m.timings))
          totals.timings[pass] = (totals.timings[pass] ?? 0) + ms;
      }
      if (m.lookupMs !== undefined) {
        ++cache.lookups;
        cache.lookupMs += m.lookupMs;
      }
    }
    if (event.kind === "pulmuJob") return;
    if (event.kind === "pulmuStats") {
      const thread = event.group + "/" + event.pid + "/" + event.tid;
      threads.set(thread,event);
      if (event.entries || (!event.retired && !event.misses)) details.set(thread,event);
      if (!event.final) return;
    } else if (event.kind === "pulmuCompiled") {
      if (event.profile) {
        pool.expectedCostMs += event.profile.costMs;
        pool.expectedSavingsMs += event.profile.savedMs;
      }
      if (event.tier) ++tiers[event.tier];
      if (event.cache) ++cache[event.cache];
      ++reasons[event.reason];
      if (event.precompiled) ++precompiled;
      if (event.startup) ++startup[event.startup];
      folded += event.foldedLoops;
      unrolled += event.unrolledLoops;
    } else if (event.kind === "pulmuCycle") {
      if (event.cache) ++cache[event.cache];
      if (event.cache === "disk") ++cache.traceHits;
      if (event.forward) ++forwards;
      if (event.inline) ++paths;
      else ++cycles;
      if (event.replay) ++replayed;
    } else {
      ++learned;
      if (event.cached) ++cache.stored;
      if (event.cachedTrace) {
        ++cache.stored;
        ++cache.traceStores;
      }
    }
    console.debug("Pulmu", event);
  };
}
export const tracePulmu = globalThis.location?.hash === "#trace-pulmu" ? collectPulmu(window) : undefined;
