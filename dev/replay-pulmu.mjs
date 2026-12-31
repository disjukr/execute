// SPDX-License-Identifier: MIT
import {readFileSync, readdirSync, statSync, writeFileSync} from "node:fs";
import {basename,join} from "node:path";
import {parseArgs} from "node:util";
import {createHash} from "node:crypto";
import {replay} from "../pulmu/bench/replay.mjs";
import {loopEntries} from "../pulmu/bench/call-loop.mjs";

export function recordingCompiler(runtime) {
  const processImage = new WebAssembly.Module(readFileSync(join(runtime,"assets","process.wasm")));
  const sections = WebAssembly.Module.customSections(processImage,"execute.pulmu");
  if (sections.length!==1) throw Error("Expected one embedded CPU compiler");
  return {module:new WebAssembly.Module(sections[0]),
    sha256:createHash("sha256").update(new Uint8Array(sections[0])).digest("hex")};
}

function main() {
  const {values,positionals}=parseArgs({allowPositionals:true,options:{
    runtime:{type:"string"},rounds:{type:"string"},out:{type:"string"},transfers:{type:"boolean"},
    "hot-path":{type:"boolean"},"loop-profile":{type:"string"},"early-body":{type:"string"},"call-loop":{type:"string"},"loop-repeats":{type:"string"},
    "compare-tier2":{type:"string"},"fold-region":{type:"boolean"},"prune-stores":{type:"boolean"},"promote-after":{type:"string"},checkpoints:{type:"boolean"},observed:{type:"boolean"},memory:{type:"string"},stage:{type:"string"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("node dev/replay-pulmu.mjs --runtime DIR [--rounds N] [--stage NAME] [--observed] [--promote-after N | --hot-path | --loop-profile FILE --call-loop HEAD,SITE [--early-body ID] [--loop-repeats N]] [--compare-tier2 DIR] [--fold-region] [--prune-stores] [--checkpoints] [--memory checked|shared|exclusive] [--transfers] [--out JSON] SEGMENT_OR_DIRECTORY ...\n"+
      "Check logged PCs against the MoonBit reference and all four tiers. Set --rounds 0 for checks only.\n"+
      "--observed uses Tier 0 observations for the synchronous JIT with a short warmup.\n"+
      "--promote-after N adds matched worker runs with and without Tier 2, using synchronous replies.\n"+
      "--hot-path trains on completed Tier 1 blocks, then compares the same page bodies with one entry replaced.\n"+
      "--loop-profile uses Tier 1 public entry points from pulmu.json. Pass the callee and return PC in decimal or hex.\n"+
      "--early-body ID also checks a previous path alone and alongside the larger loop. Skip segments without one.\n"+
      "--compare-tier2 DIR compiles the same private request twice. Reject a changed path. Keep one runtime.\n"+
      "--fold-region enables cross-block scalar folding on the candidate only. Default to the same compiler.\n"+
      "--prune-stores skips covered private x87 stack writes on the candidate. Can combine with --fold-region.\n"+
      "--loop-repeats N also times complete trips without intervening external writes. Repeat each round N times.\n"+
      "--checkpoints compares every CPU slot and data page after short budgets and transfers.\n"+
      "Reports include local addresses when --transfers is on. Keep captures private.");
    return;
  }
  if (!values.runtime || !positionals.length) throw Error("Supply --runtime and a recording or directory");
  const {module,sha256}=recordingCompiler(values.runtime);
  const foldRegion=!!values["fold-region"],pruneStores=!!values["prune-stores"];
  const other=values["compare-tier2"]!==undefined?recordingCompiler(values["compare-tier2"]):
    (foldRegion||pruneStores)?{module,sha256}:undefined;
  const rounds=Number(values.rounds??9);
  const promoteAfter=values["promote-after"]===undefined ? undefined : Number(values["promote-after"]);
  const loopRepeats=Number(values["loop-repeats"]??0);
  const hotPath=!!values["hot-path"];
  let callLoop,earlier;
  const early=values["early-body"];
  if (values["call-loop"]!==undefined || values["loop-profile"]!==undefined || early!==undefined) {
    const pcs=values["call-loop"]?.split(",");
    if (!values["loop-profile"] || pcs?.length!==2 || !pcs.every(pc=>/^(?:0x[0-9a-f]{1,8}|[0-9]{1,10})$/i.test(pc)))
      throw Error("Expected --loop-profile FILE --call-loop HEAD,SITE");
    const profile=JSON.parse(readFileSync(values["loop-profile"],"utf8"));
    callLoop=loopEntries(profile.entries,...pcs.map(BigInt));
    if (early!==undefined) {
      if (!/^\d+$/.test(early) || !Number.isSafeInteger(Number(early))) throw Error("Invalid earlier body ID");
      earlier=loopEntries(profile.entries,...pcs.map(BigInt),Number(early));
    }
  }
  const paths=positionals.flatMap(path=>statSync(path).isDirectory() ?
    readdirSync(path).filter(name=>/^\d+\.json$/.test(name)).sort().map(name=>join(path,name)) : [path]);
  const rows=[];
  for (const path of paths) {
    if (statSync(path).size > 4*1024**2) throw Error("Too large for a CPU capture: "+path);
    const bytes=readFileSync(path);
    const sample=JSON.parse(bytes);
    if (values.stage && values.stage!==sample.stage) continue;
    try {
      const result=replay(module,sample,{rounds,observed:values.observed,memory:values.memory,
        promoteAfter,callLoop,earlier,hotPath,compareTier2:other?.module,foldRegion,pruneStores,loopRepeats,checkpoints:values.checkpoints,transfers:values.transfers});
      if (!result) continue;
      const sum=fn=>result.parts.reduce((total,p)=>total+fn(p),0);
      const count=type=>sum(p=>p.counts[type]??0);
      if (earlier) result.earlyBody=Number(early);
      rows.push({name:basename(path),sha256:createHash("sha256").update(bytes).digest("hex"),...result});
      console.log(basename(path),sample.stage,sample.image+"+0x"+sample.rva.toString(16),result.retired,"instructions",
        ...(values.checkpoints ? [sum(p=>p.checkpoints),"checkpoints"] : []),
        sum(p=>p.changedBytes),"changed bytes",count("x87"),"x87",sum(p=>p.transfers),"transfers",
        sum(p=>p.externalWrites),"input boundaries",count("copyPairs"),"copy pairs",count("pointerLoad"),"pointer loads",
        result.timings.map(t=>"T"+t.tier+" "+(t.ns?.toFixed(2)??"-")+" ns/insn").join("  "),
        ...(callLoop || hotPath ? [sum(p=>p.regions[1].tier2),hotPath?"path instructions":"loop instructions",
          ...(values.checkpoints ? [sum(p=>p.loopBudgets),"independent loop budgets"] : []),
          ...(loopRepeats ? [sum(p=>p.loopWindow?.trips??0),"timed trips"] : []),
          ...(result.regionTimings??[]).map(t=>t.tier+" "+(t.ns?.toFixed(2)??"-")+" ns/insn")] : []),
        ...(promoteAfter ? [sum(p=>p.workers[1].afterFour.tier2),"Tier 2 instructions in four passes",
          ...(result.workerTimings??[]).map(t=>t.tier+" "+(t.ns?.toFixed(2)??"-")+" ns/insn")] : []));
    } catch (e) {
      throw Error("Failed "+path+": "+e.message,{cause:e});
    }
  }
  if (!rows.length) throw Error("No matching recordings");
  console.log(rows.length,"recordings matched reference and Tiers 0 through 3");
  if (values.out) writeFileSync(values.out,JSON.stringify({node:process.version,v8:process.versions.v8,
    compiler:sha256,candidate:other?.sha256,...(foldRegion&&{foldRegion}),...(pruneStores&&{pruneStores}),rounds,promoteAfter,...(hotPath&&{hotPath}),callLoop:callLoop?.map(group=>group.map(String)),observed:rows[0].observed,memory:rows[0].memory,rows},null,2)+"\n",{mode:0o600});
}
if (import.meta.main) main();
