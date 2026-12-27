// SPDX-License-Identifier: MIT
import {readFileSync, readdirSync, statSync, writeFileSync} from "node:fs";
import {basename,join} from "node:path";
import {parseArgs} from "node:util";
import {createHash} from "node:crypto";
import {replay} from "../pulmu/bench/replay.mjs";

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
    "promote-after":{type:"string"},checkpoints:{type:"boolean"},observed:{type:"boolean"},memory:{type:"string"},stage:{type:"string"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("node dev/replay-pulmu.mjs --runtime DIR [--rounds N] [--stage NAME] [--observed] [--promote-after N] [--checkpoints] [--memory checked|shared|exclusive] [--transfers] [--out JSON] SEGMENT_OR_DIRECTORY ...\n"+
      "Check logged PCs against the MoonBit reference and all four tiers. Set --rounds 0 for checks only.\n"+
      "--observed uses Tier 0 observations for the synchronous JIT with a short warmup.\n"+
      "--promote-after N adds matched worker runs with and without Tier 2, using synchronous replies.\n"+
      "--checkpoints compares every CPU slot and data page after short budgets and transfers.\n"+
      "Reports include local addresses when --transfers is on. Keep captures private.");
    return;
  }
  if (!values.runtime || !positionals.length) throw Error("Supply --runtime and a recording or directory");
  const {module,sha256}=recordingCompiler(values.runtime);
  const rounds=Number(values.rounds??9);
  const promoteAfter=values["promote-after"]===undefined ? undefined : Number(values["promote-after"]);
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
        promoteAfter,checkpoints:values.checkpoints,transfers:values.transfers});
      const sum=fn=>result.parts.reduce((total,p)=>total+fn(p),0);
      const count=type=>sum(p=>p.counts[type]??0);
      rows.push({name:basename(path),sha256:createHash("sha256").update(bytes).digest("hex"),...result});
      console.log(basename(path),sample.stage,sample.image+"+0x"+sample.rva.toString(16),result.retired,"instructions",
        ...(values.checkpoints ? [sum(p=>p.checkpoints),"checkpoints"] : []),
        sum(p=>p.changedBytes),"changed bytes",count("x87"),"x87",sum(p=>p.transfers),"transfers",
        sum(p=>p.externalWrites),"input boundaries",count("copyPairs"),"copy pairs",count("pointerLoad"),"pointer loads",
        result.timings.map(t=>"T"+t.tier+" "+(t.ns?.toFixed(2)??"-")+" ns/insn").join("  "),
        ...(promoteAfter ? [sum(p=>p.workers[1].afterFour.tier2),"Tier 2 instructions in four passes",
          ...(result.workerTimings??[]).map(t=>t.tier+" "+(t.ns?.toFixed(2)??"-")+" ns/insn")] : []));
    } catch (e) {
      throw Error("Failed "+path+": "+e.message,{cause:e});
    }
  }
  if (!rows.length) throw Error("No matching recordings");
  console.log(rows.length,"recordings matched reference and Tiers 0 through 3");
  if (values.out) writeFileSync(values.out,JSON.stringify({node:process.version,v8:process.versions.v8,
    compiler:sha256,rounds,promoteAfter,observed:rows[0].observed,memory:rows[0].memory,rows},null,2)+"\n",{mode:0o600});
}
if (import.meta.main) main();
