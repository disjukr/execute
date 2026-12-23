// SPDX-License-Identifier: MIT
// Only the compressed payloads and small range manifest ship. The oracle,
// DLL metadata, per-function diagnostics and batch modules stay in the build.
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { pulmuGroup, writePulmuPacks } from "./pack-build.js";
export { encodePulmuPack } from "./pack-build.js";
import { builtinLeafGates } from "../process/builtins-pe.js";
import { ntdllTebFunctions } from "../wine/ntdll/teb-build.js";
import { analyzePulmuLibrary, pulmuLibraries } from "./images.js";
import { pulmuCallPairs } from "./link.js";
import { optimizePulmuBodies } from "./postprocess.js";
import { precompileLibraries } from "./precompile.js";
import { pulmuSourceKey, pulmuTraining, trainPulmuEntry } from "./training.js";
import { createPulmuVerifier, verifyPulmuData } from "./verify.js";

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
    const family = pulmuGroup(name);
    if (family === "icu") {
      for (let i=0; i<4; ++i)
        add("icu-"+i,image,packaged.slice(Math.floor(i*packaged.length/4),Math.floor((i+1)*packaged.length/4)));
    } else add(family,image,packaged);
  }

  const manifest = writePulmuPacks(assets,bundles,totals);
  if (report) writeFileSync(report,JSON.stringify({totals,manifest,images:analysis})+"\n");
  return {libraries,manifest,totals};
}
