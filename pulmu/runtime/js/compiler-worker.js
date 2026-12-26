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
    if (data.disk && result.wasm) void storePulmuPage(cache, pulmuBuild, data, result);
    delete result.wasm;
    postMessage({id: data.id, ...ack, ...result});
  } catch (error) {
    // A failed optimization leaves the existing translation usable.
    postMessage({id: data.id, error: String(error)});
  }
};
