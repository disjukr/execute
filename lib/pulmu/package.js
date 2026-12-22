// SPDX-License-Identifier: GPL-2.0-or-later
// Only the compressed payloads and small range manifest ship. The oracle,
// DLL metadata, per-function diagnostics and batch modules stay in the build.
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { gzipSync } from "node:zlib";
import { builtinLeafGates } from "../process/builtins-pe.js";
import { ntdllTebFunctions } from "../wine/ntdll/teb-build.js";
import { analyzePulmuLibrary, pulmuLibraries } from "./images.js";
import { pulmuCallPairs } from "./link.js";
import { optimizePulmuBodies } from "./postprocess.js";
import { precompileLibraries } from "./precompile.js";
import { pulmuSourceKey, pulmuTraining, trainPulmuEntry } from "./training.js";
import { createPulmuVerifier, verifyPulmuData } from "./verify.js";

function group(name) {
  if (name === "icu.dll") return "icu";
  if (/^kernelbase/.test(name)) return "kernelbase";
  if (/^(ucrtbase|msvcrt|ntdll|kernel32|advapi32)\./.test(name)) return "runtime";
  if (/^directwrite/.test(name)) return "fonts";
  if (/^(d3d|dcomp|dxgi|ddraw|dwrite|opengl|vulkan)/.test(name)) return "graphics";
  if (/^(user32|gdi|comctl|comdlg|imm32|msctf|uxtheme|shell|shlwapi|dwmapi)/.test(name)) return "desktop";
  if (/^(combase|ole|shcore|propsys|rpcrt4|wintypes|uiautomation)/.test(name)) return "com";
  return "services";
}

function payload(parts) {
  const bytes = Buffer.concat(parts);
  const data = gzipSync(bytes,{level:9});
  const digest = [...createHash("sha256").update(data).digest()];
  return {data,digest,size:bytes.length};
}

// Supplemental files are concatenated gzip members. Index each one in
// the authenticated primary file. A body can always exceed the target
// size and never has to be reassembled across two reads.
function extraChunks(groups) {
  const index = Buffer.alloc(48*groups.length+4), parts = [];
  let offset = 0, size = 0;
  for (const [i,group] of groups.entries()) {
    const bytes = payload(group);
    const row = i*48;
    index.writeUInt32LE(size,row);
    index.writeUInt32LE(offset,row+4);
    index.writeUInt32LE(bytes.data.length,row+8);
    index.writeUInt32LE(bytes.size,row+12);
    index.set(bytes.digest,row+16);
    parts.push(bytes.data);
    size += bytes.size;
    offset += bytes.data.length;
  }
  index.writeUInt32LE(groups.length,index.length-4);
  const data = Buffer.concat(parts);
  const digest = [...createHash("sha256").update(data).digest()];
  return {index,extra:{data,digest,size}};
}

// The first file contains the complete address table and bodies from the
// training workload. Keep a single copy of bodies shared by multiple RVAs
// or locales in either file.
export function encodePulmuPack(images, targetBytes = 128*1024) {
  const count = images.reduce((n, {entries}) => n + entries.length,0);
  const rows = Buffer.alloc(4+24*count);
  rows.writeUInt32LE(0x044d4c50);
  const preferred = new Set();
  for (const {entries} of images)
    for (const {fn,body} of entries) if (fn.preferred) preferred.add(body);
  const header = Buffer.from("PLX\x03");
  const primary = [rows], groups = [[header]], sizes = [rows.length,header.length];
  const positions = new Map(), ranges = [];
  let i = 4, startOffset = 0;
  for (const {key,entries,functions = []} of images) {
    let next = 0, range;
    for (const {fn,source,body,foldedLoops,unrolledLoops} of entries) {
      // Both lists are sorted by RVA. Split only where a known entry
      // falls outside every preceding packed span. This skips service
      // gates without storing a separate range for every alignment gap.
      if (range) {
        while (next < functions.length && functions[next].rva < range.end) ++next;
        if (functions[next]?.rva < fn.rva) range = undefined;
      }
      if (!range) {
        range = {key,start:fn.rva,end:0,first:i,count:0};
        ranges.push(range);
      }
      range.end = Math.max(range.end,fn.rva+fn.span);
      ++range.count;
      let pos = positions.get(body);
      if (pos === undefined) {
        const file = preferred.has(body) ? 0 : 1;
        if (file && sizes[1]-startOffset >= targetBytes) {
          groups.push([header]);
          startOffset = sizes[1];
          sizes[1] += header.length;
        }
        if (sizes[file] >= 0x80000000) throw Error("Pulmu pack offset overflow");
        pos = sizes[file] + file*0x80000000;
        positions.set(body,pos);
        (file ? groups.at(-1) : primary).push(source,body.wasm);
        sizes[file] += source.length + body.wasm.length;
      }
      // A page probe can also protect a split instruction. Record actual
      // call links explicitly in the high bit of the loop count.
      const flags = (foldedLoops | (fn.linked ? 0x80000000 : 0)) >>> 0;
      for (const word of [fn.rva,source.length,pos,body.wasm.length,flags,unrolledLoops]) {
        rows.writeUInt32LE(word,i);
        i += 4;
      }
    }
  }
  const {index,extra} = extraChunks(groups);
  primary.push(index);
  return {...payload(primary),extra,ranges};
}

