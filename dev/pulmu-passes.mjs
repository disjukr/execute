// SPDX-License-Identifier: MIT
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { Compiler } from "../pulmu/runtime/js/compiler.mjs";
import { pulmuPageKey } from "../pulmu/runtime/memory/page-key.mjs";
import { createPulmuPacks } from "../pulmu/tier4/pack/packs.mjs";

function median(samples) {
  const sorted = samples.toSorted((a,b) => a-b);
  return (sorted[(sorted.length-1)>>1]+sorted[sorted.length>>1])/2;
}
const tiers = {tier1:1,tier2:2,tier3:3,tier4:4};

export function passOrder(tier) {
  if (!Object.hasOwn(tiers,tier)) throw Error("Unknown Pulmu tier " + tier);
  // Tier 2 has exactly one public entry. Keep the page comparison
  // intact and opt into a paired single-entry comparison explicitly.
  return [tier,...Object.keys(tiers).filter(other => other !== tier && other !== "tier2")];
}

// Rotate the first variant and keep exactly the same sources in all totals.
// A missing translation must not count as a reduction in code size or time.
export function comparePasses(sources, tier, rounds, compile) {
  const variants = passOrder(tier);
  const rows = variants.map(variant => ({
    tier:variant, changed:0, wasmBytes:0, live:0, times:Array(rounds).fill(0),
  }));
  const stages = {};
  let entries = 0;
  for (const source of sources) {
    const results = variants.map(() => []);
    // Exclude the first run of each variant to warm up the compiler.
    for (let round = -1; round < rounds; ++round) {
      for (let j = 0; j < variants.length; ++j) {
        const index = (j+entries+round+1)%variants.length;
        const result = compile(source, variants[index]);
        if (round >= 0) results[index].push(result);
      }
    }
    if (results.some(samples => samples.some(sample => !sample))) continue;
    ++entries;
    const original = results[0][0].wasm;
    for (const [i,samples] of results.entries()) {
      const row = rows[i], {wasm,metrics} = samples[0];
      if (Buffer.compare(original,wasm)) ++row.changed;
      row.wasmBytes += wasm.byteLength;
      row.live += metrics.live ?? 0;
      for (const name of ["blocks","instructions","groups","guards","mixedBlocks","integerPaths","forwardedLoads"])
        if (metrics[name] !== undefined) row[name] = (row[name] ?? 0) + metrics[name];
      for (const [round,sample] of samples.entries()) {
        for (const [name,ms] of Object.entries(sample.metrics.timings)) {
          row.times[round] += ms;
          if (!i) (stages[name] ??= Array(rounds).fill(0))[round] += ms;
        }
      }
    }
  }
  if (!entries) throw Error("No packed Pulmu pages compiled in every variant");
  const stageMs = Object.fromEntries(Object.entries(stages).map(([name,times]) => [name,median(times)]));
  return {tier,rounds,entries,excluded:sources.length-entries,stageMs,
    rows:rows.map(({times,...row}) => ({...row,compilerMs:median(times)}))};
}

export async function replayPasses(runtime, {manifest,images}, matches, tier, rounds) {
  const asset = name => readFileSync(join(runtime,"assets",name));
  const packs = createPulmuPacks(manifest, name => new Response(asset(name)));
  const routes = new Map();
  for (const [family,rows] of Object.entries(manifest.pages))
    for (const [key,index] of rows) routes.set(family+"/"+index,key);
  // A shared page may include roots from another image. Replay the
  // union used by the pack builder once if any of its users matched.
  const pages = new Map();
  for (const {name,pages:list} of images) {
    for (const {family,index,entries} of list) {
      const id=family+"/"+index;
      if (!routes.has(id)) continue;
      if (!pages.has(id)) pages.set(id,{family,index,entries:new Set(),selected:false});
      const page=pages.get(id);
      page.selected ||= matches(name);
      for (const offset of entries) page.entries.add(offset);
    }
  }
  const sources = [];
  const base=0x10000000n;
  for (const [id,{family,index,entries,selected}] of pages) {
    if (!selected) continue;
    const key=routes.get(id);
    const [mode,sharing,limit]=key.split("/");
    const longMode=mode==="1", shared=Number(sharing), maximum=BigInt(limit);
    const entry=await packs.find(family,index);
    if (!entry || pulmuPageKey(entry.source,longMode,maximum,shared).key!==key)
      throw Error("Missing or inconsistent Pulmu page "+id);
    const page={bytes:entry.source,longMode,shared,maximum};
    const pcs=[...entries].map(n=>base+BigInt(n));
    if (tier==="tier2") {
      for (const pc of pcs) sources.push({...page,pcs:[pc]});
    } else sources.push({...page,pcs});
  }
  const processModule=new WebAssembly.Module(asset("process.wasm"));
  const sections=WebAssembly.Module.customSections(processModule,"execute.pulmu");
  if (sections.length!==1) throw Error("Expected one embedded Pulmu compiler");
  const compiler=new Compiler(new WebAssembly.Module(sections[0]));
  return comparePasses(sources,tier,rounds,({bytes,longMode,shared,maximum,pcs},variant)=>{
    const measure=compiler.measureNext();
    let wasm;
    if (variant==="tier2") {
      wasm=compiler.compileRegion(bytes,[{base,length:bytes.length}],[],pcs,maximum,
        {tier:2,shared,longMode,atomicEpoch:true});
    } else {
      compiler.load(bytes,base,longMode);
      wasm=compiler.compile(pcs,maximum,{tier:tiers[variant],paged:true,shared,relocate:true,deopt:true});
    }
    const metrics=measure(performance.now());
    return wasm && {wasm,metrics};
  });
}
