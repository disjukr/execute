// SPDX-License-Identifier: MIT
import {lstatSync,readFileSync,realpathSync} from "node:fs";
import {join} from "node:path";
import {buildPulmuCompiler,pulmuCompilerSection,pulmuRunnerSources} from "../lib/process/pulmu-build.js";

// Serve a fresh compiler and its JS bindings to just this launch. A
// second server may still be booting the original process image.
export function liveCpuAssets(runtime,compile=buildPulmuCompiler,log=console.log) {
  function read(name) {
    const file=join(runtime,"assets",name);
    if (!lstatSync(file).isFile() || realpathSync(file)!==file) throw Error("Invalid runtime asset "+file);
    return readFileSync(file);
  }
  const original=read("process.wasm");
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
    const server=read("server-worker.js");
    if (!server.includes("const pulmuManifest = ")) throw Error("Missing Pulmu page manifest.");
    assets.set("server-worker.js",Buffer.concat([server,Buffer.from("\ndelete pulmuManifest.pages;\n")]));
    log("Live Pulmu CPU · compiler changed · using JIT for DLLs in this session");
  } else log("Live Pulmu CPU · reusing matching DLL packs");
  return assets;
}
