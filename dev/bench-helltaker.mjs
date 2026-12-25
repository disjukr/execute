// SPDX-License-Identifier: MIT
import {createHash} from "node:crypto";
import {existsSync,mkdirSync,readFileSync,realpathSync,writeFileSync} from "node:fs";
import {cpus} from "node:os";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {measureHelltaker,measurementOptions} from "./helltaker-frames.mjs";
import {tier1Assets} from "./pulmu-live.mjs";
import {appServer} from "./windows-apps.mjs";
import {helltakerInputs} from "./windows-helltaker.mjs";

// Rotate a balanced Latin square. For an odd number of engines the
// reversed second square balances immediate predecessor effects.
export function launchOrder(engines,round) {
  const n=engines.length;
  const order=engines.map((_,i)=>engines[(round+(i%2 ? (i+1)/2 : n-i/2))%n]);
  return n%2 && Math.floor(round/n)%2 ? order.reverse() : order;
}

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

export function parseEngine(spec) {
  const parts=/^([a-zA-Z0-9_-]+)=(kwemu|kwemu-nojit|tier0|sync|module|worker|promote|aot|full)(?:@([1-9]\d*))?=(.+)$/.exec(spec);
  if (!parts) throw Error("Expected --engine NAME=MODE=DIR");
  const [,label,mode,limit,path]=parts;
  const maxWorkers=limit && Number(limit);
  if (limit && (!Number.isSafeInteger(maxWorkers) || !["worker","promote","aot","full"].includes(mode)))
    throw Error("Invalid compiler worker limit");
  return {label,mode,maxWorkers,path};
}

function prepare(spec) {
  const {label,mode,maxWorkers,path}=parseEngine(spec),root=realpathSync(path);
  const file=name=>join(root,"assets",name);
  const standalone=readFileSync(file("server-worker.js"),"utf8").includes("const standalonePulmu = true;");
  if (standalone===(mode==="kwemu" || mode==="kwemu-nojit")) throw Error("Runtime does not match "+mode+" in "+root);
  const override=mode==="aot" || mode==="full" ? new Map() : tier1Assets(root,{},undefined,{
    interpreter:mode==="kwemu-nojit",
    tier0:mode==="tier0","tier1-mode":["sync","module","worker"].includes(mode) ? mode : undefined,
  });
  if (maxWorkers) {
    const name="server-worker.js",source=(override.get(name)??readFileSync(file(name))).toString();
    const target="onJob:tracePool}) : undefined;";
    if (!source.includes("Math.min(maxWorkers, available,") || source.split(target).length!==2)
      throw Error("Runtime lacks a configurable compiler pool");
    override.set(name,Buffer.from(source.replace(target,"maxWorkers:"+maxWorkers+", "+target)));
  }
  const hash=createHash("sha256");
  for (const name of ["process.wasm","server-worker.js","process-worker.js","run.js","pulmu-compiler-worker.js"]) {
    if (override.has(name) || existsSync(file(name))) hash.update(name).update(override.get(name)??readFileSync(file(name)));
  }
  return {root,override,config:{label,mode,maxWorkers,sha256:hash.digest("hex")}};
}

const json=value=>JSON.stringify(value,null,2)+"\n";

async function main() {
  const {values}=parseArgs({options:{
    engine:{type:"string",multiple:true},game:{type:"string"},out:{type:"string"},
    rounds:{type:"string"},measure:{type:"string"},repeat:{type:"string"},
    "trace-pulmu":{type:"boolean"},resume:{type:"boolean"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("node dev/bench-helltaker.mjs --engine NAME=MODE=DIR --engine NAME=MODE=DIR --out DIR\n"+
      "  [--game DIR] [--rounds N] [--repeat N] [--measure SECONDS] [--trace-pulmu] [--resume]\n"+
      "Modes include kwemu, kwemu-nojit, tier0, sync, module, worker, promote, aot and full. The first engine is the reference.\n"+
      "Append @N to worker, promote, aot or full to cap concurrent compilers, e.g. --engine two=worker@2=DIR.");
    return;
  }
  const {out,game}=values, count=Number(values.rounds??4);
  if (!Number.isSafeInteger(count) || count<=0 || !out?.trim() || !(values.engine?.length>=2))
    throw Error("Expected at least two --engine values, --out and a positive round count");
  const engines=values.engine.map(prepare);
  const labels=engines.map(e=>e.config.label);
  if (new Set(labels.map(name=>name.toLowerCase())).size!==labels.length) throw Error("Duplicate engine label");
  const options={puzzle:true,measure:values.measure??"5",repeat:values.repeat,"trace-pulmu":!!values["trace-pulmu"]};
  const sample=measurementOptions(options);
  const data=helltakerInputs({game});
  const inputsHash=createHash("sha256").update(json(data.manifest.files));
  for (const file of data.inputs) if (/\.(dll|exe)$/i.test(file)) inputsHash.update(readFileSync(file));
  const config={version:1,cpu:cpus()[0]?.model,trace:options["trace-pulmu"],...sample,
    engines:engines.map(e=>e.config),files:inputsHash.digest("hex")};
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
    for (const {root,override,config:{label,mode}} of launchOrder(engines,i)) {
      const dir=join(out,"round-"+(i+1),"engine-"+label);
      const path=join(dir,"completed.json");
      if (existsSync(path)) {
        rows[label]=JSON.parse(readFileSync(path,"utf8"));
        continue;
      }
      console.log("Round",i+1,"of",count,label);
      changed=true;
      const inputs={...data,manifest:{...data.manifest,pulmu:mode==="promote" || mode==="full"}};
      const reports=await measureHelltaker(appServer(root,inputs,override),{...options,out:dir},sample);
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
