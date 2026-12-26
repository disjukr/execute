// SPDX-License-Identifier: MIT
// Compare independent, uninstrumented round trips in actual launch order.
import {readFileSync} from "node:fs";
import {isDeepStrictEqual} from "node:util";
import {promotionsEnabled} from "./bench-cpu.mjs";
import {driveSimulation} from "./trackmania-clock.mjs";
import {fixedInputs,frameGaps} from "./trackmania-solo.mjs";

const digest=/^[0-9a-f]{64}$/;
const modes=["kwemu","kwemu-nojit","tier0","worker","promote"];

function verify(report,index) {
  const {target,engine,probe,inputs,drive,stages}=report;
  const check=(condition,message)=>{
    if (!condition) throw Error("Run "+(index+1)+" "+message);
  };
  check(target==="tm" && report.ok===true && report.status==="Exit code 0" &&
    !report.engineError && !report.driveError && report.detailed===false,
    "must be a successful untraced TrackMania exit");
  check(modes.includes(engine?.mode) && digest.test(engine.sha256) &&
    probe?.promotions===promotionsEnabled(engine.mode),"has no verified CPU policy");
  check(digest.test(report.sha256) && digest.test(report.systemConfigSha256) &&
    probe.systemConfigRead===true && probe.resources===764 && probe.resourceBytes===488555492,
    "has incomplete game or SystemConfig data");
  check(report.noOpponent===true && inputs?.roundtrip===true && inputs.fixed===true && inputs.presentKeys===true && inputs.openings===1 &&
    inputs.steer===true && report.d3d9FrameBudgetMs===40 && drive?.frames===161 &&
    drive.width===1264 && drive.height===805,"needs one fixed A01 round trip");
  let last=0;
  for (const stage of ["offline","profile","menu","solo","white","ready","opponents",
    "start","accelerating","drive","leave","pause","returned","home","quit"]) {
    check(Number.isFinite(stages?.[stage]) && stages[stage]>last,"has a missing or unordered "+stage+" stage");
    last=stages[stage];
  }
  check(isDeepStrictEqual(drive.inputs,fixedInputs()) &&
    isDeepStrictEqual(drive.steeringFrames,drive.inputs.map(s=>s.frame)),"has a different steering sequence");
  const {samples,stalled,phaseMs,adjustment}=drive.simulation??{};
  check(Number.isInteger(phaseMs) && phaseMs>=1 && phaseMs<=10 && adjustment===0,
    "has an unverified countdown phase");
  check(Array.isArray(samples),"has no HUD observations");
  const sim=driveSimulation(samples,stalled);
  check(sim.stopped===-1 && sim.wallMs>0 && sim.wallMs<stages.leave-stages.drive &&
    sim.wallMs===drive.elapsedMs && sim.rate===drive.simulation.rate,
    "has an interrupted or inconsistent simulation");
  check(isDeepStrictEqual(drive.steeringTicks,drive.inputs.map(s=>samples[s.frame-1].tick)),
    "has unverified steering ticks");
  const {medianMs,p90Ms,worstMs}=frameGaps(samples.map(s=>s.presented));
  const signature={executable:report.sha256,settings:report.systemConfigSha256,
    fonts:report.localFonts,compiler:report.localCompiler,inputs};
  const metrics={menuMs:stages.menu,loadMs:stages.ready-stages.white,
    gridMs:stages.start-stages.opponents,startMs:stages.start,motionMs:stages.drive,
    wallMs:sim.wallMs,medianMs,p90Ms,worstMs};
  return {cpu:{mode:engine.mode,sha256:engine.sha256},signature,metrics,samples,rate:sim.rate};
}

// These are the rounded HUD values from two independent JIT runs per
// CPU. Never derive a new expectation from the report being checked.
const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));

export function checkTrackMania(report,index=0) {
  const {cpu,signature,samples}=verify(report,index);
  if (signature.executable!==reference.executable || signature.settings!==reference.settings ||
      !isDeepStrictEqual(report.drive.inputs.map(({frame,key})=>[frame,key]),reference.controls))
    throw Error("Run "+(index+1)+" does not match the recorded A01 game, settings and inputs");
  const result={cpu,samples:samples.length,changed:0};
  for (const key of ["speed","distance"]) {
    if (reference[key].length!==samples.length) throw Error("Incomplete A01 reference for "+key);
  }
  for (const [i,{timeMs,speed,distance}] of samples.entries()) {
    if (speed===reference.speed[i] && distance===reference.distance[i]) continue;
    ++result.changed;
    result.first??={timeMs,expected:{speed:reference.speed[i],distance:reference.distance[i]},
      actual:{speed,distance}};
  }
  return result;
}

