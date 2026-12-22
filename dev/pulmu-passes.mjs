// SPDX-License-Identifier: GPL-2.0-or-later
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { compilePulmu, pulmuPipeline } from "../lib/pulmu/compile.js";
import { createPulmuPacks } from "../lib/pulmu/packs.js";

function median(samples) {
  const sorted = samples.toSorted((a,b) => a-b);
  return (sorted[(sorted.length-1)>>1]+sorted[sorted.length>>1])/2;
}

// Rotate the first variant and keep exactly the same sources in all totals.
// A missing translation must not count as a reduction in code size or time.
export function comparePasses(sources, tier, rounds, compile) {
  const variants = [[], ...pulmuPipeline(tier).map(pass => [pass])];
  const rows = variants.map(([disabled = "none"]) => ({
    disabled, changed:0, wasmBytes:0, live:0, times:Array(rounds).fill(0),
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
      row.live += metrics.live;
      for (const [round,sample] of samples.entries()) {
        for (const [name,ms] of Object.entries(sample.metrics.timings)) {
          row.times[round] += ms;
          if (!i) (stages[name] ??= Array(rounds).fill(0))[round] += ms;
        }
      }
    }
  }
  if (!entries) throw Error("No standalone packed Pulmu entries compiled in every variant");
  const stageMs = Object.fromEntries(Object.entries(stages).map(([name,times]) => [name,median(times)]));
  return {tier,rounds,entries,excluded:sources.length-entries,stageMs,
    rows:rows.map(({times,...row}) => ({...row,compilerMs:median(times)}))};
}

export async function replayPasses(runtime, {manifest,images}, matches, tier, rounds) {
  const asset = name => readFileSync(join(runtime,"assets",name));
  const packs = createPulmuPacks(manifest, name => new Response(asset(name)));
  const sources = [];
  for (const {key,name,functions} of images) {
    if (!matches(name)) continue;
    for (const {route,rva,linked,layout,span} of functions) {
      if (route !== "packed" || linked) continue;
      const entry = await packs.find(key,rva);
      if (!entry || entry.linked || entry.source.length !== span)
        throw Error("Missing or inconsistent Pulmu source at "+name+"+0x"+rva.toString(16));
      sources.push({bytes:entry.source,rva,layout:layout && {length:layout.length,delta:0}});
    }
  }
  const {instance} = await WebAssembly.instantiate(asset("pulmu.wasm"));
  return comparePasses(sources,tier,rounds,({bytes,rva,layout},disable) =>
    compilePulmu(instance.exports,bytes,0,{tier,disable,measure:true,rva,layout}));
}
