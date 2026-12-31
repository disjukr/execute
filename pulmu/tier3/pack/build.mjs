// SPDX-License-Identifier: MIT
// Runtime builds consume final DLL bytes produced by Execute. An opt-in
// application build supplies a bounded plan of observed executable pages.
// Loader fixups and modified code continue through the live CPU.
import { readFileSync, writeFileSync } from "node:fs";
import { Compiler, VERSIONED_LOCKS } from "../../runtime/js/compiler.mjs";
import { optimizePulmuPages } from "./postprocess.mjs";
import { pulmuTraining } from "../profile/training.mjs";
import { pulmuGroup, writePulmuPacks } from "./encode.mjs";
import { createPulmuAotVerifier } from "./verify.mjs";
import { analyzePulmuImage, pulmuBlockWeights, pulmuImages } from "../analysis/images.mjs";
import { pulmuPageKey, samePulmuPage } from "../../runtime/memory/page-key.mjs";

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

// A pack's local file indices must be shifted together, including its
// supplemental stream. Page indices are local to a family and stay put.
export function appendPulmuManifest(manifest, part) {
  const delta=manifest.files.length;
  for (const family of Object.keys(part.images)) {
    if (Object.hasOwn(manifest.images,family)) throw Error("Duplicate Pulmu pack: "+family);
    manifest.images[family]=part.images[family].map(([lo,hi,i,start,n])=>[lo,hi,i+delta,start,n]);
  }
  for (const file of part.files) manifest.files.push(file.extra===undefined ? file : {...file,extra:file.extra+delta});
  for (const [family,rows] of Object.entries(part.pages ?? {})) {
    if (Object.hasOwn(manifest.pages,family)) throw Error("Duplicate Pulmu page map: "+family);
    manifest.pages[family]=rows;
  }
  return manifest;
}

export function packagePulmuCpu(assets, {
  module, work, embedded, report, maximum = 262144n, images = pulmuImages(assets,embedded), application,
  passes = "default", cache,
  profile = pulmuTraining(JSON.parse(readFileSync(new URL("../profile/standard.json",import.meta.url)))),
}) {
  const compiler = new Compiler(module);
  const verify = createPulmuAotVerifier(module,maximum);
  const buckets = new Map(), groups = new Map(), analysis = [];
  const totals = {images:0,functions:0,entries:0,covered:0,pages:0,unique:0,blocks:0,verified:0,wasm:0,compressed:0};
  if (application) totals.reused=0;
  // Identical pages occur in several locale variants. Merge *all*
  // their roots and profile votes before generating a single body.
  for (const image of application ?? images) {
    const {pages,...info} = application ? image : analyzePulmuImage(compiler,image,profile);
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
        const family = application ? "application" : pulmuGroup(image.name.replace(/^i386-/,""));
        if (!groups.has(family)) groups.set(family,[]);
        const jobs = groups.get(family);
        job = {bytes,longMode,key,entries:new Map(),family,index:jobs.length,users:[]};
        jobs.push(job);
        bucket.push(job);
      }
      job.preferred ||= preferred;
      if (application) {
        const hints=job.hints ??= new Set();
        for (const offset of weights.keys()) hints.add(offset);
        if (page.samples) {
          const samples=job.samples ??= [];
          for (const row of page.samples) samples.push(row);
        }
      }
      for (const offset of entries)
        job.entries.set(offset, Math.max(job.entries.get(offset) ?? 0,weights.get(offset) ?? 0));
      const record = {base,entries,family:job.family,index:job.index};
      if (page.preferredSource) record.preferredSource = page.preferredSource;
      job.users.push(record);
      info.pages.push(record);
      totals.entries += entries.length;
    }
  }
  const manifest = {files:[],images:{},pages:{}};
  for (const [family,jobs] of groups) {
    const entries = [], products = [];
    const routes = manifest.pages[family] = [];
    for (const {bytes,longMode,key,entries:roots,preferred,index,users,hints,samples} of jobs) {
      const base = 0x10000000n;
      const offsets = [...roots.keys()].sort((a,b) => roots.get(b)-roots.get(a) || a-b);
      const weights=pulmuBlockWeights(samples);
      if (weights) {
        totals.observed=(totals.observed??0)+weights.length;
        totals.conditional??=0;
        for (const word of weights) {
          if (word>>49n) ++totals.conditional;
          // Only the decoded graph can add a successor or an entry.
          hints.add(Number(word&4095n));
        }
      }
      const id=application && cache?.key(bytes,key,offsets,hints,weights);
      const hit=id && cache.read(id);
      let wasm, starts;
      if (hit) {
        ++totals.reused;
        starts=hit.starts;
        wasm=hit.wasm;
      } else {
        compiler.load(bytes,base,longMode);
        wasm=compiler.compile(offsets.map(n=>base+BigInt(n)),maximum,
          {tier:3,shared:VERSIONED_LOCKS,paged:true,relocate:true,deopt:true,hints,weights});
        starts=wasm ? compiler.blocks().map(pc=>Number(pc-base)).sort((a,b)=>a-b) : [];
      }
      for (const record of users) {
        record.missing = record.entries.filter(offset=>!starts.includes(offset));
        totals.covered += record.entries.length-record.missing.length;
      }
      if (!wasm) continue;
      if (!starts.length || starts[0]<0 || starts.at(-1)>=4096) throw Error("Invalid DLL translation map");
      products.push({index,bytes,longMode,wasm,starts,preferred,id,hit:!!hit});
      routes.push([key,index]);
    }
    // The entry map, body digest and verifier must describe the bytes
    // that we actually ship, including the build-only Wasm passes.
    const raw = products.filter(job=>!job.hit).map(job=>job.wasm);
    const compiled = work ? optimizePulmuPages(raw,work,passes) : raw;
    let next=0;
    for (const {index,bytes,longMode,starts,preferred,id,hit,wasm} of products) {
      const body = {wasm:hit ? wasm : withStarts(compiled[next++],starts)};
      totals.verified += verify(body.wasm,bytes,starts,longMode,family+"/"+index);
      if (id && !hit) cache.write(id,body.wasm);
      ++totals.unique;
      totals.blocks += starts.length;
      totals.wasm += body.wasm.length;
      entries.push({source:bytes,body,fn:{rva:index,span:1,preferred}});
    }
    // Bound the build's working set to one DLL family. The general pack
    // writer uses a dense synthetic RVA for each exact page in the index.
    const part = writePulmuPacks(assets,new Map([[family,[{key:family,entries}]]]),totals);
    appendPulmuManifest(manifest,part);
  }
  if (report) writeFileSync(report,JSON.stringify({totals,manifest,images:analysis})+"\n");
  return {libraries:{},manifest,totals,analysis};
}
