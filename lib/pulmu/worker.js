// SPDX-License-Identifier: MIT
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
  let start;
  try {
    if (data.kind === "pulmuRead")
      return postMessage({id, ...await profiles.load(data.key)});
    if (data.kind === "pulmuLearn") {
      const hint = profiles.learn(data.key, data.rva, data.cycle, data.update, data.tier, data.returnRva, data.layout, data.forward);
      async function save(artifact) {
        const record = artifact && await packPulmu(pulmuBuild, data.key, data.rva, artifact);
        return record && profiles.save(record);
      }
      const [stored,cached,cachedTrace] = await Promise.all([hint,save(data.artifact),save(data.traceArtifact)]);
      return postMessage({id, stored, cached, cachedTrace});
    }
    // Avoid a database round trip on cold JIT publications. Only the
    // entry point, known hot RVAs and advanced jobs probe the disk cache.
    const portable = data.kind === "pulmuTrace" && data.tier === "trace";
    const lookup = data.key && (portable ? data.replay || data.retarget : data.kind === "pulmuCompile" && (data.reason === "profile" ||
      data.reason === "startup" || (data.reason === "entry" && data.knownHot !== false) || data.tier === "tier2"));
    const before = performance.now();
    if (lookup) {
      const read = profiles.lookup(data.key, data.rva, pulmuRecordTier(data));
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
    start = performance.now();
    const product = data.kind === "pulmuTrace" ?
      {wasm:compilePulmuTrace(instance, bytes, data.end,
        {forward:data.forward,bound:!!data.images?.length,continuation:data.end !== undefined && data.members.length === 3})} :
      compilePulmu(instance, bytes, data.offset, {tier:data.tier, measure:data.measure, layout:data.layout, rva:data.rva});
    if (!product?.wasm)
      return postMessage(data.measure ? {id, unsupported:true, elapsed:performance.now()-start} : {id});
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
    if (portable)
      Object.assign(metadata,{tier:"trace",span:bytes.length,prefix:0,foldedLoops:0,unrolledLoops:0});
    if ((data.kind === "pulmuCompile" || portable) && data.key)
      return postMessage({id, module, ...metadata, elapsed:end-start, wasm, wasmBytes:wasm.length}, [wasm.buffer]);
    postMessage({id, module, ...metadata, elapsed:end-start});
  } catch (error) {
    postMessage({id, error:String(error), ...(data.measure && start !== undefined && {elapsed:performance.now()-start})});
  }
};
