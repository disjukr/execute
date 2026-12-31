// SPDX-License-Identifier: MIT
import {createHash} from "node:crypto";
import {existsSync,mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {cpus} from "node:os";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {measureHelltaker,measurementOptions} from "./helltaker-frames.mjs";
import {cpuModes, launchOrder, prepareEngine, graphPolicy, promotionPolicy} from "./bench-cpu.mjs";
import {configureStudy,studyModes} from "./pulmu-reuse.mjs";
import {appServer} from "./windows-apps.mjs";
import {helltakerInputs} from "./windows-helltaker.mjs";

export {launchOrder, parseEngine, profileCompiler, replayWorker} from "./bench-cpu.mjs";

function median(values) {
  const a=values.toSorted((a,b)=>a-b),i=a.length>>1;
  return a.length%2 ? a[i] : (a[i-1]+a[i])/2;
}

// Align by round and launch number. In particular a warm reload must
// never be compared to another engine's first visit.
export function summarizeRounds(labels,rounds,repeat) {
  if (!rounds.length) throw Error("Expected completed rounds");
  const fields=["windowMs","firstFrameMs","promptMs","dialogueMs","boardMs","leftMs","downMs",
    "perSecond","medianGapMs","p95GapMs"];
  return Array.from({length:repeat},(_,i)=>{
    const sample=label=>rounds.map(round=>{
      const row=round[label]?.[i];
      if (row?.run!==i+1 || fields.some(field=>!Number.isFinite(row[field])) ||
          !(row.boardMs>0 && row.boardMs<=row.leftMs && row.leftMs<=row.downMs))
        throw Error("Incomplete puzzle run for "+label);
      return row;
    });
    const reference=sample(labels[0]);
    return labels.map(label=>{
      const rows=sample(label);
      const medians=Object.fromEntries(fields.map(key=>[key,median(rows.map(row=>row[key]))]));
      const times=rows.map(row=>row.boardMs);
      const deltas=times.map((time,j)=>time-reference[j].boardMs);
      const ratios=times.map((time,j)=>time/reference[j].boardMs);
      return {label,run:i+1,rounds:rounds.length,...medians,minMs:Math.min(...times),maxMs:Math.max(...times),
        pairedMs:median(deltas),pairedRatio:median(ratios),wins:deltas.filter(n=>n<0).length};
    });
  });
}

const json=value=>JSON.stringify(value,null,2)+"\n";

async function main() {
  const {values}=parseArgs({options:{
    engine:{type:"string",multiple:true},game:{type:"string"},out:{type:"string"},
    rounds:{type:"string"},measure:{type:"string"},repeat:{type:"string"},
    "trace-pulmu":{type:"boolean"},"reuse-from":{type:"string"},resume:{type:"boolean"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("node dev/bench-helltaker.mjs --engine NAME=MODE=DIR --engine NAME=MODE=DIR --out DIR\n"+
      "  [--game DIR] [--rounds N] [--repeat N] [--measure SECONDS] [--trace-pulmu] [--resume]\n"+
      "Available modes are "+cpuModes.join(", ")+". The first engine is the reference.\n"+
      "Compare worker with loop to isolate sampled PE32 call-loop promotion.\n"+
      "Use worker, promote, paths and auto on one build to compare automatic pass selection.\n"+
      "Use full and desktop for explicit page promotion versus the packaged browser default, both with any bundled DLL packs.\n"+
      "Use profile and profile-aot with --repeat 2 for history replay without a compiled page cache. Only profile-aot enables packs after launch 1.\n"+
      "Train local packs with --engine seed=learn=DIR --trace-pulmu. Point --reuse-from at the output engine's reuse directory.\n"+
      "Append @N to a background mode to cap concurrent compilers, e.g. --engine two=worker@2=DIR.");
    return;
  }
  const learning=values.engine?.some(s=>s.includes("=learn="));
  const {out,game}=values, count=Number(values.rounds??(learning?1:4));
  if (learning && (count!==1 || values.engine.length!==1)) throw Error("Use one separate learning launch");
  if (!Number.isSafeInteger(count) || count<=0 || !out?.trim() || !(values.engine?.length>=(learning ? 1 : 2)))
    throw Error("Expected at least two --engine values, --out and a positive round count");
  const engines=values.engine.map(prepareEngine);
  const labels=engines.map(e=>e.config.label);
  if (new Set(labels.map(name=>name.toLowerCase())).size!==labels.length) throw Error("Duplicate engine label");
  const options={puzzle:true,measure:values.measure??"5",repeat:values.repeat,"trace-pulmu":!!values["trace-pulmu"]};
  const sample=measurementOptions(options);
  if (sample.repeat<2 && engines.some(e=>e.config.mode==="profile-aot"))
    throw Error("profile-aot requires --repeat 2 or more");
  const data=helltakerInputs({game});
  const inputsHash=createHash("sha256").update(json(data.manifest.files));
  for (const file of data.inputs) if (/\.(dll|exe)$/i.test(file)) inputsHash.update(readFileSync(file));
  const files=inputsHash.digest("hex");
  const from=values["reuse-from"];
  if (from && !engines.some(e=>studyModes.slice(1).includes(e.config.mode)))
    throw Error("--reuse-from requires a reuse engine");
  for (const engine of engines)
    engine.study=configureStudy(engine,"ht",{input:files,from,detailed:options["trace-pulmu"],repeat:sample.repeat});
  const config={version:1,cpu:cpus()[0]?.model,trace:options["trace-pulmu"],...sample,
    engines:engines.map(e=>e.config),files};
  const manifest=join(out,"experiment.json");
  if (existsSync(out)) {
    if (!values.resume || !existsSync(manifest) || readFileSync(manifest,"utf8")!==json(config))
      throw Error("Use a new output directory, or --resume with the same experiment");
    if (existsSync(join(out,"round-"+(count+1)))) throw Error("Cannot shorten an existing experiment");
  } else {
    mkdirSync(out,{recursive:true});
    writeFileSync(manifest,json(config),{flag:"wx"});
  }
  const rounds=[];
  for (let i=0;i<count;++i) {
    const rows=Object.create(null);
    let changed=false;
    for (const {root,override,replay,study,config:{label,mode}} of launchOrder(engines,i)) {
      const dir=join(out,"round-"+(i+1),"engine-"+label);
      const path=join(dir,"completed.json");
      if (existsSync(path)) {
        rows[label]=JSON.parse(readFileSync(path,"utf8"));
        continue;
      }
      console.log("Round",i+1,"of",count,label);
      changed=true;
      const tier3=promotionPolicy(mode);
      const inputs={...data,manifest:{...data.manifest,tier2:graphPolicy(mode),tier3}};
      const app=appServer(root,inputs,override,study?.assets);
      const beforeRepeat=replay && (()=>app.setAsset("server-worker.js",replay));
      const reports=await measureHelltaker(app,{...options,out:dir,beforeRepeat,study},sample);
      rows[label]=reports.map(({frames,...row})=>row);
      summarizeRounds([label],[rows],sample.repeat);
      writeFileSync(path,json(rows[label]),{flag:"wx"});
    }
    rounds.push(rows);
    if (!changed && i+1<count) continue;
    const summary=summarizeRounds(labels,rounds,sample.repeat);
    writeFileSync(join(out,"summary.json"),json({config,rounds,summary}));
    console.table(summary.flat().map(({label,run,boardMs,pairedMs,pairedRatio,wins,perSecond})=>
      ({label,run,boardMs:Math.round(boardMs),pairedMs:Math.round(pairedMs),
        ratio:pairedRatio.toFixed(3),wins,fps:perSecond.toFixed(2)})));
  }
}

if (import.meta.main) await main();
