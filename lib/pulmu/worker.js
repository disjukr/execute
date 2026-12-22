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
    if (data.kind === "pulmuLearn")
      return postMessage({id, stored:await profiles.learn(data.key, data.rva, data.cycle, data.update)});
    const instance = await compiler.promise;
    if (!instance) return postMessage({id});
    const start = performance.now();
    const product = data.kind === "pulmuTrace" ? {wasm:compilePulmuTrace(instance, bytes)} :
      compilePulmu(instance, bytes, data.offset, {tier:data.tier, measure:data.measure});
    if (!product?.wasm) return postMessage({id});
    const {wasm, ...metadata} = product;
    const built = performance.now();
    const module = await WebAssembly.compile(wasm);
    const end = performance.now();
    if (data.measure) {
      metadata.metrics ??= {wasmBytes:wasm.length, timings:{trace:built-start}};
      metadata.metrics.browserMs = end-built;
    }
    postMessage({id, module, ...metadata, elapsed:end-start});
  } catch (error) {
    postMessage({id, error:String(error)});
  }
};
