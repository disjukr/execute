// SPDX-License-Identifier: MIT
// Build tools only. Match one named image, entry RVA and exact checked
// source, independently of load addresses and link timestamps.
import { createHash } from "node:crypto";
import { createPulmuPacks } from "../pack/packs.mjs";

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

// A page key is only a routing hint. Resolve it in this build's pack
// index, at the reported DLL name and RVA. Persist a digest of the full
// source window, never the routing key, the load address or the image name.
function pageObservations({manifest,images}, rows) {
  if (!manifest.pages) return [];
  const routes = new Map();
  for (const [family,pages] of Object.entries(manifest.pages))
    routes.set(family,new Map(pages.map(([key,index])=>[index,key])));
  const leaf = name => name.replaceAll("\\","/").split("/").at(-1).toLowerCase();
  const byKey = new Map();
  for (const image of images) {
    const file = leaf(image.name);
    const name = image.longMode ? file : file.replace(/^i386-/,"");
    for (const page of image.pages ?? []) {
      const key = routes.get(page.family)?.get(page.index);
      if (!key) continue;
      const id = [key,name,page.base].join("/");
      // Do not guess an owner when two directory entries coincide.
      byKey.set(id,byKey.has(id) ? null : {image,page});
    }
  }
  const matched = [];
  for (const {pageKey,image,rva,cache,calls,retired} of rows) {
    if (!pageKey || typeof image !== "string" || cache==="host" ||
        !Number.isSafeInteger(rva) || rva<0 || rva>=2**32 ||
        ![Number(calls),Number(retired)].every(n => Number.isSafeInteger(n) && n>0)) continue;
    const hit = byKey.get([pageKey,leaf(image),rva-rva%4096].join("/"));
    if (hit) matched.push({...hit,rva,calls,retired,training:{key:hit.image.key,hot:true}});
  }
  return matched;
}

// Convert a final snapshot per run into compiler hints. A cancellation
// vote is a lower bound. Count other runs and threads in the denominator
// even when they disagree or never found a majority of their own.
export async function trainPulmu({manifest,images}, fetchAsset, rows) {
  const packs = createPulmuPacks(manifest, fetchAsset);
  const names = new Map(images.map(({key,name}) => [key,name]));
  const candidates = new Map(), preferred = new Set();
  const observations = pageObservations({manifest,images},rows);
  const seen = new Set();
  for (const {image,page} of observations) {
    if (seen.has(page)) continue;
    seen.add(page);
    const entry = await packs.find(page.family,page.index);
    if (!entry) throw Error("Missing DLL page while training");
    preferred.add(pulmuSourceKey(image.name,page.base,entry.source));
  }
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
  const regions = interiorSites(images,[...rows,...observations]);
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
  return {layouts:layoutVotes(profile),regions:pulmuRegions(profile),preferred:new Set(ids)};
}

export function pulmuLayouts(profile) {
  return new Map([...layoutVotes(profile)].map(([id,vote]) => [id,vote.length]));
}

function layoutVotes({version,layouts}) {
  if (version !== 1 || !layouts || typeof layouts !== "object" || Array.isArray(layouts))
    throw Error("Unsupported Pulmu DLL training profile");
  const hints = new Map();
  for (const [id,{length,calls,votes}] of Object.entries(layouts)) {
    if (!/^[0-9a-f]{64}$/.test(id) || ![length,calls,votes].every(Number.isSafeInteger) ||
        length < 1 || length > 4096 || calls <= 1 || votes <= calls/2 || votes > calls)
      throw Error("Invalid Pulmu DLL layout vote");
    hints.set(id,{length,calls,votes});
  }
  return hints;
}
