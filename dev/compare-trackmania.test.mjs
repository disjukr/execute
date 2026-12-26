// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {checkTrackMania,compareTrackMania} from "./compare-trackmania.mjs";
import {driveSimulation} from "./trackmania-clock.mjs";
import {fixedInputs} from "./trackmania-solo.mjs";

function fixture(mode,gap) {
  const samples=Array.from({length:161},(_,i)=>({
    timeMs:1600+40*i,tick:100+i,speed:100+i,distance:20+i,presented:1000+gap*i,
  }));
  const stages=Object.fromEntries(["offline","profile","menu","solo","white","ready","opponents",
    "start","accelerating","drive","leave","pause","returned","home","quit"]
    .map((stage,i)=>[stage,10000*(i+1)+(i>=10?gap*160:0)]));
  const inputs=fixedInputs();
  return {target:"tm",ok:true,noOpponent:true,status:"Exit code 0",detailed:false,stages,d3d9FrameBudgetMs:40,
    engine:{mode,sha256:(mode==="kwemu"?"0":"1").repeat(64)},sha256:"2".repeat(64),systemConfigSha256:"3".repeat(64),
    probe:{resources:764,resourceBytes:488555492,systemConfigRead:true,promotions:mode==="promote"},
    inputs:{driveMs:300000,roundtrip:true,fixed:true,presentKeys:true,openings:1,steer:true},
    drive:{frames:161,elapsedMs:160*gap,steeringFrames:inputs.map(s=>s.frame),inputs,
      steeringTicks:inputs.map(s=>99+s.frame),width:1264,height:805,simulation:{...driveSimulation(samples,false),phaseMs:2,adjustment:0}}};
}

test("A01 pairs use launch order, recompute frame times and separate within-build drift",()=>{
  const reports=[fixture("kwemu",400),fixture("worker",200),fixture("worker",240),fixture("kwemu",300)];
  reports[1].drive.simulation.samples[20].distance++;
  for (const r of reports.slice(1,3)) r.drive.simulation.samples[50].speed-=2;
  const {metrics,hud,balanced,pairs}=compareTrackMania(reports);
  assert.equal(balanced,true);
  assert.deepEqual(pairs.map(p=>p.order),["AB","BA"]);
  assert.deepEqual(pairs.map(p=>p.wallMs.ratio),[0.5,0.8]);
  assert.equal(metrics.wallMs.ratio.median,0.65);
  assert.equal(metrics.wallMs.winsB,2);
  assert.deepEqual(metrics.p90Ms.a,{median:350,mad:50});
  assert.equal(hud.speed.disjoint,1);
  assert.deepEqual(hud.speed.firstDisjoint,{timeMs:3600,a:[150,150],b:[148,148]});
  assert.equal(hud.distance.changed,1);
  assert.equal(hud.distance.spreadB,1);
  assert.equal(hud.distance.disjoint,0);
  assert.equal(pairs[0].hud.distance.first.timeMs,2400);
  assert.equal(pairs[1].hud.distance.changed,0);
});

test("an A01 comparison keeps automatic promotions separate and rejects reused reports",()=>{
  const a=fixture("worker",400),b=fixture("promote",300),c=fixture("promote",200);
  assert.equal(compareTrackMania([a,b]).balanced,false);
  assert.throws(()=>compareTrackMania([a,b,c]),/complete/);
  assert.throws(()=>compareTrackMania([a,b,a,c]),/alternating/);
  assert.throws(()=>compareTrackMania([a,b,structuredClone(b),a]),/Duplicate/);
  assert.throws(()=>compareTrackMania([b,c]),/two different/);
  c.engine.sha256="4".repeat(64);
  assert.throws(()=>compareTrackMania([a,b,c,a]),/stable builds/);
});

test("mismatched CPU policy, settings, timing, state and controls invalidate a pair",()=>{
  for (const change of [
    r=>r.noOpponent=false,r=>r.detailed=true,r=>r.probe.promotions=true,r=>r.inputs.fixed=false,
    r=>r.sha256="f".repeat(64),r=>r.systemConfigSha256="e".repeat(64),
    r=>r.probe.systemConfigRead=false,r=>r.probe.resources--,r=>r.d3d9FrameBudgetMs++,
    r=>r.drive.inputs[2].key=39,r=>r.drive.inputs[1].timeMs++,r=>r.drive.steeringFrames.pop(),
    r=>r.drive.simulation.samples[8].tick++,r=>r.drive.simulation.samples[7].distance=null,
    r=>r.drive.simulation.samples[160].presented++,r=>r.drive.simulation.samples.pop(),
    r=>r.drive.simulation.stalled=true,r=>r.drive.simulation.rate*=2,
    r=>r.drive.simulation.phaseMs=0,r=>delete r.drive.simulation.phaseMs,r=>r.drive.simulation.adjustment=10,
    r=>r.drive.steeringTicks[2]++,r=>r.inputs.presentKeys=false,r=>r.stages.quit=0,r=>r.drive.elapsedMs--,r=>r.drive.width--,
  ]) {
    const reports=[fixture("kwemu",400),fixture("worker",300)];
    change(reports[1]);
    assert.throws(()=>compareTrackMania(reports),/Run 2|changed in run 2/,String(change));
  }
});

test("a single A01 round trip can catch a transient HUD change without a second runtime",()=>{
  const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  const report=fixture("worker",240);
  report.sha256=reference.executable;
  report.systemConfigSha256=reference.settings;
  const samples=report.drive.simulation.samples;
  for (const [i,sample] of samples.entries()) {
    sample.speed=reference.speed[i];
    sample.distance=reference.distance[i];
  }
  assert.deepEqual(checkTrackMania(report),{cpu:{mode:"worker",sha256:report.engine.sha256},
    samples:161,changed:0});
  samples[16].speed++;
  samples[16].distance--;
  samples[32].distance++;
  const {changed,first}=checkTrackMania(report);
  assert.equal(changed,2);
  assert.deepEqual(first,{timeMs:2240,expected:{speed:113,distance:38},actual:{speed:114,distance:37}});
  assert.throws(()=>checkTrackMania({...report,systemConfigSha256:"4".repeat(64)}),/recorded A01/);
  assert.throws(()=>checkTrackMania({...report,sha256:"5".repeat(64)}),/recorded A01/);
  samples[100].tick++;
  assert.throws(()=>checkTrackMania(report),/simulation/);
});
