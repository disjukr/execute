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
    "tier1-mode":{type:"string"},"record-pulmu":{type:"boolean"},"record-page":{type:"string",multiple:true},
    tier0:{type:"boolean"},tier1:{type:"boolean"},puzzle:{type:"boolean"},measure:{type:"string"},out:{type:"string"},repeat:{type:"string"}});
  if (options.help) {
    console.log("pnpm dev:helltaker [--game DIR] [--runtime PATH] [--live-cpu] [--tier0 | --tier1 | --tier2 | --no-tier2] [--no-tier3] [--trace-pulmu] [--record-pulmu]\n"+
      "                    [--port NUMBER] [--rebuild] [--first-frame | --measure SECONDS [--puzzle]] [--repeat N] [--out DIR]\n"+
      "Uses your local Windows game in build/graphics/helltaker by default. The guest has no external network.\n"+
      "--live-cpu builds the current MoonBit CPU over a compatible Windows runtime for this launch.\n"+
      "--tier0 selects Pulmu's generated interpreter without JIT promotion, DLL packs or host leaf shortcuts.\n"+
      "--tier1 runs the baseline JIT with DLL packs and Tier 3 disabled.\n"+
      "--tier1-mode sync|module|worker implies --tier1. Choose synchronous compilation,\n"+
      "  asynchronous Wasm compilation, or background x86 translation and Wasm compilation.\n"+
      "--first-frame stops at the first WebGPU bitmap. --measure checks Enter and measures the first dialogue.\n"+
      "--record-pulmu saves private Unity CPU and memory snapshots under --out for offline replay.\n"+
      "--record-page RVA selects the Unity image page of the first instruction. Repeat for multiple pages.\n"+
      "--puzzle advances to the first board and measures it after verifying two moves.\n"+
      "--repeat keeps the same temporary browser profile across launches. --out saves timing data and screenshots.");
  } else {
    const port=windowsTestPort(options.port);
    const meter=options["first-frame"] || options.puzzle || options.measure!==undefined || options.out!==undefined ||
      options.repeat!==undefined ? await import("./helltaker-frames.mjs") : undefined;
    const sample=meter?.measurementOptions(options);
    if (options["record-page"] && !options["record-pulmu"]) throw Error("--record-page requires --record-pulmu");
    if (options["record-pulmu"] && (!options.out || !sample?.durationMs || sample.repeat!==1))
      throw Error("--record-pulmu requires one --measure launch with --out");
    const data=helltakerInputs(options);
    data.manifest.tier2=options.tier2;
    data.manifest.tier3=options.tier3;
    const runtime=realpathSync(windowsTestRuntime(options));
    let assets=options["live-cpu"] ? (await import("./pulmu-live.mjs")).liveCpuAssets(runtime) : undefined;
    if (options.tier0 || options.tier1)
      assets=(await import("./pulmu-live.mjs")).tier1Assets(runtime,data.manifest,assets,options);
    if (options["record-pulmu"]) {
      const {instrumentRecording}=await import("./pulmu-record.mjs");
      options.recording=instrumentRecording(runtime,assets??=new Map(),"helltaker",{entries:options["record-page"]});
    }
    const {server,entry}=appServer(runtime,data,assets);
    if (meter) await meter.measureHelltaker({server,entry},options,sample);
    else server.listen(port,"127.0.0.1",()=>{
      console.log("Helltaker · isolated Windows guest · Direct3D 11");
      console.log(windowsTestUrl(server,entry,options));
      console.log("Reloading discards guest saves. Close with Ctrl+C.");
    });
  }
}
