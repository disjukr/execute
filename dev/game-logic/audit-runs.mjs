// SPDX-License-Identifier: MIT
// Run the A01 comparisons on a single cached compiler, or summarize
// an existing series. Keep each process and its paired rounds intact.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {auditOptions} from "./audit-options.mjs";
import {summary} from "../../pulmu/bench/gap.mjs";
import {a01Loops,a01Calls} from "./a01-cases.mjs";

const read=path=>JSON.parse(readFileSync(path));
const modes=["exclusive","shared"];
function measure({compiler,out}) {
  const reports=[];
  for(let i=0;i<3;i++) {
    const order=i%2?modes:modes.toReversed();
    for(const kind of ["auto","calls"])for(const mode of order) {
      const args=[join(import.meta.dirname,"audit-"+kind+".mjs"),"--compiler",compiler,"--out",out];
      if(mode==="shared")args.push("--shared");
      if(i===0) {
        args.push("--checkpoints");
        if(kind==="auto")args.push("--slots");
      }
      execFileSync(process.execPath,args,{stdio:"inherit",windowsHide:true});
      const report=read(join(out,"a01-"+kind+"-"+mode+".json"));
      assert.equal(report.mode,mode);
      reports.push(report);
    }
  }
  writeFileSync(join(out,"a01-runs.json"),JSON.stringify(reports)+"\n");
  return reports;
}
const options=auditOptions("runs");
const reports=options.report?read(options.report):measure(options);
const {compiler,v8,timing}=reports[0];
console.log({compiler,v8,timing});
const rows=[],baseline=[];
// Series recorded before traversal support have just the two owner loops.
const traversal=reports.some(r=>r.rows?.some(row=>row.control==="sweep"));
const cases=[...a01Loops.filter(c=>c.owner||traversal),...a01Calls];
for(const mode of modes)for(const {name,control=name} of cases) {
  const runs=[];
  for(const report of reports) {
    if(report.mode!==mode)continue;
    assert.deepEqual([report.compiler,report.v8,report.timing],[compiler,v8,timing]);
    const loop=report.rows?.find(r=>r.name===name);
    const call=report.entries?.find(r=>r.name===name);
    if(!loop && !call)continue;
    const image=loop?.timed.candidate.tier2??call.results.find(r=>r.name==="groupAdaptive");
    const {timings,gap,trips}=loop?.timed??call;
    const identity=loop?[loop.input,gap.sha256,image.sha256,trips,loop.timed.tier2.sha256,
      ...loop.timed.tier1.map(t=>t.sha256)]:[call.sha256,call.control.hash,image.hash,trips];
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
    const direct=samples(control),body=samples(key),dispatch=samples(total);
    const paired=xs=>summary(xs.map((x,i)=>x/direct[i])).median;
    const within=xs=>xs.filter((x,i)=>x<=direct[i]*1.5).length;
    const reference=loop?Object.fromEntries(["tier1","tier1Dispatch","tier2","tier2Dispatch"]
      .map(id=>[id,summary(samples(id)).median])):{};
    runs.push({identity,...reference,direct:summary(direct).median,body:summary(body).median,
      dispatch:summary(dispatch).median,bodyRatio:paired(body),totalRatio:paired(dispatch),
      bodyHits:within(body),totalHits:within(dispatch)});
  }
  assert.equal(runs.length,3,mode+" "+name);
  const median=(key,digits)=>summary(runs.map(r=>r[key])).median.toFixed(digits);
  const hits=key=>runs.reduce((n,r)=>n+r[key],0)+"/"+(runs.length*timing.rounds);
  rows.push({mode,name,direct:median("direct",1),body:median("body",1),dispatch:median("dispatch",1),
    bodyRatio:median("bodyRatio",3),totalRatio:median("totalRatio",3),
    totalRatios:runs.map(r=>r.totalRatio.toFixed(3)).join(" / "),
    bodyWithin1_5:hits("bodyHits"),dispatchWithin1_5:hits("totalHits")});
  if(runs[0].tier1)baseline.push({mode,name,tier1:median("tier1",1),tier1Dispatch:median("tier1Dispatch",1),
    tier2:median("tier2",1),tier2Dispatch:median("tier2Dispatch",1),autoDispatch:median("dispatch",1)});
}
console.table(rows);
console.table(baseline);

// Independent first replay, not the instrumented image's duration.
// Report totals so a short slice never counts as a full-length loop.
const frames=[];
for(const {mode,rows} of reports)for(const {name,timed} of rows??[]) {
  if(!timed.slots?.length)continue;
  const counts=key=>{
    const {loads,stores}=timed.slots.find(s=>s.mode===key);
    return loads+" / "+stores;
  };
  frames.push({mode,name,trips:timed.trips,tier1:counts("tier1"),tier2:counts("tier2"),
    auto:counts("candidateTier2")});
}
if(frames.length) {
  console.log("Replayed frame slot reads / writes");
  console.table(frames);
}
