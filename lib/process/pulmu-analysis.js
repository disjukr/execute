// SPDX-License-Identifier: MIT
// Build-time inspection of the DLLs produced by this build. PE metadata
// provides seeds, never an assertion that all call targets are known.
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { isI386, pulmuImageKey } from "../browser/pe.js";
import { linkedExports } from "./builtins-pe.js";
import { pulmuExecutableSections, pulmuExecutableWindow } from "./pulmu-page-cache.js";
import { pulmuFunctionKey, pulmuSourceKey } from "../pulmu/training.js";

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
      if (weight) add(rva,"trained",weight);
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
    page.preferred = page.weights.size > 0;
  }
  stats.pages = pages.size;
  return {name,key,longMode,embedded:!!embedded,functions:[...functions.values()].sort((a,b)=>a.rva-b.rva),stats,pages:list};
}
