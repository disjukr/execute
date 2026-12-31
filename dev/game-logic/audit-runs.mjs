// SPDX-License-Identifier: MIT
// Run the A01 comparisons on a single cached compiler, or summarize
// an existing series. Keep each process and its paired rounds intact.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync,writeFileSync} from "node:fs";
import {summary} from "../../pulmu/bench/gap.mjs";

const read=path=>JSON.parse(readFileSync(path));
const modes=["exclusive","shared"];
function measure() {
  const reports=[];
  for(let i=0;i<3;i++) {
    const order=i%2?modes:modes.toReversed();
    for(const kind of ["auto","calls"])for(const mode of order) {
      const args=["dev/game-logic/audit-"+kind+".mjs","--cached"];
      if(mode==="shared")args.push("--shared");
      if(i===0)args.push("--checkpoints");
      execFileSync(process.execPath,args,{stdio:"inherit",windowsHide:true});
      const report=read("build/a01-"+kind+"-"+mode+".json");
      assert.equal(report.mode,mode);
      reports.push(report);
    }
  }
  writeFileSync("build/a01-runs.json",JSON.stringify(reports)+"\n");
  return reports;
}
const reports=process.argv[2]?read(process.argv[2]):measure();
const {compiler,v8,timing}=reports[0];
console.log({compiler,v8,timing});
const rows=[];
for(const mode of modes)for(const name of ["triangle","plane","bounds","overlap"]) {
  const runs=[];
  for(const report of reports) {
    if(report.mode!==mode)continue;
    assert.deepEqual([report.compiler,report.v8,report.timing],[compiler,v8,timing]);
    const loop=report.rows?.find(r=>r.name===name);
    const call=report.entries?.find(r=>r.name===name);
    if(!loop && !call)continue;
    const image=loop?.timed.candidate.tier2??call.results.find(r=>r.name==="groupAdaptive");
    const {timings,gap,trips}=loop?.timed??call;
    const identity=loop?[loop.input,gap.sha256,image.sha256,trips]:[call.sha256,call.control.hash,image.hash,trips];
    assert(identity.every(Boolean),"Missing A01 recording or module identity");
    if(runs.length)assert.deepEqual(identity,runs[0].identity,"A01 input, control or JIT image changed");
    const key=loop?"candidateTier2":"groupAdaptivePrepared";
    const total=loop?"candidateTier2Dispatch":"groupAdaptive";
    const samples=id=>{
      const xs=timings.find(t=>t.mode===id).ns;
      assert.equal(xs.length,timing.rounds);
      assert(xs.every(x=>Number.isFinite(x) && x>0),"Invalid A01 timing");
      return xs;
    };
    const direct=samples(name),body=samples(key),dispatch=samples(total);
    const paired=xs=>summary(xs.map((x,i)=>x/direct[i])).median;
    runs.push({identity,direct:summary(direct).median,body:summary(body).median,
      dispatch:summary(dispatch).median,bodyRatio:paired(body),totalRatio:paired(dispatch)});
  }
  assert.equal(runs.length,3,mode+" "+name);
  const median=(key,digits)=>summary(runs.map(r=>r[key])).median.toFixed(digits);
  rows.push({mode,name,direct:median("direct",1),body:median("body",1),dispatch:median("dispatch",1),
    bodyRatio:median("bodyRatio",3),totalRatio:median("totalRatio",3),
    totalRatios:runs.map(r=>r.totalRatio.toFixed(3)).join(" / ")});
}
console.table(rows);
