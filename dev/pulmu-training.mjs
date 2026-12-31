// SPDX-License-Identifier: MIT
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { createPulmuPacks } from "../pulmu/tier3/pack/packs.mjs";
import { pulmuSourceKey, pulmuTraining, trainPulmu } from "../pulmu/tier3/profile/training.mjs";

function ordered(layouts, regions, preferred) {
  const sort = map => Object.fromEntries([...map].sort(([a],[b]) => a<b ? -1 : a>b ? 1 : 0));
  for (const [id,sites] of regions)
    regions.set(id,[...sites.values()].sort((a,b) => a.offset-b.offset));
  return {version:1,layouts:sort(layouts),...(regions.size && {regions:sort(regions)}),
    ...(preferred.size && {preferred:[...preferred].sort()})};
}

// A successful build can reject a layout, stop before an interior
// entry or find new bytes at the same address. Retain only hints that
// were actually selected for this image. Never copy a DLL name or PC.
export async function acceptedPulmuTraining({images,manifest}, fetchAsset, candidate) {
  const hints = pulmuTraining(candidate);
  const packs = createPulmuPacks(manifest,fetchAsset);
  const layouts = new Map(), regions = new Map(), preferred = new Set();
  for (const {name,key,functions,pages=[]} of images) {
    const covered = new Set();
    for (const {base,family,index,entries,missing,preferredSource} of pages) {
      if (!missing || entries.length===missing.length) continue;
      for (const offset of entries) if (!missing.includes(offset)) covered.add(base+offset);
      if (!hints.preferred.has(preferredSource)) continue;
      const entry = await packs.find(family,index);
      if (!entry) throw Error("Missing preferred DLL page");
      if (pulmuSourceKey(name,base,entry.source)===preferredSource) preferred.add(preferredSource);
    }
    const owners = new Map(functions.filter(f => f.functionKey).map(f => [f.rva,f.functionKey]));
    for (const fn of functions) {
      if (fn.preferredSource && covered.has(fn.rva)) {
        if (hints.preferred.has(fn.preferredSource)) preferred.add(fn.preferredSource);
        const vote = hints.layouts.get(fn.preferredSource);
        if (vote) layouts.set(fn.preferredSource,vote);
      }
      for (const site of hints.regions.get(fn.functionKey) ?? []) {
        if (fn.rva+site.offset >= fn.end || !covered.has(fn.rva+site.offset)) continue;
        if (!regions.has(fn.functionKey)) regions.set(fn.functionKey,new Map());
        regions.get(fn.functionKey).set(site.offset,site);
      }
      if (fn.route !== "packed" || !fn.preferred) continue;
      const entry = await packs.find(key,fn.rva);
      if (!entry) throw Error("Missing preferred DLL pack entry");
      const id = pulmuSourceKey(name,fn.rva,entry.source);
      if (hints.preferred.has(id)) preferred.add(id);
      if (fn.layout?.trained && fn.layout.length === hints.layouts.get(id)?.length) {
        const {length,calls,votes} = candidate.layouts[id];
        layouts.set(id,{length,calls,votes});
      }
      if (fn.interior) {
        const owner = owners.get(fn.interior.owner);
        const site = hints.regions.get(owner)?.find(s => s.offset === fn.rva-fn.interior.owner);
        if (!site) continue;
        if (!regions.has(owner)) regions.set(owner,new Map());
        regions.get(owner).set(site.offset,site);
      }
    }
  }
  return ordered(layouts,regions,preferred);
}

// A base profile is a fallback for sites absent from this training
// run. Old votes may overlap the new captures and cannot be added.
export function mergePulmuTraining(base, fresh) {
  const preferred = new Set([...(base.preferred ?? []),...(fresh.preferred ?? [])]);
  const layouts = new Map(Object.entries(base.layouts)), regions = new Map();
  for (const id of fresh.preferred ?? []) layouts.delete(id);
  for (const [id,vote] of Object.entries(fresh.layouts)) layouts.set(id,vote);
  for (const profile of [base,fresh]) {
    for (const [id,sites] of Object.entries(profile.regions ?? {})) {
      if (!regions.has(id)) regions.set(id,new Map());
      for (const site of sites) regions.get(id).set(site.offset,site);
    }
  }
  return ordered(layouts,regions,preferred);
}

export async function writePulmuTraining(runtime, path, rows) {
  const report = JSON.parse(readFileSync(join(runtime,"tests/pulmu-libraries.json")));
  const result = await trainPulmu(report, name => new Response(readFileSync(join(runtime,"assets",name))), rows);
  savePulmuTraining(path,result,rows.filter(r => r.training || r.pageKey).length);
}

export function savePulmuTraining(path, result, entries) {
  pulmuTraining(result);
  writeFileSync(path, JSON.stringify(result,null,2)+"\n");
  const regions = Object.values(result.regions ?? {}).reduce((n,sites) => n+sites.length,0);
  console.log("AOT training",entries,"entries,",Object.keys(result.layouts).length,
    "layout hints,",regions,"interior entries,",result.preferred?.length ?? 0,"pack preferences");
}
