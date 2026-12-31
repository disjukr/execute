// SPDX-License-Identifier: MIT

// A Tier 2 request describes immutable code and the entry whose work
// justified compilation. Internal links are possible destinations, never
// weighted edges, a preferred direction, or additional public entries.
export function validPulmuGraph(job) {
  const {bytes, entries, windows, edges, shared, atomicEpoch, longMode} = job;
  if (job.tier !== "tier2" || shared !== 2 || atomicEpoch !== true ||
      !(bytes instanceof Uint8Array) || !Array.isArray(windows) || windows.length < 1 ||
      windows.length > 8 || windows[0]?.delta !== 0n || !Array.isArray(entries) ||
      !entries.length || entries.length > 128 || new Set(entries).size !== entries.length ||
      !Array.isArray(edges) || edges.length > 512 || edges.length % 2 ||
      job.hints || job.weights || job.advice || job.installed?.length || job.hotPath ||
      job.callLoop || job.passPlan || job.directCalls || job.loopBody || job.fpFunctions ||
      job.pairCount || job.byteFills || job.countPasses || job.disk || job.inlineHeat ||
      job.callPrefix || job.callChain !== undefined || job.callRoots !== undefined ||
      job.indirectCall !== undefined) return false;
  const width = longMode ? 64 : 32, pages = new Map();
  let size = 0;
  for (const window of windows) {
    const {delta, length} = window ?? {};
    if (typeof delta !== "bigint" || BigInt.asIntN(width,delta) !== delta ||
        (delta & 4095n) || pages.has(delta) || !Number.isInteger(length) ||
        length < 1 || length > 4110) return false;
    pages.set(delta, Math.min(4096, length));
    size += length;
  }
  const valid = pc => typeof pc === "bigint" && Number(pc & 4095n) < pages.get(pc & -4096n);
  return size === bytes.length && entries.every(valid) && (entries[0] & -4096n) === 0n &&
    edges.every(valid);
}

// Check the product independently of the worker envelope. A profile
// specialization or a multi-entry fallback cannot claim this slot.
export function pulmuGraphResult(job, result) {
  if (result?.tier !== 2 || !result.deopt || result.starts?.length !== 1 ||
      result.starts[0] !== job.entries[0] || !(result.module instanceof WebAssembly.Module)) return;
  const sections = WebAssembly.Module.customSections(result.module, "pulmu:cfg");
  if (sections.length !== 1 || sections[0].byteLength !== 6) return;
  const data = new DataView(sections[0]);
  const blocks = data.getUint8(3), steps = data.getUint16(4,true);
  if (data.getUint8(0) !== 1 || data.getUint16(1,true) !== Number(job.entries[0]) ||
      !blocks || blocks > 128 || steps < blocks || steps > 1024) return;
  return {blocks,steps};
}
