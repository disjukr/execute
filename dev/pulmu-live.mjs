// SPDX-License-Identifier: MIT
import {lstatSync,readFileSync,realpathSync} from "node:fs";
import {join} from "node:path";
import {buildPulmuCompiler,pulmuCompilerSection,pulmuRunnerSources} from "../lib/process/pulmu-build.js";

function asset(runtime,name) {
  const file=join(runtime,"assets",name);
  if (!lstatSync(file).isFile() || realpathSync(file)!==file) throw Error("Invalid runtime asset "+file);
  return readFileSync(file);
}

// Measure the actual pre-promotion paths, including visit counters.
// Zero disables kwemu's verified leaf calls and selects immediate JIT
// on a Pulmu JIT tier. Only the in-memory source for this launch changes.
export function beforePromotion(source,standalone,{tier0=false}={}) {
  function replaceOnce(target,replacement) {
    if (source.split(target).length!==2) throw Error("Unknown Tier 1 adapter");
    source=source.replace(target,replacement);
  }
  if (standalone) {
    // A standalone interpreter ignores promotion counters and code
    // offers altogether. Keep the JIT-enabled warmup comparison separate.
    if (tier0) replaceOnce("longMode: !compat, tier: 1,","longMode: !compat, tier: 0,");
    replaceOnce("warmup, follow:",
      (tier0?"":"warmup: 0x7fffffff, ")+'onCompile(){throw Error("Unexpected Pulmu promotion");}, follow:');
  } else {
    if (tier0) throw Error("--tier0 requires a Pulmu CPU runtime.");
    replaceOnce("core.setSharedJitThreshold?.(isI386(file) ? 32768 : 131072)",
      "core.setSharedJitThreshold(0x7fffffff)");
    replaceOnce("options.jit.publish({slot,generation,pc,bytes});",'throw Error("Unexpected kwemu promotion");');
  }
  return source;
}

// --no-pulmu disables background compilation, but normal launches still
// have DLL packs. Keep the page registry alive with an empty routing table
// so the standalone CPU can share its baseline modules between threads.
export function tier1Assets(runtime,manifest,overrides,{tier0=false,interpreter=false,"tier1-mode":mode}={}) {
  const flag=tier0?"--tier0":interpreter?"--interpreter":"--tier1";
  if (manifest.pulmu) throw Error("Choose "+flag+" or --pulmu.");
  const assets=new Map(overrides);
  let server=assets.get("server-worker.js")??asset(runtime,"server-worker.js");
  for (const name of ["pulmuManifest","precompiledLibraries"])
    if (!server.includes("const "+name+" = ")) throw Error("Missing runtime table "+name);
  // Only the worker comparison needs a warm translator. A broker with
  // no pool still supports asynchronous compilation of local Wasm bytes.
  if (tier0 || interpreter || mode==="sync" || mode==="module")
    server=Buffer.from(server.toString()
      .replace("createPulmuBaselineBroker(compilePage,notifyCpu)","createPulmuBaselineBroker(undefined,notifyCpu)")
      .replace("createPulmuBaselineBroker(compilePage)","createPulmuBaselineBroker()"));
  if (mode) {
    // Keep every comparison on the same process image and promotion
    // policy. Only the asynchronous compiler client changes.
    if (!server.includes("const standalonePulmu = true;")) throw Error("--tier1-mode requires a Pulmu CPU runtime.");
    const worker=(assets.get("process-worker.js")??asset(runtime,"process-worker.js")).toString();
    const target="const baseline = data.cpuCompiler ?";
    if (worker.split(target).length!==2 || worker.split("baseline.offload=true;").length!==2)
      throw Error("Unknown Pulmu baseline client");
    if (mode==="sync") assets.set("process-worker.js",Buffer.from(worker.replace(target,"const baseline = false ?")));
    if (mode==="module") assets.set("process-worker.js",Buffer.from(worker.replace("baseline.offload=true;","baseline.offload=false;")));
  }
  if (interpreter || tier0) {
    const mode=/^const standalonePulmu = (true|false);$/m.exec(server.toString());
    if (!mode) throw Error("Unknown process CPU");
    const source=assets.get("run.js")??asset(runtime,"run.js");
    assets.set("run.js",Buffer.from(beforePromotion(source.toString(),mode[1]==="true",{tier0})));
  }
  assets.set("server-worker.js",Buffer.concat([server,Buffer.from(
    "\nObject.assign(pulmuManifest,{files:[],images:{},pages:{}});\n"+
    "for (const key of Object.keys(precompiledLibraries)) delete precompiledLibraries[key];\n"
  )]));
  manifest.pulmu=false;
  return assets;
}

// Serve a fresh compiler and its JS bindings to just this launch. A
// second server may still be booting the original process image.
export function liveCpuAssets(runtime,compile=buildPulmuCompiler,log=console.log) {
  const original=asset(runtime,"process.wasm");
  const sections=WebAssembly.Module.customSections(new WebAssembly.Module(original),"execute.pulmu");
  if (sections.length!==1) throw Error("--live-cpu needs a standalone --pulmu-cpu runtime.");
  const previous=Buffer.from(sections[0]);
  const trailer=pulmuCompilerSection(previous);
  if (!original.subarray(-trailer.length).equals(trailer)) throw Error("Unexpected Pulmu compiler section layout.");
  const compiler=compile();
  if (!WebAssembly.validate(compiler)) throw Error("Invalid Pulmu compiler.");
  const changed=!previous.equals(compiler);
  const image=changed ? Buffer.concat([original.subarray(0,-trailer.length),pulmuCompilerSection(compiler)]) : original;
  const assets=new Map([["process.wasm",image]]);
  for (const [name,source] of Object.entries(pulmuRunnerSources(image))) assets.set(name,Buffer.from(source));
  if (changed) {
    // Old DLL code could contain precisely the bug under test. Remove
    // its page routes before the classic worker handles the first launch.
    // The process digest already separates the persistent tier-2 cache.
    const server=asset(runtime,"server-worker.js");
    if (!server.includes("const pulmuManifest = ")) throw Error("Missing Pulmu page manifest.");
    assets.set("server-worker.js",Buffer.concat([server,Buffer.from("\ndelete pulmuManifest.pages;\n")]));
    log("Live Pulmu CPU · compiler changed · using JIT for DLLs in this session");
  } else log("Live Pulmu CPU · reusing matching DLL packs");
  return assets;
}
