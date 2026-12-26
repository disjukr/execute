// SPDX-License-Identifier: MIT
// Build-time inspection of the DLLs produced by this build. PE metadata
// provides seeds, never an assertion that all call targets are known.
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { isI386, pulmuImageKey } from "../../../lib/browser/pe.js";
import { linkedExports } from "../../../lib/process/builtins-pe.js";
import { pulmuExecutableSections, pulmuExecutableWindow } from "../../runtime/memory/page-cache.mjs";
import { pulmuFunctionKey, pulmuSourceKey } from "../profile/training.mjs";
import { packTransfer } from "../../runtime/js/paged.mjs";

// Combine only counters for identical block boundaries. A new entry
// can split a block, so different sizes or branch kinds at the same PC
// cannot vote together. Keep ambiguity local to the affected offset.
export function pulmuBlockWeights(samples) {
  if (!samples?.length) return;
  const rows=new Map();
  for (const blocks of samples) {
    if (!Array.isArray(blocks) || blocks.length>128) continue;
    for (const row of blocks) {
      if (!Array.isArray(row) || row.length!==4) continue;
      const [pc,size,visits,taken]=row;
      if (![pc,size,visits,taken].every(Number.isInteger) || pc<0 || pc>=4096 || size<1 || size>255 || visits<1 || visits>0xffffffff ||
          taken< -1 || taken>visits) continue;
      const prev=rows.get(pc);
      if (prev===null) continue;
      if (!prev) rows.set(pc,{pc,size,visits,taken});
      else if (prev.size!==size || (prev.taken<0)!==(taken<0) ||
          !Number.isSafeInteger(prev.visits+visits)) rows.set(pc,null);
      else {
        prev.visits+=visits;
        if (taken>=0) prev.taken+=taken;
      }
    }
  }
  const ranked=[...rows.values()].filter(Boolean).sort((a,b)=>b.visits-a.visits || a.pc-b.pc);
  if (!ranked.length) return;
  return BigUint64Array.from(ranked.slice(0,128),({pc,size,visits,taken})=>
    packTransfer(pc,size,visits,taken<0?0:visits+taken));
}

// Opt-in builds of local applications can have hundreds of thousands of
// unwind records. Start at the observed RVAs instead. Names route votes
// only. The pack contains the supplied file bytes, and the live registry
// still checks the entire executable window after mapping and relocation.
export function profilePulmuImages(images, traces, {pages=64, roots=64, primary=8}={}) {
  if (!Number.isSafeInteger(pages) || pages<1 || pages>65536 ||
      !Number.isSafeInteger(roots) || roots<1 || roots>4096 ||
      !Number.isSafeInteger(primary) || primary<0) throw RangeError("Invalid Pulmu profile limit");
  const byName=new Map(), candidates=[];
  const leaf=name=>name.replaceAll("\\","/").split("/").at(-1).toLowerCase();
  for (const {name,file} of images) {
    const key=leaf(name), sections=pulmuExecutableSections(file);
    if (!key || byName.has(key)) throw Error("Duplicate or empty image name: "+name);
    const longMode=!isI386(file);
    const id=pulmuImageKey(file);
    if (!sections.length || (longMode && !id)) throw Error("Expected an executable x86 PE: "+name);
    const stats={calls:0,retired:0,pages:0,selectedCalls:0,selectedRetired:0,selectedPages:0};
    const image={name:key,longMode,key:id,functions:[],pages:[],stats};
    byName.set(key,{image,file,sections,observations:new Map()});
  }
  for (const trace of traces) {
    if (!Array.isArray(trace?.entries)) throw Error("Expected a Pulmu trace with entries");
    for (const row of trace.entries) {
      if (typeof row?.image!=="string" || row.cache==="host") continue;
      const src=byName.get(leaf(row.image));
      if (!src) continue;
      const {rva}=row, calls=Number(row.calls), retired=Number(row.retired);
      if (!Number.isSafeInteger(rva) || rva<0 || rva>0xffffffff ||
          !Number.isSafeInteger(calls) || calls<0 || !Number.isSafeInteger(retired) || retired<0) continue;
      const base=rva-rva%4096, offset=rva-base;
      if (!src.sections.some(s=>rva>=s.rva && rva-s.rva<Math.min(s.length,s.size))) continue;
      let page=src.observations.get(base);
      if (!page) src.observations.set(base,page={base,sites:new Map(),weight:0});
      if (row.tier==="tier1" && calls && retired && Array.isArray(row.blockCounts) && row.blockCounts.length<=128)
        (page.samples??=[]).push(row.blockCounts);
      let site=page.sites.get(offset);
      if (!site) page.sites.set(offset,site={offset,calls:0,retired:0,weight:0});
      site.calls+=calls;
      site.retired+=retired;
      // Frequent exits cost a state transfer even for tiny functions.
      site.weight+=retired+16*calls;
      page.weight+=retired+16*calls;
      src.image.stats.calls+=calls;
      src.image.stats.retired+=retired;
    }
  }
  for (const src of byName.values()) {
    for (const page of src.observations.values()) if (page.weight>0) {
      ++src.image.stats.pages;
      candidates.push({...page,src});
    }
  }
  candidates.sort((a,b)=>b.weight-a.weight || a.base-b.base);
  let chosen=0;
  for (const {base,sites,samples,src:{image,file,sections}} of candidates) {
    if (chosen>=pages) break;
    const bytes=pulmuExecutableWindow(file,sections,base,4110) ?? pulmuExecutableWindow(file,sections,base,4096);
    if (!bytes) continue;
    // Keep the uncalled sibling starts of a selected hot function as
    // layout hints. They must never evict an actually executed entry.
    const ranked=[...sites.values()].sort((a,b)=>b.weight-a.weight || a.offset-b.offset).slice(0,roots);
    const weights=new Map(ranked.map(site=>[site.offset,site.weight]));
    const entries=[];
    for (const site of ranked) if (site.weight>0) {
      entries.push(site.offset);
      image.stats.selectedCalls+=site.calls;
      image.stats.selectedRetired+=site.retired;
    }
    ++image.stats.selectedPages;
    image.pages.push({base,bytes,longMode:image.longMode,entries,weights,samples,preferred:chosen++<primary});
  }
  return [...byName.values()].map(src=>src.image);
}

