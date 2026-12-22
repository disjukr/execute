// SPDX-License-Identifier: GPL-2.0-or-later
// Build-only inspection of Execute's own final linked PE32+ images.
import { readFileSync, readdirSync } from "node:fs";
import { basename, join } from "node:path";
import { pulmuImageKey } from "../browser/pe.js";
import { linkedExports, services } from "../process/builtins-pe.js";
import { wineSpec } from "../wine/spec.js";
import { compilePulmu, pulmuLinkedInfo } from "./compile.js";
import { pulmuFunctionKey } from "./training.js";

export function pulmuLibraries(assets, embedded) {
  const images = readdirSync(assets, {recursive:true})
    .filter(path => /\.(dll|drv)$/i.test(path) && !/^(i386-)|fixture/i.test(path))
    .map(path => ({name:path.replaceAll("\\","/"), path:join(assets,path), embedded:false}));
  for (const [name, file] of Object.entries(embedded))
    images.push({name, file, embedded:true});
  return images.sort((a,b) => a.name < b.name ? -1 : a.name > b.name ? 1 : 0);
}

export function analyzePulmuLibrary(image, compiler, {wine, visit, regions, measure = false} = {}) {
  const {name, embedded} = image;
  const file = image.file ?? readFileSync(image.path);
  const key = pulmuImageKey(file);
  if (!key) throw Error("Expected a linked AMD64 image for " + name);
  const pe = linkedExports(file);
  const stem = basename(name).replace(/\.(?:dll|drv)$/i, "").replace(/^kernelbase-\d+$/, "kernelbase");
  const spec = wine ? wineSpec(join(wine,"dlls"), stem, false) : new Map();
  const entries = new Map();
  function entry(rva) {
    if (entries.has(rva)) return entries.get(rva);
    if (!pe.code(rva)) return;
    const fn = {rva, names:[], ordinals:[], abi:[], calls:[]};
    entries.set(rva, fn);
    return fn;
  }
  const counts = {exports:0, forwarders:0, data:0, code:0, unwind:0, discovered:0,
    candidates:0, translated:0, instructions:0, bytes:0, wasm:0};
  for (const row of pe.exports()) {
    ++counts.exports;
    if (row.forward) { ++counts.forwarders; continue; }
    const fn = entry(row.rva);
    if (!fn) { ++counts.data; continue; }
    ++counts.code;
    fn.ordinals.push(row.ordinal);
    for (const symbol of row.names.length ? row.names : ["#"+row.ordinal]) {
      fn.names.push(symbol);
      const signature = spec.get(symbol);
      if (signature) {
        const {type, parameters, target, location} = signature;
        fn.abi.push({name:symbol, type, parameters, target, location});
      }
      if (embedded) {
        const gate = services[stem]?.[symbol];
        if (gate && !gate.includes(".")) fn.service = gate;
      }
    }
  }
  if (pe.entry) {
    const init = entry(pe.entry);
    if (init) init.initializer = true;
  }
  for (const {rva, end} of pe.unwind()) {
    ++counts.unwind;
    const fn = entry(rva);
    fn.end = Math.min(fn.end ?? end, end);
  }
  for (const owner of entries.values()) {
    if (!owner.end || owner.interior) continue;
    owner.functionKey = pulmuFunctionKey(name,pe,owner);
    for (const site of regions?.get(owner.functionKey) ?? []) {
      const rva = owner.rva + site.offset;
      if (rva >= owner.end || entries.has(rva)) continue;
      const fn = entry(rva);
      if (!fn) continue;
      fn.end = owner.end;
      fn.interior = {owner:owner.rva,...site};
    }
  }
  // Map iterators visit appended entries. Keep following actual decoded
  // direct calls to private leaves until there are no new destinations.
  for (const fn of entries.values()) {
    const bytes = pe.code(fn.rva, fn.end);
    ++counts.candidates;
    const product = compilePulmu(compiler, bytes, 0, {tier:"aot", measure, rva:fn.rva});
    if (!product) {
      fn.route = "unsupported";
      continue;
    }
    const {calls, ...info} = pulmuLinkedInfo(compiler);
    Object.assign(fn, info, {span:product.span, blocks:compiler.blockCount(), wasmBytes:product.wasm.length});
    for (const [at,destination] of calls) {
      const rva = fn.rva + destination;
      fn.calls.push([fn.rva+at,rva]);
      if (!entries.has(rva) && entry(rva)) ++counts.discovered;
    }
    ++counts.translated;
    counts.instructions += fn.instructions;
    counts.bytes += product.span;
    counts.wasm += product.wasm.length;
    fn.route = "translated";
    visit?.(fn, product, bytes.subarray(0,product.span), fn.end ? bytes.subarray(product.span) : undefined, pe.dataPage);
  }
  return {name, key, embedded, counts, functions:[...entries.values()].sort((a,b)=>a.rva-b.rva)};
}
