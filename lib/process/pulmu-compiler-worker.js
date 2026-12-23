// SPDX-License-Identifier: MIT
let optimize;
onmessage = ({data}) => {
  if (data.kind === "pulmuInit") {
    optimize = createPulmuOptimizer(data.module);
    return;
  }
  try {
    const result = optimize(data);
    postMessage({id: data.id, ...result}, result.wasm ? [result.wasm.buffer] : []);
  } catch (error) {
    // A failed optimization leaves the existing translation usable.
    postMessage({id: data.id, error: String(error)});
  }
};
