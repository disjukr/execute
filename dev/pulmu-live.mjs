// SPDX-License-Identifier: MIT
import {lstatSync,readFileSync,realpathSync} from "node:fs";
import {join} from "node:path";
import {buildPulmuCompiler,pulmuCompilerSection,pulmuRunnerSources,
  pulmuWorkerSources,workerStart,workerEnd} from "../pulmu/runtime/js/build.mjs";

function asset(runtime,name) {
  const file=join(runtime,"assets",name);
  if (!lstatSync(file).isFile() || realpathSync(file)!==file) throw Error("Invalid runtime asset "+file);
  return readFileSync(file);
}

// Leave page sharing active without exposing any bundled code. Each
// override is private to this launch, including when serving a live build.
export function tier1Assets(runtime,manifest,overrides,{tier0=false,"tier1-mode":mode}={}) {
  if (manifest.tier2 || manifest.tier3) throw Error("Choose "+(tier0?"--tier0":"--tier1")+" or optimizing tiers.");
  const assets=new Map(overrides);
  const read=name=>(assets.get(name)??asset(runtime,name)).toString();
  function replace(source,from,to) {
    if (source.split(from).length!==2) throw Error("Unknown Pulmu adapter for "+from);
    return source.replace(from,to);
  }
  let server=read("server-worker.js");
  if (!server.includes("const pulmuManifest = ")) throw Error("Missing Pulmu page manifest.");
  if (tier0 || mode==="sync" || mode==="module") {
    server=replace(server,"createPulmuBaselineBroker(compilePage,notifyCpu)",
      "createPulmuBaselineBroker(undefined,notifyCpu)");
  }
  if (mode==="sync" || mode==="module") {
    const proc=read("process-worker.js");
    const worker=mode==="sync" ? replace(proc,"pages, baseline,", "pages,") :
      replace(proc,"baseline.offload=true;","baseline.offload=false;");
    assets.set("process-worker.js",Buffer.from(worker));
  }
  if (tier0) {
    let run=replace(read("run.js"),"longMode: !compat, tier: 1,","longMode: !compat, tier: 0,");
    run=replace(run,"warmup, follow:",'onCompile(){throw Error("Unexpected Pulmu promotion");}, follow:');
    assets.set("run.js",Buffer.from(run));
  }
  assets.set("server-worker.js",Buffer.from(server+
    "\nObject.assign(pulmuManifest,{files:[],images:{},pages:{}});\n"));
  manifest.tier2=manifest.tier3=false;
  return assets;
}

// Serve a fresh compiler and its JS bindings to just this launch. A
// second server may still be booting the original process image.
export function liveCpuAssets(runtime,compile=buildPulmuCompiler,log=console.log) {
  const original=asset(runtime,"process.wasm");
  const sections=WebAssembly.Module.customSections(new WebAssembly.Module(original),"execute.pulmu");
  if (sections.length!==1) throw Error("--live-cpu requires one embedded Pulmu compiler.");
  const previous=Buffer.from(sections[0]);
  const trailer=pulmuCompilerSection(previous);
  if (!original.subarray(-trailer.length).equals(trailer)) throw Error("Unexpected Pulmu compiler section layout.");
  const compiler=compile();
  if (!WebAssembly.validate(compiler)) throw Error("Invalid Pulmu compiler.");
  const changed=!previous.equals(compiler);
  const image=changed ? Buffer.concat([original.subarray(0,-trailer.length),pulmuCompilerSection(compiler)]) : original;
  const assets=new Map([["process.wasm",image]]);
  for (const [name,source] of Object.entries(pulmuRunnerSources(image))) assets.set(name,Buffer.from(source));
  const server=asset(runtime,"server-worker.js");
  const workers=[["server-worker.js",server],["process-worker.js",asset(runtime,"process-worker.js")]];
  if (workers.some(([,src])=>src.includes(workerStart)||src.includes(workerEnd))) {
    const shared=Buffer.from(pulmuWorkerSources());
    for (const [name,src] of workers) {
      const end=src.indexOf(workerEnd);
      if (end<workerStart.length || src.lastIndexOf(workerStart)!==0 ||
          src.lastIndexOf(workerEnd)!==end) throw Error("Invalid Pulmu worker boundary in "+name);
      const n=end+workerEnd.length;
      if (!src.subarray(0,n).equals(shared))
        assets.set(name,Buffer.concat([shared,src.subarray(n)]));
    }
  }
  // A comparison can use another live build as its base. Keep one
  // invalidation regardless of how many overlays were applied. Returning
  // to the same compiler bytes cannot recover an older manifest's packs.
  const disabled=Buffer.from("\ndelete pulmuManifest.pages;\n");
  const source=assets.get("server-worker.js")??server;
  let end=source.length;
  while (end>=disabled.length && source.subarray(end-disabled.length,end).equals(disabled))
    end-=disabled.length;
  if (changed || end!==source.length) {
    // Old DLL code could contain precisely the bug under test. Remove
    // its page routes before the classic worker handles the first launch.
    // The process digest already separates the persistent tier-3 cache.
    if (!server.includes("const pulmuManifest = ")) throw Error("Missing Pulmu page manifest.");
    assets.set("server-worker.js",Buffer.concat([source.subarray(0,end),disabled]));
    log("Live Pulmu CPU · using JIT for DLLs in this session");
  } else log("Live Pulmu CPU · reusing matching DLL packs");
  return assets;
}
