// SPDX-License-Identifier: MIT
// Ahead-of-time translation only consumes final DLL bytes produced by
// Execute. Normal loader fixups, writable code and third party images
// continue to work through the live CPU.
import { readFileSync, writeFileSync } from "node:fs";
import { Compiler, VERSIONED_LOCKS } from "../../pulmu/runtime/compiler.mjs";
import { optimizePulmuPages } from "../pulmu/postprocess.js";
import { pulmuTraining } from "../pulmu/training.js";
import { pulmuGroup, writePulmuPacks } from "../pulmu/pack-build.js";
import { createPulmuAotVerifier } from "./pulmu-aot-verify.js";
import { analyzePulmuImage, pulmuImages } from "./pulmu-analysis.js";
import { pulmuPageKey, samePulmuPage } from "./pulmu-pages.js";

// The entry map is covered by the same pack digest as its Wasm. It is
// read once on demand instead of embedding all block PCs in the broker.
function withStarts(wasm, starts) {
  const label = Buffer.from("pulmu.starts");
  const body = Buffer.alloc(1+label.length+starts.length*2);
  body[0] = label.length;
  body.set(label,1);
  starts.forEach((offset,i) => body.writeUInt16LE(offset,1+label.length+2*i));
  let n = body.length;
  const header = [0];
  while (n >= 128) {
    header.push((n & 127) | 128);
    n >>>= 7;
  }
  header.push(n);
  return Buffer.concat([wasm,Buffer.from(header),body]);
}

export function packagePulmuCpu(assets, {
  module, work, embedded, report, maximum = 262144n, images = pulmuImages(assets,embedded),
  profile = pulmuTraining(JSON.parse(readFileSync(new URL("../pulmu/standard.json",import.meta.url)))),
}) {
  const compiler = new Compiler(module);
  const verify = createPulmuAotVerifier(module,maximum);
  const buckets = new Map(), groups = new Map(), analysis = [];
  const totals = {images:0,functions:0,entries:0,covered:0,pages:0,unique:0,blocks:0,verified:0,wasm:0,compressed:0};
  // Identical pages occur in several locale variants. Merge *all*
  // their roots and profile votes before generating a single body.
  for (const image of images) {
    const {pages,...info} = analyzePulmuImage(compiler,image,profile);
    ++totals.images;
    totals.functions += info.functions.length;
    totals.pages += pages.length;
    info.pages = [];
    analysis.push(info);
    for (const page of pages) {
      const {base,bytes,longMode,entries,preferred,weights} = page;
      const {key} = pulmuPageKey(bytes,longMode,maximum,VERSIONED_LOCKS);
      if (!buckets.has(key)) buckets.set(key,[]);
      const bucket = buckets.get(key);
      let job = bucket.find(job => samePulmuPage(job.bytes,bytes));
      if (!job) {
        const family = pulmuGroup(image.name.replace(/^i386-/,""));
        if (!groups.has(family)) groups.set(family,[]);
        const jobs = groups.get(family);
        job = {bytes,longMode,key,entries:new Map(),family,index:jobs.length,users:[]};
        jobs.push(job);
        bucket.push(job);
      }
      job.preferred ||= preferred;
      for (const offset of entries)
        job.entries.set(offset, Math.max(job.entries.get(offset) ?? 0,weights.get(offset) ?? 0));
      const record = {base,entries,family:job.family,index:job.index};
      job.users.push(record);
      info.pages.push(record);
      totals.entries += entries.length;
    }
  }
  const manifest = {files:[],images:{},pages:{}};
  for (const [family,jobs] of groups) {
    const entries = [], products = [];
    const routes = manifest.pages[family] = [];
    for (const {bytes,longMode,key,entries:roots,preferred,index,users} of jobs) {
      const base = 0x10000000n;
      const offsets = [...roots.keys()].sort((a,b) => roots.get(b)-roots.get(a) || a-b);
      compiler.load(bytes,base,longMode);
      const wasm = compiler.compile(offsets.map(n=>base+BigInt(n)),maximum,
        {tier:3,shared:VERSIONED_LOCKS,paged:true,relocate:true,deopt:true});
      const starts = compiler.blocks().map(pc => Number(pc-base)).sort((a,b) => a-b);
      for (const record of users) {
        record.missing = record.entries.filter(offset=>!starts.includes(offset));
        totals.covered += record.entries.length-record.missing.length;
      }
      if (!wasm) continue;
      if (!starts.length || starts[0]<0 || starts.at(-1)>=4096) throw Error("Invalid DLL translation map");
      products.push({index,bytes,longMode,wasm,starts,preferred});
      routes.push([key,index]);
    }
    // The entry map, body digest and verifier must describe the bytes
    // that we actually ship, including the build-only Wasm passes.
    const raw = products.map(job=>job.wasm);
    const compiled = work ? optimizePulmuPages(raw,work) : raw;
    for (const [i,{index,bytes,longMode,starts,preferred}] of products.entries()) {
      const body = {wasm:withStarts(compiled[i],starts)};
      totals.verified += verify(body.wasm,bytes,starts,longMode,family+"/"+index);
      ++totals.unique;
      totals.blocks += starts.length;
      totals.wasm += body.wasm.length;
      entries.push({source:bytes,body,fn:{rva:index,span:1,preferred}});
    }
    // Bound the build's working set to one DLL family. The general pack
    // writer uses a dense synthetic RVA for each exact page in the index.
    const part = writePulmuPacks(assets,new Map([[family,[{key:family,entries}]]]),totals);
    const delta = manifest.files.length;
    for (const file of part.files) {
      if (file.extra !== undefined) file.extra += delta;
      manifest.files.push(file);
    }
    manifest.images[family] = (part.images[family] ?? []).map(([lo,hi,i,start,n])=>[lo,hi,i+delta,start,n]);
  }
  if (report) writeFileSync(report,JSON.stringify({totals,manifest,images:analysis})+"\n");
  return {libraries:{},manifest,totals};
}
