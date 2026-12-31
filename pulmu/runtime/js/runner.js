// SPDX-License-Identifier: MIT
// Inlined alongside PagedCpu in the classic Worker build.
export function createProcessor(module, core, memory, maximum, location, options = {}, traceImages = () => []) {
  const compiler = options.cpuCompiler ?? loadCompiler(module);
  const execution = options.cpuExecution ?? Compiler.execution(compiler);
  function loadCompiler(module) {
    const [bytes] = WebAssembly.Module.customSections(module, "execute.pulmu");
    if (!bytes) throw Error("Pulmu compiler missing from process module");
    return new WebAssembly.Module(bytes);
  }
  const space = { memory, page: core.pulmuPage, epoch: core.pulmuEpoch, codeVersion: core.pulmuEpoch,
    bindCpuLease: options.execution?.bindCpuLease?.bind(options.execution),
    epochAddress: core.pulmuEpochAddress?.() ?? 0n, codeCurrent: core.pulmuCodeCurrent,
    mappingEpoch: core.pulmuMappingEpoch, lowPages: core.pulmuLowPages,
    decodeControl: core.pulmuDecodeControl?.() ?? 0n,
    tagOffset: core.pulmuTagOffset?.() ?? 0 };
  if (options.jit && core.pulmuLeaf) space.lookupBlock = (pc, code, offset) =>
    code[offset] === 0x48 && code[offset+1] === 0xb8 && core.pulmuLeafTarget(pc)
      ? core.pulmuLeaf : undefined;
  const instances = new Map();
  // Small loops can pay back the first few translations quickly. As the
  // working set expands, avoid compiling every short-lived startup path.
  // Count requests so a burst cannot keep using the cold threshold while
  // the first compiler workers are still starting.
  const warmup = compiled => compiled < 8 ? 48 : compiled < 32 ? 192 : compiled < 128 ? 1024 : 4096;
  const trace = options.jit?.traceCpu;
  const traceMode = trace && options.jit.traceMode === "execution" ? "execution" : !!trace;
  const transitions = trace && new Map();
  // Measure the two delays separately. A parked guest can receive a
  // module long before the next validated entry on its original page.
  const baselineStats = trace && options.jit.baseline ? {
    worker:0, module:0, received:0, installed:0, failed:0, cancelled:0, superseded:0,
    compileMs:0, deliveryMs:0, linkDelayMs:0, memory:0, joined:0, sourceBytes:0, referenceBytes:0,
    queueMs:0, advanced:0, deferred:0, priced:0, expectedCostMs:0, expectedSavingsMs:0,
    earlyEntries:0, earlyPages:0,
  } : undefined;
  let charged = 0n, installed = 0, last = 0, installMs = 0, details = 0;
  // A page fault may re-enter the broker during a CPU slice. Keep
  // the decoder alive until it has returned the committed frame.
  let running = false;
  if (options.jit) options.jit.park = () => {
    if (!running) for (const machine of instances.values()) machine.park();
  };
  // An offloaded translation may arrive after a second thread starts.
  // Use the shared ABI from the first request, even when the mapping
  // lease lets this CPU elide synchronization during a particular run.
  const reuse = !!options.jit?.baseline?.offload;
  const process = (frame, budget, compat, soleThread = 0, advanced, epoch) => {
    const privateCpu = !!soleThread && !reuse;
    const key = Number(!!compat) | (privateCpu ? 2 : 0);
    let machine = instances.get(key);
    if (!machine) {
      const state = new BigUint64Array(memory.buffer, Number(frame), LOCK_MASK + 1);
      const lock = state[LOCK], lockMask = state[LOCK_MASK];
      // Only link a finished translation at a committed CPU boundary.
      machine = new PagedCpu(compiler, { space, frame, maximum, lock, lockMask, longMode: !compat, tier: 1,
        versionedLocks: true, soleThread: privateCpu, execution,
        baseline: options.jit?.baseline, baselineStats, sampleClock:trace ? () => performance.now() : undefined,
        adaptiveBaseline: options.jit?.adaptiveBaseline ?? true,
        resumeTier1: options.jit?.resumeTier1 ?? false,
        loopBodies: options.jit?.loopBodies ?? false,
        fpFunctions: options.jit?.fpFunctions ?? false,
        internalCalls: options.jit?.internalCalls ?? false,
        directCalls: options.jit?.directCalls ?? false,
        indirectCalls: options.jit?.indirectCalls === true,
        priceCalls: options.jit?.priceCalls === true,
        shareCallers: options.jit?.shareCallers === true,
        warmup, follow: "observed", deopt: true, pages: options.jit?.pages, trace: traceMode,
        onInstall: trace ? ({ms}) => { ++installed; installMs += ms; } : undefined });
      instances.set(key, machine);
      if (!trace && machine.warmChain) {
        core.pulmuChains?.set(key, machine.warmChain);
        if (reuse) core.pulmuChains?.set(key | 2, machine.warmChain);
      }
    } else machine.bindFrame(frame);
    let retired;
    running = true;
    try {
      retired = compat ? machine.runQuantum(budget, advanced, epoch) : machine.run(budget, advanced, epoch);
    }
    finally { running = false; }
    if (trace) charged += retired;
    const reason = Number(machine.frame[STOP]);
    if (reason >= 1 && reason <= 6) {
      const pc = machine.frame[PC];
      const insn = [];
      for (let i = 0n; i < 15n; ++i) {
        const va = pc + i;
        const page = space.page(va, EXECUTE);
        if (page === -1n) break;
        const byte = new Uint8Array(memory.buffer, Number(page + (va & 4095n)), 1)[0];
        insn.push(byte.toString(16).padStart(2, "0"));
      }
      const label = ["", "outside", "truncated", "too long", "unsupported", "invalid", "unaligned"][reason];
      throw Error("Pulmu " + label + " instruction at " + location(pc) + " [" + insn.join(" ") + "]");
    }
    return retired;
  };
  if (trace) process.report = (final = false) => {
    const now = options.timing.elapsed();
    if (!final && now - last < 250) return;
    last = now;
    const cpuMs = core.cpuMs();
    const entries = (final || now - details >= 2500) ? [] : undefined;
    if (entries) details = now;
    const result = {kind:"pulmuStats",cpuMs,serviceMs:core.serviceMs(),installMs,
      ...(traceMode === "execution" && {traceMode}),
      ...(baselineStats && {baseline:{...baselineStats}}),
      charged,installed,final,calls:0n,retired:0n,entries,
      tier2Retired:0n,precompiledRetired:0n,misses:0n,shortBudget:0n,repairs:0n,builtinCalls:core.builtinLeafCalls()};
    const images = entries && traceImages();
    function describe(pc) {
      const image = images.find(image => pc >= image.base && pc < image.end);
      return image ? image.name+"+"+(pc-image.base).toString(16) : "0x"+pc.toString(16);
    }
    for (const [key, machine] of instances) {
      const counts = machine.counters();
      const timings = machine.timings();
      if (timings) {
        if (!result.timings) result.timings = timings;
        else for (const [i, sample] of timings.entries())
          for (const [key, n] of Object.entries(sample)) result.timings[i][key] += n;
      }
      if (entries) {
        const x87 = machine.x87();
        if (x87) (result.x87 ??= []).push({mode:key, ...x87});
      }
      const traffic = machine.transfers();
      if (traffic) {
        const total = result.transfers ??= {};
        for (const [name,n] of Object.entries(traffic))
          total[name]=name==="maxTrips" ? Math.max(total[name] ?? 0,n) : (total[name] ?? 0)+n;
        if (entries) machine.drainEdges((from,to,tier,retired)=>{
          const source=describe(from), target=describe(to);
          const id=[key,tier,source,target].join("/");
          let edge=transitions.get(id);
          if (!edge) {
            // Keep the most frequent transfers when a trace runs for
            // hours. No page or compiled module is retained here.
            if (transitions.size>=4096) {
              for (const [id,e] of transitions) {
                if (--e.weight===0) transitions.delete(id);
              }
              return;
            }
            transitions.set(id,edge={source,target,tier,samples:0,retired:0,weight:0});
          }
          ++edge.samples;
          ++edge.weight;
          edge.retired+=retired;
        });
      }
      if (entries) for (const row of machine.profile(result.usage ??= {})) {
        const {pc,tier} = row;
        const image = images.find(image => pc >= image.base && pc < image.end);
        entries.push({...row, instance: row.instance * 4 + key,
          ...(row.bodyId!==undefined && {bodyId:row.bodyId * 4 + key}),
          tier: tier === 3 ? "aot" : tier === 2 ? "tier2" : "tier1",
          image:image?.name, rva:image ? Number(pc-image.base) : Number(pc&4095n)});
      }
      for (const key of Object.keys(counts)) result[key] += counts[key];
    }
    if (entries && transitions.size) result.edges=[...transitions.values()]
      .sort((a,b)=>b.samples-a.samples).slice(0,128)
      .map(({source,target,tier,samples,retired})=>({source,target,tier,samples,retired}));
    trace(result);
  };
  return process;
}
