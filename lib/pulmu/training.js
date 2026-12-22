// SPDX-License-Identifier: GPL-2.0-or-later
// Build tools only. Match one named image, entry RVA and exact checked
// source, independently of load addresses and link timestamps.
import { createHash } from "node:crypto";
import { compilePulmu } from "./compile.js";
import { createPulmuPacks } from "./packs.js";

export function pulmuSourceKey(image,rva,bytes) {
  return createHash("sha256").update(JSON.stringify([image,rva])).update(bytes).digest("hex");
}

// Convert a final snapshot per run into compiler hints. A cancellation
// vote is a lower bound. Count other runs and threads in the denominator
// even when they disagree or never found a majority of their own.
export async function trainPulmu({manifest,images}, fetchAsset, rows) {
  const packs = createPulmuPacks(manifest, fetchAsset);
  const names = new Map(images.map(({key,name}) => [key,name]));
  const candidates = new Map();
  for (const {training,rva,cache,linked,calls} of rows) {
    if (!training || cache !== "pack" || linked) continue;
    const {key,length,balance} = training;
    const n = Number(calls), votes = Number(balance);
    if (!Number.isSafeInteger(n) || n <= 0 || !Number.isSafeInteger(votes) || votes < 0 || votes > n ||
        !Number.isSafeInteger(rva) || rva < 0 || !names.has(key)) continue;
    const entry = await packs.find(key,rva);
    if (!entry) throw Error("Missing DLL pack while training");
    const id = pulmuSourceKey(names.get(key),rva,entry.source);
    if (!candidates.has(id)) candidates.set(id,{calls:0,votes:new Map()});
    const total = candidates.get(id);
    total.calls += n;
    if (Number.isInteger(length) && length > 0 && length <= entry.source.length)
      total.votes.set(length,(total.votes.get(length) ?? 0)+votes);
  }
  const layouts = {};
  for (const id of [...candidates.keys()].sort()) {
    const {calls,votes} = candidates.get(id);
    for (const [length,count] of votes)
      if (calls > 1 && count > calls/2) layouts[id] = {length,calls,votes:count};
  }
  return {version:1,layouts};
}

export function pulmuLayouts({version,layouts}) {
  if (version !== 1 || !layouts || typeof layouts !== "object" || Array.isArray(layouts))
    throw Error("Unsupported Pulmu DLL training profile");
  const hints = new Map();
  for (const [id,{length,calls,votes}] of Object.entries(layouts)) {
    if (!/^[0-9a-f]{64}$/.test(id) || ![length,calls,votes].every(Number.isSafeInteger) ||
        length < 1 || length > 4096 || calls <= 1 || votes <= calls/2 || votes > calls)
      throw Error("Invalid Pulmu DLL layout vote");
    hints.set(id,length);
  }
  return hints;
}

// Try the trained layout first. Otherwise use repeated observations in
// the ABI checks only to propose size-neutral alternatives. A path length
// can never authorize pruning or replace the original branch condition.
export function trainPulmuEntry(compiler, image, {fn,source,body}, verify, layouts) {
  if (body.inline || fn.blocks < 3) return;
  const trained = layouts.get(pulmuSourceKey(image,fn.rva,source));
  let length = trained;
  if (!length) {
    const sample = {};
    verify(fn,source,body.wasm,undefined,sample);
    length = sample.steps.find(n => n && sample.steps.filter(v => v === n).length > sample.steps.length/2);
  }
  if (!length || length > source.length) return;
  const product = compilePulmu(compiler,source,0,{tier:"aot",rva:fn.rva,layout:{length,delta:0}});
  if (!product || product.span !== source.length || product.prefix || !compiler.newFallthroughs()) return;
  return {product, length, trained:!!trained, fallthroughs:compiler.newFallthroughs()};
}
