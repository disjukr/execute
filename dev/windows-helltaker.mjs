// SPDX-License-Identifier: MIT
import {existsSync,lstatSync,realpathSync} from "node:fs";
import {resolve} from "node:path";
import {appServer,walk} from "./windows-apps.mjs";
import {parseWindowsTestArgs,windowsTestPort,windowsTestRuntime,windowsTestUrl} from "./windows-test-runtime.mjs";

export function helltakerInputs({game=resolve("build/graphics/helltaker")}={}) {
  if (!existsSync(game) || !lstatSync(game).isDirectory())
    throw Error("Pass --game with the folder containing Helltaker.exe. Missing "+game);
  const root=realpathSync(game),cwd="C:\\Game",inputs=[],files=[];
  // Include Unity resources, Mono and the two sets of dialogue. Keep
  // installers, archives, unrelated files and host saves outside the guest.
  function accept(name,dir) {
    if (/(^|\/)\./.test(name)) return false;
    if (/^(Helltaker_Data|MonoBleedingEdge)(\/|$)/i.test(name)) return true;
    if (/^(local|localHM)(\/|$)/i.test(name)) return dir || /\.json$/i.test(name);
    return !dir && /^(Helltaker\.exe|UnityPlayer\.dll|UnityCrashHandler64\.exe)$/i.test(name);
  }
  walk(root,accept,(name,source)=>{
    if (realpathSync(source)!==source || /[\\:]/.test(name)) throw Error("Invalid guest file "+name);
    inputs.push(source);
    files.push({path:cwd+"\\"+name.replaceAll("/","\\"),size:lstatSync(source).size});
  });
  for (const file of ["Helltaker.exe","UnityPlayer.dll","Helltaker_Data\\globalgamemanagers",
      "MonoBleedingEdge\\EmbedRuntime\\mono-2.0-bdwgc.dll","local\\m.json"]) {
    if (!files.some(f=>f.path.toLowerCase()===(cwd+"\\"+file).toLowerCase()))
      throw Error("Missing "+file+" under "+root);
  }
  const shortcut={app:"helltaker",label:"Helltaker",path:cwd+"\\Helltaker.exe",cwd,d3d11Preview:true};
  return {inputs,manifest:{files,fonts:{},shortcuts:[shortcut],isolated:"d3d11"}};
}

if (import.meta.main) {
  const options=parseWindowsTestArgs({game:{type:"string"},"first-frame":{type:"boolean"},"live-cpu":{type:"boolean"},
    "tier1-mode":{type:"string"},
    tier0:{type:"boolean"},tier1:{type:"boolean"},interpreter:{type:"boolean"},puzzle:{type:"boolean"},measure:{type:"string"},out:{type:"string"},repeat:{type:"string"}});
  if (options.help) {
    console.log("pnpm dev:helltaker [--game DIR] [--runtime PATH | --pulmu-cpu] [--live-cpu] [--tier0 | --tier1 | --interpreter | --no-pulmu] [--trace-pulmu]\n"+
      "                    [--port NUMBER] [--rebuild] [--first-frame | --measure SECONDS [--puzzle]] [--repeat N] [--out DIR]\n"+
      "Uses your local Windows game in build/graphics/helltaker by default. The guest has no external network.\n"+
      "--live-cpu builds the current MoonBit CPU over a compatible Windows runtime for this launch.\n"+
      "--tier0 selects Pulmu's standalone interpreter without JIT promotion, DLL packs or host leaf shortcuts.\n"+
      "--tier1 compares the baseline JITs with DLL packs and Tier 2 disabled.\n"+
      "--tier1-mode sync|module|worker implies --tier1 on Pulmu. Choose synchronous compilation,\n"+
      "  asynchronous Wasm compilation, or background x86 translation and Wasm compilation.\n"+
      "--interpreter uses the same setup and keeps the CPU on the pre-JIT path.\n"+
      "--first-frame stops at the first WebGPU bitmap. --measure checks Enter and measures the first dialogue.\n"+
      "--puzzle advances to the first board and measures it after verifying two moves.\n"+
      "--repeat keeps the same temporary browser profile across launches. --out saves timing data and screenshots.");
  } else {
    const port=windowsTestPort(options.port);
    const meter=options["first-frame"] || options.puzzle || options.measure!==undefined || options.out!==undefined ||
      options.repeat!==undefined ? await import("./helltaker-frames.mjs") : undefined;
    const sample=meter?.measurementOptions(options);
    const data=helltakerInputs(options);
    data.manifest.pulmu=options.pulmu;
    const runtime=realpathSync(windowsTestRuntime(options));
    let assets=options["live-cpu"] ? (await import("./pulmu-live.mjs")).liveCpuAssets(runtime) : undefined;
    if (options.tier0 || options.tier1 || options.interpreter)
      assets=(await import("./pulmu-live.mjs")).tier1Assets(runtime,data.manifest,assets,options);
    const {server,entry}=appServer(runtime,data,assets);
    if (meter) await meter.measureHelltaker({server,entry},options,sample);
    else server.listen(port,"127.0.0.1",()=>{
      console.log("Helltaker · isolated Windows guest · Direct3D 11");
      console.log(windowsTestUrl(server,entry,options));
      console.log("Reloading discards guest saves. Close with Ctrl+C.");
    });
  }
}
