// SPDX-License-Identifier: MIT
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {parseArgs} from "node:util";
import {createHash} from "node:crypto";
import {join} from "node:path";
import {sampleV8} from "./sample-pulmu-v8.mjs";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {recordedLoop} from "../pulmu/bench/call-loop.mjs";
import {benchCycles} from "../pulmu/bench/cycle.mjs";
import {pulmuCyclePasses} from "../pulmu/tier2/specialize/function-options.mjs";
import {calculation} from "../pulmu/bench/calculation.mjs";
import {boundaries} from "../pulmu/bench/boundaries.mjs";
import {physicalWidths} from "../pulmu/bench/widths.mjs";
import {decompose} from "../pulmu/bench/costs.mjs";
import {probeSlots} from "../pulmu/bench/slots.mjs";
import {countCycleMappings} from "../pulmu/bench/mapping-probes.mjs";
import {prepareCalls,callGaps} from "../pulmu/bench/direct-calls.mjs";

const {values,positionals}=parseArgs({allowPositionals:true,options:{
  ...Object.fromEntries(["runtime","compare-runtime","loop-baseline","loop-pass","loop-profile","call-loop","page-loop","page-call","leaf-site","caller-entry","callee-entry","nested-entry","lengths","fixed-lengths","limit","memory","rounds",
    "repeats","warmup","out","save-wasm","calculation","native","profile-v8","v8-ms"].map(key=>[key,{type:"string"}])),costs:{type:"boolean"},
  widths:{type:"boolean"},boundaries:{type:"boolean"},"auto-passes":{type:"boolean"},"auto-baseline":{type:"boolean"},"count-auto":{type:"boolean"},"byte-fills":{type:"boolean"},"array-walks":{type:"boolean"},"loop-bodies":{type:"boolean"},"shared-loop":{type:"boolean"},"loop-window":{type:"boolean"},"count-loops":{type:"boolean"},"frame-cells":{type:"boolean"},
  "call-groups":{type:"boolean"},"defer-tags":{type:"boolean"},"check-cuts":{type:"boolean"},"float-arms":{type:"boolean"},
  "function-baseline":{type:"boolean"},"float-functions":{type:"boolean"},"count-functions":{type:"boolean"},"inline-functions":{type:"boolean"},
  "local-functions":{type:"boolean"},"retry-functions":{type:"boolean"},"spine-functions":{type:"boolean"},
  "cycle-pass":{type:"string"},"cycle-baseline":{type:"string"},
  "inline-baseline":{type:"boolean"},"local-baseline":{type:"boolean"},slots:{type:"boolean"},"count-mappings":{type:"boolean"},help:{type:"boolean"},
}});
if (values.help) {
  console.log("node dev/bench-pulmu-cycle.mjs --runtime DIR [--compare-runtime DIR] [--auto-passes [--auto-baseline | --function-baseline] [--count-auto] | --byte-fills | --array-walks | --loop-bodies | --count-loops] [--shared-loop | --loop-window] [--loop-pass fields|carry|slp|slp-carry] [--loop-baseline private|shared|window|fields|carry|slp|slp-carry] [--float-arms | --float-functions | --inline-functions | --local-functions | --retry-functions | --spine-functions | --cycle-pass "+pulmuCyclePasses.join("|")+"] [--inline-baseline | --local-baseline | --cycle-baseline MODE] [--count-functions] [--frame-cells] [--defer-tags] [--check-cuts] --lengths N[,N...] [--fixed-lengths N[,N...]] "+
    "[--loop-profile FILE --call-loop HEAD,SITE | --caller-entry BLOCK,CALLEE,RETURN | --callee-entry CALLEE,RETURN | --nested-entry HEAD,INNER,RETURN,LATCH|LATCH,HEAD,INNER,RETURN | --page-loop HEAD [--loop-profile FILE] | --page-call HEAD,RET[,RET...] [--loop-profile FILE --leaf-site PC]] [--calculation plane|triangle|vector|sweep|bounds|scan|stereo|fill] [--native EXE] [--costs | --boundaries | --widths | --call-groups] [--limit TRIPS] [--memory exclusive|shared|checked] "+
    "[--rounds N] [--warmup N] [--repeats N] [--out FILE] [--slots] [--count-mappings] [--save-wasm NEW_DIR] RECORDING\n"+
    "Use --cycle-baseline retry with a weighted caller or match --cycle-pass when comparing two runtimes.\n"+
    "With neither loop option, train the path on one Tier 1 pass. Times are ns per complete cycle or leaf call.\n"+
    "For x87 cells, --float-arms fixes the same leaf in both runs. Add --defer-tags to --frame-cells to compare tag handling.\n"+
    "Keep recordings and generated modules private.");
} else {
  if (!values.runtime || positionals.length!==1) throw Error("Supply a runtime and one recording");
  const read=file=>JSON.parse(readFileSync(file,"utf8"));
  const {module,sha256}=recordingCompiler(values.runtime);
  let groups,pageProfile,leafProfile,leafSite;
  if (values["leaf-site"]!==undefined) {
    if (!values["loop-profile"] || !values["page-call"] || values["call-loop"])
      throw Error("Use --leaf-site with --page-call and --loop-profile");
    leafProfile=read(values["loop-profile"]);
    leafSite=BigInt(values["leaf-site"]);
  } else if (values["loop-profile"] && values["page-loop"] && !values["call-loop"]) {
    pageProfile=read(values["loop-profile"]);
  } else if (values["loop-profile"] || values["call-loop"]) {
    const pcs=values["call-loop"]?.split(",");
    if (pcs?.length!==2 || !values["loop-profile"]) throw Error("Expected --loop-profile and --call-loop HEAD,SITE");
    groups=recordedLoop(read(values["loop-profile"]),...pcs.map(BigInt));
  }
  const candidate=values["compare-runtime"] ? recordingCompiler(values["compare-runtime"]) :
    values["float-functions"] || values["inline-functions"] || values["local-functions"] || values["retry-functions"] || values["spine-functions"] || values["cycle-pass"] || values["count-functions"] || values["loop-pass"] || values["loop-window"] || values["shared-loop"] || values["count-loops"] || values["loop-bodies"] || values["auto-passes"] || values["byte-fills"] || values["array-walks"] || values["frame-cells"] || values["float-arms"] || values["defer-tags"] ? {module,sha256} : undefined;
  const options={groups,pageProfile,leafProfile,leafSite,compare:candidate?.module,lengths:values.lengths?.split(",").map(Number),mode:values.memory};
  if (values["fixed-lengths"]!==undefined) options.fixedLengths=values["fixed-lengths"].split(",").map(Number);
  if (values["loop-baseline"]!==undefined)
    options.loopBaseline=values["loop-baseline"]==="private"?true:values["loop-baseline"];
  if (values["float-functions"]) options.fpFunctions=true;
  if (values["count-functions"]) options.fpFunctions="count";
  const callers=["inline","local","retry","spine"].filter(name=>values[name+"-functions"]);
  if (values["cycle-pass"]!==undefined) {
    if (!pulmuCyclePasses.includes(values["cycle-pass"])) throw Error("Unknown call loop pass");
    callers.push(values["cycle-pass"]);
  }
  if (callers.length) {
    if (values["float-functions"] || callers.length!==1) throw Error("Select one function pass");
    options.fpFunctions=(values["count-functions"]?"count-":"")+(callers[0]==="inline"?"loop":callers[0]);
  }
  const baselines=["inline","local"].filter(name=>values[name+"-baseline"]);
  if (values["cycle-baseline"]!==undefined) {
    if (values["cycle-baseline"]!=="retry" && !pulmuCyclePasses.includes(values["cycle-baseline"])) throw Error("Unknown call loop baseline");
    baselines.push(values["cycle-baseline"]);
  }
  if (baselines.length>1) throw Error("Select one caller baseline");
  if (baselines.length) options.inlineBaseline=baselines[0]==="inline"?"loop":baselines[0];
  if (values["loop-bodies"]) options.loopBodies=true;
  if (values["count-loops"]) options.loopBodies="count";
  if (values["shared-loop"]) options.loopBodies=values["count-loops"]?"count-shared":"shared";
  if (values["loop-window"]) options.loopBodies=values["count-loops"]?"count-window":"window";
  if (values["loop-pass"]!==undefined) {
    if (!["fields","carry","slp","slp-carry"].includes(values["loop-pass"])) throw Error("Unknown loop pass");
    options.loopBodies=(values["count-loops"]?"count-":"")+values["loop-pass"];
  }
  if (values["auto-passes"]) options.autoPasses=true;
  if (values["function-baseline"]) options.functionBaseline=true;
  if (values["count-auto"]) options.countPasses=true;
  if (values["auto-baseline"]) {
    if (!values["compare-runtime"]) throw Error("--auto-baseline requires --compare-runtime");
    options.autoBaseline=true;
  }
  if (values["byte-fills"]) options.byteFills=true;
  if (values["array-walks"]) options.arrayWalks=true;
  if (values["frame-cells"]) options.frameCells=true;
  if (values["float-arms"]) options.floatArms=true;
  if (values["defer-tags"]) options.deferTags=true;
  if (values["check-cuts"]) options.checkpoints=true;
  if (values.slots) options.probe=probeSlots;
  for (const key of ["rounds","repeats","warmup","limit"]) if (values[key]!==undefined)
    options[key]=Number(values[key]);
  if (values["page-loop"]!==undefined) options.pageLoop=BigInt(values["page-loop"]);
  if (values["caller-entry"]!==undefined) {
    if (values.calculation && values.calculation!=="sweep" || values.boundaries || values.costs || values.widths)
      throw Error("Use caller-entry for whole caller comparisons");
    const labels=values["caller-entry"].split(",");
    if (labels.length!==3 || labels.some(s=>!s.trim())) throw Error("Expected CALL block, callee and return");
    options.callerEntry=labels.map(BigInt);
  }
  if (values["nested-entry"]!==undefined) {
    if (values.calculation && values.calculation!=="bounds" || values.boundaries || values.costs || values.widths)
      throw Error("Use nested-entry for nested cycle comparisons");
    const labels=values["nested-entry"].split(",");
    if (labels.length!==4 || labels.some(s=>!s.trim())) throw Error("Expected the four nested labels in execution order");
    options.nestedEntry=labels.map(BigInt);
  }
  if (values["callee-entry"]!==undefined) {
    if (values.calculation && values.calculation!=="sweep" || values.boundaries || values.costs || values.widths)
      throw Error("Use callee-entry for whole caller comparisons");
    const labels=values["callee-entry"].split(",");
    if (labels.length!==2 || labels.some(s=>!s.trim())) throw Error("Expected a callee and return");
    options.calleeEntry=labels.map(BigInt);
  }
  if (values["page-call"]!==undefined) {
    if ((values.calculation && values.calculation!=="vector") || values.boundaries)
      throw Error("The selected comparison requires a cycle");
    options.pageCall=values["page-call"].split(",").map(BigInt);
  }
  if ([values.boundaries,values.costs,values.widths].filter(Boolean).length>1)
    throw Error("Choose one comparison");
  if (values.calculation==="fill" && options.pageLoop===undefined) throw Error("Fill comparison needs --page-loop");
  if (values.calculation==="bounds" && !options.nestedEntry) throw Error("Bounds comparison needs --nested-entry");
  if (values.calculation==="vector" && !options.pageCall) throw Error("Vector comparison needs --page-call HEAD,RET");
  if (values.widths) options.costs=physicalWidths;
  if (values.boundaries) options.costs=boundaries;
  if (values.costs) options.costs=decompose(values.calculation??((groups || options.pageCall) && "plane"));
  if (values.native && !values.calculation) throw Error("--native needs --calculation");
  if (values.calculation) options.extra=calculation(values.calculation,values.native,values.costs);
  const dir=values["save-wasm"];
  if (dir) {
    mkdirSync(dir);
    options.save=modules=>{
      for (const [name,bytes] of Object.entries(modules))
        writeFileSync(join(dir,name+".wasm"),bytes,{flag:"wx"});
    };
  }
  if (values["count-mappings"]) {
    const cycle=values["cycle-pass"] && values["count-functions"];
    const leaf=options.pageCall && leafSite===undefined && options.autoPasses && options.countPasses;
    if (!(cycle || leaf) || options.rounds!==0 || options.warmup!==0 ||
        values["compare-runtime"] || values["profile-v8"])
      throw Error("Use --cycle-pass --count-functions or --page-call --auto-passes --count-auto with --rounds 0 --warmup 0 on one runtime");
    const write=options.save;
    let measured;
    options.save=group=>{
      if (group.candidateTier2) measured=group.candidateTier2;
      write?.(group);
    };
    options.inspect=context=>countCycleMappings(context,measured);
  }
  if (values["profile-v8"]) {
    if (!values.out || options.rounds!==0 || options.warmup!==0 || values.native)
      throw Error("Use the V8 diagnostic driver separately from timing");
    const artifacts=new Map(),write=options.save;
    options.save=group=>{
      for (const [key,bytes] of Object.entries(group)) artifacts.set(key,bytes);
      write?.(group);
    };
    options.inspect=context=>sampleV8(context,artifacts,values["profile-v8"].split(","),Number(values["v8-ms"]));
  }
  let calls;
  if(values["call-groups"]){
    if(!(options.callerEntry || options.nestedEntry) || !values.calculation ||
        values.boundaries || values.costs || values.widths || values["count-auto"] ||
        values["count-functions"] || values["count-mappings"])
      throw Error("Compare calls using a caller or nested entry and its direct calculation");
    const extra=options.extra;
    options.extra=ctx=>{
      const {caller,nested}=ctx;
      const target=nested?.inner??caller.site;
      const callers=[nested?.head??caller.head];
      calls=prepareCalls(ctx,{target,callers,extra:nested?[nested.latch]:[],
        cuts:options.checkpoints,save:(key,bytes)=>options.save?.({[key]:bytes})});
      return [...extra(ctx),...calls.rows];
    };
  }
  const recording=readFileSync(positionals[0]);
  const inputSha256=createHash("sha256").update(recording).digest("hex");
  const groupsSha256=groups && createHash("sha256").update(JSON.stringify(groups.map(g=>g.map(String)))).digest("hex");
  const result=benchCycles(module,JSON.parse(recording.toString("utf8")),options);
  if(calls)result.callGroups={pcs:calls.pcs,results:callGaps(result.timings,calls.results,result.gap.reference)};
  const json=JSON.stringify({sha256,candidateSha256:candidate?.sha256,inputSha256,groupsSha256,
    engine:process.versions.v8,arch:process.arch,
    options:{...options,pageProfile:undefined,leafProfile:undefined,leafSite:values["leaf-site"],compare:undefined,costs:values.costs,boundaries:values.boundaries,widths:values.widths,groups:undefined,pageLoop:values["page-loop"],pageCall:values["page-call"],callerEntry:values["caller-entry"],calleeEntry:values["callee-entry"],nestedEntry:values["nested-entry"],calculation:values.calculation},...result},null,2)+"\n";
  if (values.out) writeFileSync(values.out,json);
  else process.stdout.write(json);
}
