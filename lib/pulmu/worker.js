// This worker never receives process memory, only snapshots of code.
const compiler = Promise.withResolvers();
const profiles = createPulmuProfiles();

onmessage = async ({data}) => {
  if (data.kind === "pulmuInit") {
    try {
      compiler.resolve(data.module && new WebAssembly.Instance(data.module).exports);
    } catch (error) {
      console.warn("Pulmu compiler unavailable", error);
      compiler.resolve(null);
    }
    return;
  }
  const {id, bytes} = data;
  try {
    if (data.kind === "pulmuRead")
      return postMessage({id, ...await profiles.load(data.key)});
    if (data.kind === "pulmuLearn") {
      const hint = profiles.learn(data.key, data.rva, data.cycle, data.update, data.tier, data.returnRva, data.layout, data.forward);
      const record = data.artifact && await packPulmu(pulmuBuild, data.key, data.rva, data.artifact);
      const cached = record && await profiles.save(record);
      return postMessage({id, stored:await hint, cached});
    }
    // Avoid a database round trip on cold JIT publications. Only the
    // entry point, known hot RVAs and advanced jobs probe the disk cache.
    const lookup = data.kind === "pulmuCompile" && data.key && (data.reason === "profile" ||
      data.reason === "startup" || (data.reason === "entry" && data.knownHot !== false) || data.tier === "tier2");
    const before = performance.now();
    if (lookup) {
      const read = profiles.lookup(data.key, data.rva, data.tier ?? "tier1");
      // A first DB open can take longer than compiling a cold entry.
      // Race only speculative entry lookups. Known profiles prefer reuse.
      const record = data.reason === "entry" && data.knownHot === undefined ?
        await Promise.race([read, compiler.promise.then(() => undefined)]) : await read;
      const hit = await restorePulmu(pulmuBuild, data, record);
      if (hit) {
        const {browserMs, ...result} = hit;
        const elapsed = performance.now() - before;
        const metrics = data.measure ? {browserMs, lookupMs:elapsed-browserMs, timings:{}, wasmBytes:record.wasm.length} : undefined;
        return postMessage({id, ...result, elapsed, metrics});
      }
    }
    const lookupMs = lookup ? performance.now() - before : undefined;
    const instance = await compiler.promise;
    if (!instance) return postMessage({id});
    const start = performance.now();
    const product = data.kind === "pulmuTrace" ?
      {wasm:compilePulmuTrace(instance, bytes, data.end,
        {forward:data.forward,continuation:data.end !== undefined && data.members.length === 3})} :
      compilePulmu(instance, bytes, data.offset, {tier:data.tier, measure:data.measure, layout:data.layout});
    if (!product?.wasm) return postMessage({id});
    if (data.reason === "promote" && !product.improved)
      return postMessage({id,unchanged:true,elapsed:performance.now()-start});
    const {wasm, ...metadata} = product;
    const built = performance.now();
    const module = await WebAssembly.compile(wasm);
    const end = performance.now();
    if (data.measure) {
      metadata.metrics ??= {wasmBytes:wasm.length, timings:{trace:built-start}};
      metadata.metrics.browserMs = end-built;
      metadata.metrics.lookupMs = lookupMs;
    }
    if (data.kind === "pulmuCompile" && data.key)
      return postMessage({id, module, ...metadata, elapsed:end-start, wasm, wasmBytes:wasm.length}, [wasm.buffer]);
    postMessage({id, module, ...metadata, elapsed:end-start});
  } catch (error) {
    postMessage({id, error:String(error)});
  }
};
