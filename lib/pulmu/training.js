// SPDX-License-Identifier: GPL-2.0-or-later
// Build tools only. Match one named image, entry RVA and exact checked
// source, independently of load addresses and link timestamps.
import { createHash } from "node:crypto";
import { compilePulmu } from "./compile.js";
import { createPulmuPacks } from "./packs.js";

export function pulmuSourceKey(image,rva,bytes) {
  return createHash("sha256").update(JSON.stringify([image,rva])).update(bytes).digest("hex");
}

// Include the whole unwind range, even if the first translation stops at
// an early call or a page boundary. PE timestamps never participate.
export function pulmuFunctionKey(image,pe,{rva,end}) {
  const hash = createHash("sha256").update(JSON.stringify([image,rva]));
  for (let at=rva; at<end;) {
    const bytes = pe.code(at,end);
    if (!bytes) return;
    hash.update(bytes);
    at += bytes.length;
  }
  return hash.digest("hex");
}

function interiorSites(images,rows) {
  const owners = new Map(), groups = new Map();
  for (const {key,functions} of images) {
    if (!functions) continue;
    const table = functions.filter(fn => fn.functionKey);
    if (!table.length) continue;
    owners.set(key,{table,known:new Set(functions.filter(fn => !fn.interior).map(fn => fn.rva))});
  }
  for (const {training,rva,calls,retired,traced} of rows) {
    if (!training?.hot || !Number.isSafeInteger(rva)) continue;
    const image = owners.get(training.key);
    if (!image || image.known.has(rva)) continue;
    const n = Number(calls), instructions = Number(retired)-Number(traced ?? 0);
    if (!Number.isSafeInteger(n) || n < 1 || !Number.isSafeInteger(instructions) || instructions <= 0) continue;
    const {table} = image;
    let lo = 0, hi = table.length;
    while (lo<hi) {
      const mid = (lo+hi) >>> 1;
      if (table[mid].rva < rva) lo = mid+1;
      else hi = mid;
    }
    const owner = table[lo-1];
    if (!owner || owner.end <= rva) continue;
    const id = owner.functionKey, offset = rva-owner.rva;
    if (!groups.has(id)) groups.set(id,new Map());
    const sites = groups.get(id);
    const site = sites.get(offset) ?? {offset,calls:0,retired:0};
    site.calls += n;
    site.retired += instructions;
    sites.set(offset,site);
  }
  const regions = {};
  for (const id of [...groups.keys()].sort())
    regions[id] = [...groups.get(id).values()].sort((a,b) => a.offset-b.offset);
  return regions;
}

// Convert a final snapshot per run into compiler hints. A cancellation
// vote is a lower bound. Count other runs and threads in the denominator
// even when they disagree or never found a majority of their own.
export async function trainPulmu({manifest,images}, fetchAsset, rows) {
  const packs = createPulmuPacks(manifest, fetchAsset);
  const names = new Map(images.map(({key,name}) => [key,name]));
  const candidates = new Map(), preferred = new Set();
  for (const {training,rva,cache,linked,calls} of rows) {
    if (!training || cache !== "pack") continue;
    const {key,length,balance} = training;
    const n = Number(calls), votes = Number(balance);
    if (!Number.isSafeInteger(n) || n <= 0 || !Number.isSafeInteger(votes) || votes < 0 || votes > n ||
        !Number.isSafeInteger(rva) || rva < 0 || !names.has(key)) continue;
    const entry = await packs.find(key,rva);
    if (!entry) throw Error("Missing DLL pack while training");
    const id = pulmuSourceKey(names.get(key),rva,entry.source);
    // One observed use can avoid fetching an entire second file.
    // Counts across a linked CALL are unsuitable for branch placement.
    preferred.add(id);
    if (linked) continue;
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
  const regions = interiorSites(images,rows);
  return {version:1,layouts,...(Object.keys(regions).length && {regions}),
    ...(preferred.size && {preferred:[...preferred].sort()})};
}

export function pulmuRegions({version,regions = {}}) {
  if (version !== 1 || !regions || typeof regions !== "object" || Array.isArray(regions))
    throw Error("Unsupported Pulmu DLL region profile");
  const hints = new Map();
  for (const [id,sites] of Object.entries(regions)) {
    if (!/^[0-9a-f]{64}$/.test(id) || !Array.isArray(sites) || !sites.length ||
        !sites.every(site => site && [site.offset,site.calls,site.retired].every(n => Number.isSafeInteger(n) && n>0)) ||
        new Set(sites.map(site => site.offset)).size !== sites.length)
      throw Error("Invalid Pulmu DLL region");
    hints.set(id,sites.map(({offset,calls,retired}) => ({offset,calls,retired})));
  }
  return hints;
}

export function pulmuTraining(profile) {
  const ids = profile.preferred ?? [];
  if (!Array.isArray(ids) || !ids.every(id => typeof id === "string" && /^[0-9a-f]{64}$/.test(id)))
    throw Error("Invalid Pulmu DLL pack preferences");
  return {layouts:pulmuLayouts(profile),regions:pulmuRegions(profile),preferred:new Set(ids)};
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