export function* pulmuImages(assets, embedded = {}) {
  for (const path of readdirSync(assets, {recursive:true}).sort()) {
    if (!/\.(dll|drv)$/i.test(path) || /fixture/i.test(path)) continue;
    yield {name:path.replaceAll("\\","/"),file:readFileSync(join(assets,path))};
  }
  for (const [name,file] of Object.entries(embedded).sort(([a],[b]) => a < b ? -1 : a > b ? 1 : 0))
    yield {name,file,embedded:true};
}

export function analyzePulmuImage(compiler, {name,file,embedded}, profile = {}) {
  const pe = linkedExports(file), longMode = !isI386(file);
  const sections = pulmuExecutableSections(file);
  const pages = new Map(), queue = [], functions = new Map();
  const key = pulmuImageKey(file) ?? pulmuSourceKey(name,0,file);
  const stats = {exports:0,unwind:0,seeds:0,trained:0,discovered:0,blocks:0,pages:0,edges:0};
  function add(rva, kind, weight = 0) {
    if (rva < 0 || rva >= 0x100000000 || !pe.code(rva)) return;
    const base = rva - (rva & 4095);
    let page = pages.get(base);
    if (!page) {
      const bytes = pulmuExecutableWindow(file,sections,base,4110) ??
        pulmuExecutableWindow(file,sections,base,4096);
      if (!bytes) return;
      page = {base,bytes,longMode,starts:new Set(),entries:new Set(),pending:new Set(),weights:new Map()};
      pages.set(base,page);
    }
    const offset = rva - base;
    if (weight) page.weights.set(offset,weight);
    if (page.entries.has(offset) || page.starts.has(offset)) return;
    page.entries.add(offset);
    if (!page.pending.size) queue.push(page);
    page.pending.add(offset);
    ++stats[kind];
  }
  function seed(rva) {
    const fn = functions.get(rva) ?? {rva};
    functions.set(rva,fn);
    add(rva,"seeds");
    return fn;
  }
  if (pe.entry && pe.code(pe.entry)) seed(pe.entry).initializer = true;
  for (const {rva,names} of pe.codeExports()) {
    ++stats.exports;
    (seed(rva).names ??= []).push(...names);
  }
  for (const {rva,end} of pe.unwind()) {
    ++stats.unwind;
    const fn = seed(rva);
    fn.end = Math.min(end,fn.end ?? end);
  }
  for (const owner of functions.values()) {
    const {rva,end} = owner;
    if (end) {
      owner.functionKey = pulmuFunctionKey(name,pe,owner);
      for (const site of profile.regions?.get(owner.functionKey) ?? []) {
        if (rva + site.offset < end) add(rva+site.offset,"trained",site.retired);
      }
    }
    const bytes = pe.code(rva,end);
    if (bytes && (profile.preferred?.size || profile.layouts?.size)) {
      const id = pulmuSourceKey(name,rva,bytes);
      const weight = profile.layouts?.get(id)?.calls ?? (profile.preferred?.has(id) ? 1 : 0);
      if (weight) {
        owner.preferredSource = id;
        add(rva,"trained",weight);
      }
    }
  }
  // A page can be reached again from a different page. Discover only
  // new roots on each visit. Same-page edges and instruction crossings
  // follow the live CPU's control-flow rules.
  for (const page of queue) {
    const base = BigInt(page.base);
    compiler.load(page.bytes,base,longMode);
    const pc = n => base + BigInt(n);
    const {starts,successors} = compiler.discover([...page.pending].map(pc),[...page.starts].map(pc));
    page.pending.clear();
    for (const start of starts) page.starts.add(Number(start-base));
    for (const target of successors) {
      ++stats.edges;
      if (target <= 0xffffffffn) add(Number(target),"discovered");
    }
  }
  const list = [...pages.values()].sort((a,b) => a.base-b.base);
  for (const page of list) {
    stats.blocks += page.starts.size;
    page.entries = [...page.entries].sort((a,b) => (page.weights.get(b) ?? 0)-(page.weights.get(a) ?? 0) || a-b);
    if (profile.preferred?.size) {
      const id = pulmuSourceKey(name,page.base,page.bytes);
      if (profile.preferred.has(id)) page.preferredSource = id;
    }
    page.preferred = page.weights.size > 0 || !!page.preferredSource;
  }
  stats.pages = pages.size;
  return {name,key,longMode,embedded:!!embedded,functions:[...functions.values()].sort((a,b)=>a.rva-b.rva),stats,pages:list};
}
