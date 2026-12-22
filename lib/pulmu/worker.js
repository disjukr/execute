// This worker never receives process memory, only snapshots of code.
const compiler = fetch("pulmu.wasm").then(async response => {
  if (!response.ok) throw Error("Pulmu HTTP " + response.status);
  return (await WebAssembly.instantiate(await response.arrayBuffer())).instance.exports;
}).catch(error => {
  // Fetch errors can happen before the first candidate arrives.
  console.warn("Pulmu compiler unavailable", error);
  return null;
});
const profiles = createPulmuProfiles();

onmessage = async ({data}) => {
  const {id, bytes} = data;
  try {
    if (data.kind === "pulmuRead") {
      const builtins = Object.keys(precompiledLibraries[data.key] ?? {}).map(Number);
      return postMessage({id, builtins, ...await profiles.load(data.key)});
    }
    if (data.kind === "pulmuLearn")
      return postMessage({id, stored:await profiles.learn(data.key, data.rva, data.cycle, data.update)});
    if (data.kind === "pulmuCompile" && data.bundled) {
      const start = performance.now();
      const result = await precompiledPulmu(precompiledLibraries, data);
      if (result) return postMessage({id, ...result, elapsed:performance.now()-start});
    }
    const instance = await compiler;
    if (!instance) return postMessage({id});
    const start = performance.now();
    if (data.kind === "pulmuTrace") {
      const wasm = compilePulmuTrace(instance, bytes);
      if (!wasm) return postMessage({id});
      const module = await WebAssembly.compile(wasm);
      return postMessage({id, module, elapsed:performance.now()-start});
    }
    const product = compilePulmu(instance, bytes, data.offset);
    if (!product) return postMessage({id});
    const module = await WebAssembly.compile(product.wasm);
    const {span, prefix, foldedLoops, unrolledLoops} = product;
    postMessage({id, module, span, prefix, foldedLoops, unrolledLoops, elapsed:performance.now()-start});
  } catch (error) {
    postMessage({id, error:String(error)});
  }
};
