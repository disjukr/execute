// SPDX-License-Identifier: MIT
// All tiers share the same CPU ABI and side exits. Keep the optional
// passes here so the build, worker and differential tests run the same
// pipeline. Required steps (including exit-state liveness) cannot be
// disabled by a benchmark.
const pulmuTiers = {
  tier1:["vectorize", "loops"],
  tier2:["vectorize", "sccp", "placement", "gvn", "memorySSA", "licm", "loops", "readLoops", "repeatScan"],
  aot:["vectorize", "sccp", "placement", "gvn", "memorySSA", "licm", "loops", "readLoops", "repeatScan"],
};

export function pulmuPipeline(tier = "tier1", disable = []) {
  if (!Object.hasOwn(pulmuTiers, tier)) throw Error("Unknown Pulmu tier " + tier);
  for (const name of disable) {
    if (!pulmuTiers[tier].includes(name)) throw Error("No optional " + name + " pass in " + tier);
  }
  return pulmuTiers[tier].filter(name => !disable.includes(name));
}

const defaultPulmuPasses = pulmuPipeline();

// The compiler owns an arena. Copy the emitted module before the next
// prepare() invalidates its slices (and before posting a transferable).
export function compilePulmu(compiler, bytes, offset = 0, {tier = "tier1", disable, measure = false, layout, rva} = {}) {
  const passes = tier === "tier1" && !disable ? defaultPulmuPasses : pulmuPipeline(tier, disable);
  if (!Number.isInteger(offset) || offset < 0 || offset >= bytes.length) return null;
  if (layout && (!passes.includes("placement") || !Number.isInteger(layout.length) ||
      layout.length < 1 || layout.length > bytes.length || !Number.isSafeInteger(layout.delta))) layout = undefined;
  const input = compiler.prepare(bytes.length);
  if (!input) return null;
  new Uint8Array(compiler.memory.buffer, Number(input), bytes.length).set(bytes);
  const timings = measure ? {} : undefined;
  function run(name, arg, second) {
    if (!timings) return compiler[name](arg,second);
    const start = performance.now();
    const result = compiler[name](arg,second);
    timings[name] = performance.now() - start;
    return result;
  }
  if (!run("decode", offset, rva === undefined ? 0 : 4096 - (rva & 4095)) || !run("lift")) return null;
  const nodes = measure && compiler.nodeCount(false);
  if (passes.includes("vectorize") && !run("vectorize")) return null;
  if (passes.includes("sccp") && !run("sccp")) return null;
  if (layout && !run("placement",layout.length,BigInt(layout.delta))) return null;
  if ((passes.includes("gvn") || passes.includes("licm") || passes.includes("memorySSA")) && !run("controlFlow")) return null;
  if (passes.includes("gvn") && !run("gvn")) return null;
  if (passes.includes("memorySSA") && !run("memorySSA")) return null;
  if (!run("liveness") || (passes.includes("licm") && !run("licm"))) return null;
  if (passes.includes("loops") && !run("loops",passes.includes("readLoops"))) return null;
  const result = run("emit", passes.includes("repeatScan"));
  if (!result) return null;
  const wasm = new Uint8Array(compiler.memory.buffer, Number(result), compiler.resultSize()).slice();
  return {
    tier, layout, wasm, span:compiler.codeSize(), prefix:compiler.codePrefix(),
    opportunities:tier === "tier1" ? compiler.opportunities() : 0, entryCharge:compiler.entryCharge(), callEnd:compiler.callEnd(),
    improved:tier === "tier2" && !!(compiler.removedBlocks() || compiler.propagatedConstants() ||
      compiler.reusedValues() || compiler.removedTransfers() || compiler.removedGuards() ||
      compiler.hoisted() || compiler.hoistedProbes() || compiler.vectorScans() || compiler.newFallthroughs()),
    foldedLoops:compiler.foldedLoops(), unrolledLoops:compiler.unrolledLoops(),
    metrics:measure ? {timings, nodes, live:compiler.nodeCount(true), blocks:compiler.blockCount(),
      constants:compiler.propagatedConstants(), branches:compiler.foldedBranches(), pruned:compiler.removedBlocks(),
      loops:compiler.loopCount(), reused:compiler.reusedValues(), transfers:compiler.removedTransfers(), hoisted:compiler.hoisted(),
      guards:compiler.removedGuards(), memoryPhis:compiler.memoryPhis(), subranges:compiler.subranges(),
      hoistedProbes:compiler.hoistedProbes(), fallthroughs:compiler.newFallthroughs(),
      scans:compiler.vectorScans(), wasmBytes:wasm.length} : undefined,
  };
}

export function pulmuLinkedInfo(compiler) {
  const ptr = compiler.linkedInfo();
  if (!ptr) throw Error("Pulmu linked image analysis failed");
  const [instructions, indirectCalls, returns, indirectJumps, exits, count] =
    new Uint32Array(compiler.memory.buffer, Number(ptr), 6);
  const sites = new Int32Array(compiler.memory.buffer, Number(ptr) + 24, 2*count);
  const calls = [];
  for (let i = 0; i < sites.length; i += 2) calls.push([sites[i],sites[i+1]]);
  return {instructions, indirectCalls, returns, indirectJumps, exits, calls};
}

export function compilePulmuTrace(compiler, bytes, end, {continuation = false, packaged = false, forward = false, bound = false, direct = false, resumeAt = 0} = {}) {
  if (resumeAt !== 0 && (!direct || !Number.isInteger(resumeAt) || resumeAt < 1 || resumeAt >= bytes.length)) return null;
  if (direct && (end !== undefined || continuation || packaged || forward || bound)) return null;
  if (bound && packaged) return null;
  if (forward && (end !== undefined || continuation || packaged)) return null;
  if (end !== undefined && (typeof end !== "bigint" || end < 0n || end >= 1n << 47n)) return null;
  const input = compiler.prepare(bytes.length);
  if (!input) return null;
  new Uint8Array(compiler.memory.buffer, Number(input), bytes.length).set(bytes);
  const result = direct ? compiler.compileDirect(resumeAt) :
    bound ? compiler.compileBound(end ?? 0n,end !== undefined,continuation,forward) :
    forward ? compiler.compileForward() :
    end === undefined ? compiler.compileTrace() : compiler.compilePath(end,continuation,packaged);
  if (!result) return null;
  return new Uint8Array(compiler.memory.buffer, Number(result), compiler.resultSize()).slice();
}