export function packagePulmu(assets, {work, wine, embedded, oracle, report, profile}) {
  const {layouts,regions,preferred} = profile ?? pulmuTraining(JSON.parse(readFileSync(new URL("./standard.json",import.meta.url))));
  const compiler = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(join(assets,"pulmu.wasm")))).exports;
  const binary = new WebAssembly.Module(readFileSync(oracle));
  const verify = createPulmuVerifier(binary);
  const libraries = precompileLibraries(assets);
  const leaves = builtinLeafGates();
  const accessors = new Set(["GetLastError","SetLastError",...ntdllTebFunctions]);
  const unique = new Map(), probed = new Map(), analysis = [], bundles = new Map();
  const totals = {verified:0, dataSamples:0, optimized:0, before:0, after:0, compressed:0,
    layouts:{verified:0,trained:0,sampled:0,fallthroughs:0},
    calls:{verified:0,complete:0,selected:0,branching:{verified:0,complete:0,selected:0},
      continuations:{verified:0,complete:0,selected:0}}};
  function intern(rva,source,wasm,link = false) {
    // Every body in a wasm-opt batch needs the same import table.
    const table = link || (rva & 4095)+source.length > 4096 ? probed : unique;
    const digest = createHash("sha256").update(source).update(wasm).digest("hex");
    if (!table.has(digest)) table.set(digest,{wasm});
    return table.get(digest);
  }
  function add(name,{key,functions},entries) {
    if (!entries.length) return;
    if (!bundles.has(name)) bundles.set(name,[]);
    bundles.get(name).push({key,functions,entries});
  }
  for (const image of pulmuLibraries(assets,embedded)) {
    const entries = [];
    const result = analyzePulmuLibrary(image,compiler,{wine,regions,visit(fn,product,source,rest,dataPage) {
      const {wasm,foldedLoops,unrolledLoops} = product;
      entries.push({fn,source,rest,dataPage,foldedLoops,unrolledLoops,body:intern(fn.rva,source,wasm)});
    }});
    const {key,name} = result;
    analysis.push(result);
    result.entries = entries.sort((a,b) => a.fn.rva-b.fn.rva);
    for (const entry of entries) {
      const {fn,body} = entry;
      const inline = libraries[key]?.[fn.rva];
      if (inline) {
        if (!Buffer.from(inline.wasm,"base64").equals(body.wasm)) throw Error("Inconsistent inline " + name);
        body.inline = true;
      }
      const layout = trainPulmuEntry(compiler,name,entry,verify,layouts);
      if (layout) {
        const {product,...info} = layout;
        entry.layout = {...info,body:intern(fn.rva,entry.source,product.wasm),
          foldedLoops:product.foldedLoops,unrolledLoops:product.unrolledLoops};
      }
    }
    for (const {caller,callee,wasm,branching,resume} of pulmuCallPairs(compiler,entries)) {
      caller.link = {callee,branching,body:intern(caller.fn.rva,caller.source,wasm,true)};
      if (resume) caller.link.resume = {
        source:resume.source, body:intern(caller.fn.rva,resume.source,resume.wasm,true),
        tail:intern(caller.fn.rva+caller.source.length,resume.extra,resume.tail),
      };
    }
  }

  // Amortize native tool startup without building a monolithic Wasm
  // module. Inline CRT bodies keep the benchmarked Pulmu lowering.
  for (const table of [unique,probed]) {
    const jobs = [...table.values()].filter(body => !body.inline);
    for (let i=0; i<jobs.length; i+=2048) {
      const batch = jobs.slice(i,i+2048);
      const optimized = optimizePulmuBodies(batch.map(body => body.wasm),work,table === probed);
      for (const [j,body] of batch.entries()) {
        totals.before += body.wasm.length;
        if (body.wasm !== optimized[j]) ++totals.optimized;
        body.wasm = optimized[j];
        totals.after += body.wasm.length;
      }
    }
  }

  for (const image of analysis) {
    const {key,name,counts,entries} = image;
    const packaged = [];
    const sizes = new Map(entries.map(entry => [entry,entry.body.wasm.length]));
    for (const entry of entries) {
      const {fn,source,body} = entry;
      const gate = source.length === 12 && source.readUInt16LE() === 0xb848 && source.readUInt16LE(10) === 0xe0ff;
      const reference = entry.layout ? {} : undefined;
      let steps = verify(fn,source,body.wasm,undefined,reference);
      if (entry.layout) {
        const {body:candidate,foldedLoops,unrolledLoops,...layout} = entry.layout;
        const observed = {};
        verify(fn,source,candidate.wasm,undefined,observed);
        ++totals.layouts.verified;
        if (steps > 1 && observed.steps.every((n,i) => n === reference.steps[i]) &&
            (layout.trained || candidate.wasm.length <= body.wasm.length)) {
          entry.body = candidate;
          entry.foldedLoops = foldedLoops;
          entry.unrolledLoops = unrolledLoops;
          fn.layout = {...layout,bytes:candidate.wasm.length-body.wasm.length};
          totals.layouts.fallthroughs += layout.fallthroughs;
          ++totals.layouts[layout.trained ? "trained" : "sampled"];
        }
      }
      if (entry.link) {
        const {callee,branching,body:candidate,resume} = entry.link;
        const observed = {};
        const progress = verify(fn,source,candidate.wasm,callee,observed);
        ++totals.calls.verified;
        if (branching) ++totals.calls.branching.verified;
        // A long path can leave through a nested call before returning.
        // Require an observed return to this caller, independently of
        // the maximum number of instructions retired by any sample.
        if (observed.returned && (branching || observed.returned === fn.instructions+callee.fn.instructions)) {
          ++totals.calls.complete;
          if (branching) ++totals.calls.branching.complete;
          let separate = body.wasm.length + sizes.get(callee);
          let selected = candidate.wasm.length < separate ? candidate : undefined;
          let continued;
          if (resume) {
            const counts = totals.calls.continuations;
            const run = {};
            const extended = verify(fn,resume.source,resume.body.wasm,callee,run);
            ++counts.verified;
            // Compare the same input states. A longer nested path
            // cannot substitute for actual progress past the return.
            const continuedSteps = observed.returns.map((at,i) => at && run.steps[i]-at);
            if (continuedSteps.some(n => n>0) && continuedSteps.every(n => n>=0)) {
              ++counts.complete;
              const limit = (selected?.wasm.length ?? separate) + resume.tail.wasm.length;
              if (resume.body.wasm.length < limit) {
                ++counts.selected;
                separate = limit;
                selected = resume.body;
                continued = {offset:fn.span, steps:Math.max(...continuedSteps)};
                fn.span = resume.source.length;
                entry.source = resume.source;
                steps = extended;
              }
            }
          }
          if (selected) {
            entry.body = selected;
            if (!continued) steps = progress;
            fn.linked = {rva:callee.fn.rva,span:callee.fn.span,separate,branching,returned:observed.returned,continued};
            ++totals.calls.selected;
            if (branching) ++totals.calls.branching.selected;
            counts.linked = (counts.linked ?? 0) + 1;
          }
        }
      }
      if (!steps) {
        steps = verifyPulmuData(binary,entry);
        if (steps) ++totals.dataSamples;
      }
      fn.steps = steps;
      ++totals.verified;
      fn.outputBytes = entry.body.wasm.length;
      // The embedded TEB accessors are tiny and can run on any thread.
      // Keep the optimized bodies in the worker but instantiate them
      // only on a hot request or profile hit, never on every PE load.
      if (image.embedded && fn.names.some(name => accessors.has(name))) {
        if (steps !== fn.instructions || fn.returns !== 1 || fn.linked)
          throw Error("Incomplete Win64 TEB accessor " + name + " at RVA " + fn.rva);
        (libraries[key] ??= {})[fn.rva] = {
          source:[...entry.source], wasm:Buffer.from(entry.body.wasm).toString("base64"), lazy:true,
          foldedLoops:entry.foldedLoops, unrolledLoops:entry.unrolledLoops,
        };
      }
      if (libraries[key]?.[fn.rva]) {
        if (!steps) throw Error("Unverified inline Pulmu entry");
        fn.route = "inline";
      } else if (gate && leaves.has(fn.service)) fn.route = "direct";
      else if (gate || steps === 1) fn.route = "thin";
      else if (!steps) fn.route = "unexercised";
      else {
        fn.route = "packed";
        if (fn.interior || fn.layout?.trained || preferred?.has(pulmuSourceKey(name,fn.rva,entry.source)))
          fn.preferred = true;
        packaged.push(entry);
      }
      counts[fn.route] = (counts[fn.route] ?? 0) + 1;
    }
    delete image.entries;
    const family = group(name);
    if (family === "icu") {
      for (let i=0; i<4; ++i)
        add("icu-"+i,image,packaged.slice(Math.floor(i*packaged.length/4),Math.floor((i+1)*packaged.length/4)));
    } else add(family,image,packaged);
  }

  const manifest = {files:[], images:{}};
  function write(family,{data,digest,size}) {
    const name = "pulmu-"+family+".bin";
    writeFileSync(join(assets,name),data);
    totals.compressed += data.length;
    return manifest.files.push({name,digest,size,compressed:data.length})-1;
  }
  for (const [family,images] of bundles) {
    const pack = encodePulmuPack(images);
    const index = write(family,pack);
    manifest.files[index].extra = write(family+"-extra",pack.extra);
    for (const {key,start,end,first,count} of pack.ranges)
      (manifest.images[key] ??= []).push([start,end,index,first,count]);
  }
  if (report) writeFileSync(report,JSON.stringify({totals,manifest,images:analysis})+"\n");
  return {libraries,manifest,totals};
}
