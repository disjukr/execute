// SPDX-License-Identifier: MIT
import {readFileSync} from "node:fs";
import {join} from "node:path";

// Worker CPU and overlapping lookups are not elapsed startup time. A slot
// is stored only once even if many subscriptions, processes or entry PCs
// use it. Per-thread snapshots can lag the scene, so unused is an upper
// bound at this observation, not a lifetime claim.
export function startupReport({mode,identity,seed,summary,events=[],timeOrigin,end,threads,stats,packMs}) {
  if (!threads || !stats || !Number.isFinite(timeOrigin)) throw Error("Request --trace-pulmu for a startup report");
  const sum=(rows,key)=>rows.reduce((n,r)=>n+(r[key]??0),0);
  const usage=threads.flatMap(t=>t.usage?.reuse??[]);
  const out={mode,identity,seed,end,packMs,
    charged:stats.charged,jit:stats.retired,tier2Retired:stats.tier2Retired,tier3Retired:stats.tier3Retired,tier4Retired:stats.tier4Retired,
    nonJit:String(BigInt(stats.charged)-BigInt(stats.retired)),
    tier1Retired:String(BigInt(stats.retired)-BigInt(stats.tier2Retired??0)-BigInt(stats.tier3Retired)-BigInt(stats.tier4Retired)),
    ...stats.execution,built:stats.pool.built,restored:stats.pool.restored,
    browserMs:stats.compilation.browserMs,queueMs:stats.compilation.queueMs,
    profileRows:sum(events.filter(e=>e.type==="profile"),"records")};
  for (const tier of ["profile","tier1","tier3"]) {
    const all=events.filter(e=>e.tier===tier),loads=all.filter(e=>["index","pack"].includes(e.type));
    const fetched={};
    for (const key of ["compressed","size","readMs","checkMs","inflateMs","parseMs"]) fetched[key]=sum(loads,key);
    if (tier==="profile") { out.profile=fetched; continue; }
    const hits=all.filter(e=>e.type==="hit");
    const saved=new Map(hits.map(e=>[e.slot,e]));
    const installs=usage.filter(row=>saved.has(row.slot));
    const installed=new Map(installs.map(e=>[e.slot,e]));
    const uses=installs.filter(e=>Number.isFinite(e.firstAt));
    const used=new Map(uses.map(e=>[e.slot,e]));
    const bytes=map=>sum([...map.values()],"bytes");
    const first=(rows,key)=>rows.length?Math.min(...rows.map(row=>row[key]))-timeOrigin:undefined;
    const trained=summary[tier];
    out[tier]={...fetched,trained:trained.records,trainedBytes:trained.wasmBytes,trainingMs:trained.compileMs,
      hits:hits.length,distinct:saved.size,restoredBytes:bytes(saved),installed:installed.size,
      used:used.size,usedBytes:bytes(used),unusedRestoredBytes:bytes(saved)-bytes(used),
      unusedTrainedBytes:trained.wasmBytes-bytes(used),firstResponseMs:first(hits,"at"),
      firstInstallMs:first(installs,"installedAt"),firstUseMs:first(uses,"firstAt")};
    for (const key of ["lookupMs","matchMs","compileMs","prepareMs","savedWorkMs"]) out[tier][key]=sum(hits,key);
  }
  return out;
}

if (import.meta.main) {
  if (!process.argv[2]) throw Error("Pass one or more traced startup directories");
  for (const dir of process.argv.slice(2)) {
    const row=startupReport(JSON.parse(readFileSync(join(dir,"reuse.json"))));
    console.log(JSON.stringify(row,null,2));
  }
}
