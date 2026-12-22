// This worker never receives process memory, only snapshots of code.
const compiler = fetch("pulmu.wasm").then(async response => {
  if (!response.ok) throw Error("Pulmu HTTP " + response.status);
  return (await WebAssembly.instantiate(await response.arrayBuffer())).instance.exports;
});

onmessage = async ({data}) => {
  const {id, bytes} = data;
  try {
    const instance = await compiler;
    const start = performance.now();
    const product = compilePulmu(instance, bytes);
    if (!product) return postMessage({id});
    const module = await WebAssembly.compile(product.wasm);
    postMessage({id, module, span:product.span, elapsed:performance.now()-start});
  } catch (error) {
    postMessage({id, error:String(error)});
  }
};
