// SPDX-License-Identifier: MIT
let optimize;
const cache = createPulmuPageCache();
const windows = [];
onmessage = async ({data}) => {
  if (data.kind === "pulmuInit") {
    optimize = createPulmuOptimizer(data.module);
    if (data.ready) postMessage({kind:"pulmuCompilerReady"});
    return;
  }
  try {
    const ack=resolvePulmuInput(windows,data);
    if (ack.missingInput) return postMessage({id:data.id,...ack});
    const restored = data.disk && await restorePulmuPage(cache, pulmuBuild, data);
    if (restored) return postMessage({id: data.id, ...ack, ...restored});
    const result = optimize(data);
    // Publish immediately. The broker only waits for outstanding
    // cache writes when the last guest process exits.
    if (data.disk && result.wasm) {
      result.cachePending = true;
      const saved = () => postMessage({kind:"pulmuCacheSettled",id:data.id});
      storePulmuPage(cache, pulmuBuild, data, result).then(saved, saved);
    }
    delete result.wasm;
    postMessage({id: data.id, ...ack, ...result});
  } catch (error) {
    // A failed optimization leaves the existing translation usable.
    postMessage({id: data.id, error: String(error)});
  }
};