function median(data) {
  const s=data.toSorted((a,b)=>a-b),i=Math.floor(s.length/2);
  return s.length%2 ? s[i] : (s[i-1]+s[i])/2;
}

function describe(series) {
  const mid=median(series);
  return {median:mid,mad:median(series.map(s=>Math.abs(s-mid)))};
}

function compareMetric(pairs) {
  const diff=pairs.map(([a,b])=>b-a);
  return {a:describe(pairs.map(p=>p[0])),b:describe(pairs.map(p=>p[1])),
    difference:describe(diff),ratio:describe(pairs.map(([a,b])=>b/a)),
    winsB:diff.filter(d=>d<0).length,ties:diff.filter(d=>d===0).length};
}

// At a given HUD time, report both the variation within each CPU
// and whether the two observed ranges are disjoint. Preserve the
// earliest divergent values, even when the end of the run agrees.
function trajectory(a,b) {
  const result={};
  for (const field of ["speed","distance"]) {
    const stats={changed:0,maxDifference:0,spreadA:0,spreadB:0,disjoint:0};
    for (const [i,{timeMs}] of a[0].samples.entries()) {
      const x=a.map(r=>r.samples[i][field]),y=b.map(r=>r.samples[i][field]);
      const lo=Math.min(...x),hi=Math.max(...x),otherLo=Math.min(...y),otherHi=Math.max(...y);
      const delta=Math.max(hi-otherLo,otherHi-lo);
      stats.spreadA=Math.max(stats.spreadA,hi-lo);
      stats.spreadB=Math.max(stats.spreadB,otherHi-otherLo);
      if (delta===0) continue;
      stats.changed++;
      stats.maxDifference=Math.max(stats.maxDifference,delta);
      stats.first??={timeMs,a:x,b:y};
      if (hi<otherLo || otherHi<lo) {
        stats.disjoint++;
        stats.firstDisjoint??={timeMs,a:x,b:y};
      }
    }
    result[field]=stats;
  }
  return result;
}

export function compareTrackMania(reports) {
  if (!reports.length || reports.length%2) throw Error("Supply complete A01 pairs in launch order");
  const runs=reports.map(verify),a=[],b=[],pairs=[];
  const engines=runs.slice(0,2).map(r=>r.cpu);
  if (isDeepStrictEqual(...engines)) throw Error("The first pair must identify two different engines or builds");
  const records=new Set();
  for (let i=0;i<runs.length;i++) {
    const run=runs[i];
    if (!isDeepStrictEqual(run.signature,runs[0].signature))
      throw Error("Game, settings or inputs changed in run "+(i+1));
    const side=(i&1)^((i>>1)&1);
    if (!isDeepStrictEqual(run.cpu,engines[side]))
      throw Error("Expected alternating AB BA pairs with stable builds at run "+(i+1));
    const record=JSON.stringify([run.cpu,run.metrics,run.samples]);
    if (records.has(record)) throw Error("Duplicate observation in run "+(i+1));
    records.add(record);
    (side ? b : a).push(run);
  }
  for (const [i,x] of a.entries()) {
    const y=b[i];
    const metric=(map)=>({a:map(x),b:map(y),ratio:map(y)/map(x),difference:map(y)-map(x)});
    pairs.push({order:i%2?"BA":"AB",startMs:metric(r=>r.metrics.startMs),
      motionMs:metric(r=>r.metrics.motionMs),wallMs:metric(r=>r.metrics.wallMs),
      rate:[x.rate,y.rate],hud:trajectory([x],[y])});
  }
  const metrics={};
  for (const key of Object.keys(a[0].metrics))
    metrics[key]=compareMetric(a.map((r,i)=>[r.metrics[key],b[i].metrics[key]]));
  return {engines,signature:a[0].signature,pairs,balanced:a.length%2===0,metrics,
    rate:[a,b].map(group=>describe(group.map(r=>r.rate))),hud:trajectory(a,b)};
}

if (import.meta.main) {
  const paths=process.argv.slice(2);
  const check=paths[0]==="--check-reference";
  if (check) paths.shift();
  if (!paths.length) throw Error("Supply a fixed A01 report");
  const reports=paths.map(p=>JSON.parse(readFileSync(p,"utf8")));
  const result=check ? reports.map(checkTrackMania) : compareTrackMania(reports);
  console.log(JSON.stringify(result,null,2));
  if (check && result.some(r=>r.changed)) process.exitCode=1;
}
