// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {checkTrackMania,compareBuilds,compareDirectCalls,compareFunctionBodies,compareInternalAbi,compareOpenings,comparePolicies,comparePromotionBuilds,compareSelection,
  compareStartup,compareTrackMania,compareTrackManiaViews} from "./compare-trackmania.mjs";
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
    engine:{mode,sha256:(mode==="tier0"?"0":"1").repeat(64)},sha256:"2".repeat(64),systemConfigSha256:"3".repeat(64),
    probe:{resources:764,resourceBytes:488555492,systemConfigRead:true,promotions:mode==="promote"},
    inputs:{driveMs:300000,roundtrip:true,fixed:true,presentKeys:true,openings:1,steer:true},
    drive:{frames:161,elapsedMs:160*gap,steeringFrames:inputs.map(s=>s.frame),inputs,
      steeringTicks:inputs.map(s=>99+s.frame),width:1264,height:805,simulation:{...driveSimulation(samples,false),phaseMs:2,adjustment:0}}};
}

test("repeated A01 starts compare two compiler builds under a fixed policy",()=>{
  const reports=openingReports();
  for (const row of reports) {
    row.engine.sha256=(row.engine.mode==="promote"?"a":"b").repeat(64);
    row.engine.mode="auto-indirect-share";
    row.probe.promotions="auto";
  }
  const compare=rows=>compareOpenings(rows,{builds:true});
  const {launches,pairs:[pair],mode,builds}=compare(reports);
  assert.equal(mode,"auto-indirect-share");
  assert.equal(builds.A,"a".repeat(64));
  assert.equal(builds.B,"b".repeat(64));
  assert.deepEqual(launches.map(r=>r.sha256),[builds.A,builds.B,builds.B,builds.A]);
  assert.equal(pair.wins,2);
  assert.equal(pair.metrics.firstWallMs.a.median,101.5*160);
  assert.equal(pair.metrics.laterWallMs.b.median,193*160);
  assert.throws(()=>compare([reports[0],reports[1],reports[3],reports[2]]),/Expected/);
  assert.throws(()=>compare([...reports,...reports]),/Duplicate/);
  reports[2].engine.mode="auto";
  assert.throws(()=>compare(reports),/Expected/);
  reports[1].engine.sha256=builds.A;
  assert.throws(()=>compare(reports),/distinct/);
});

function openingReports() {
  const ref=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  const reports=["promote","auto","auto","promote"].map((mode,i)=>{
    const report=fixture(mode,100);
    report.sha256=ref.executable;
    report.systemConfigSha256=ref.settings;
    report.probe.promotions=mode==="auto"?"auto":true;
    report.inputs.openings=3;
    report.inputs.notices=false;
    report.openings=[0,1,2].map(n=>{
      const shift=n*80000;
      const gap=100+(mode==="auto"?-20:0)+n*10+i;
      const {drive:d}=fixture(mode,gap);
      const samples=d.simulation.samples;
      for (const [j,s] of samples.entries()) {
        s.speed=ref.speed[j];
        s.distance=ref.distance[j];
        s.tick+=n*400;
      }
      d.steeringTicks=d.inputs.map(({frame})=>samples[frame-1].tick);
      d.accepted=d.inputs.map(({frame})=>samples[frame-1].presented-42);
      report.drive=structuredClone(d);
      return {start:80000+shift,accelerating:90000+shift,drive:100000+shift,...d};
    });
    for (const key of ["leave","pause","returned","home","quit"]) report.stages[key]+=180000;
    return report;
  });
  return reports;
}

test("repeated starts retain one observation per browser and recheck every HUD and input",()=>{
  const reports=openingReports();
  const {launches,pairs:[pair]}=compareOpenings(reports);
  assert.equal(launches.length,4);
  assert.equal(pair.wins,2);
  assert.equal(pair.byOrder.forward.count,1);
  assert.equal(pair.byOrder.reverse.count,1);
  assert.equal(launches[0].metrics.p90Ms,120);
  assert.equal(launches[0].metrics.inputFrameP90Ms,42);
  assert.equal(launches[0].metrics.laterWallMs,230*160);
  assert.equal(launches[0].rate,40/110);
  assert.equal(launches[0].rates.length,3);
  assert.throws(()=>compareOpenings(reports.slice(0,2)),/AB BA/);
  assert.throws(()=>compareTrackMania(reports),/one fixed/);
  const reject=(edit,reason)=>{
    const bad=structuredClone(reports);
    edit(bad[1],bad[1].openings[1]);
    assert.throws(()=>compareOpenings(bad),reason);
  };
  reject((r,o)=>o.simulation.samples[100].speed++,/HUD/);
  reject((r,o)=>o.accepted[0]=0,/outside its tick/);
  reject((r,o)=>delete o.accepted,/missing steering/);
  reject((r,o)=>o.start=r.stages.drive+1,/overlapping/);
  reject((r,o)=>o.drive=r.stages.drive,/unordered/);
  reject(r=>r.openings[1]=r.openings[0],/reused/);
  reject(r=>r.inputs.openings--,/repeated starts/);
  reject(r=>r.installedLoops=[],/notices/);
  reject(r=>r.history={},/fresh/);
  reject(r=>r.engine.sha256="9".repeat(64),/configuration/);
  reject(r=>r.drive.steeringTicks[1]++,/last drive/);
  reject(r=>r.stages.drive++,/first-start/);
  reject(r=>r.detailed=true,/untraced/);
});

test("startup squares use one game and build, verified inputs and round-local differences",()=>{
  const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  const modes=["worker","promote","reuse-profile","reuse-tier1","reuse-tier2"];
  const rows=Array.from({length:25},(_,i)=>{
    const round=Math.floor(i/5),k=(round+[0,1,4,2,3][i%5])%5;
    const mode=modes[k],report=fixture(mode,200+round*7-k);
    report.sha256=reference.executable;
    report.systemConfigSha256=reference.settings;
    report.probe.promotions=mode!=="worker";
    if (mode.startsWith("reuse-")) Object.assign(report.engine,{seed:"6".repeat(64),studySha256:"7".repeat(64)});
    for (const [j,sample] of report.drive.simulation.samples.entries()) {
      sample.speed=reference.speed[j];
      sample.distance=reference.distance[j];
    }
    return report;
  });
  const result=compareStartup(rows);
  assert.equal(result.rounds,5);
  assert.equal(result.predecessorsBalanced,false);
  assert.equal(result.pairs[2].metrics.wallMs.difference.median,-160);
  assert.equal(result.pairs[5].metrics.wallMs.winsB,5);
  assert.throws(()=>compareStartup(rows.slice(0,20)),/whole five/);
  assert.throws(()=>compareStartup([...rows,...rows]),/Expected|Duplicate/);
  rows[8].engine.sha256="9".repeat(64);
  assert.throws(()=>compareStartup(rows),/configuration/);
});

test("A01 build comparisons hold the policy fixed across three and four arms",()=>{
  const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  for (const orders of [["012","120","201","210","021","102"],["0132","1203","2310","3021"]]) {
    const n=orders[0].length;
    const rows=orders.flatMap((order,round)=>[...order].map(d=>{
      const report=fixture("worker",202+round*5-Number(d));
      report.engine.sha256=d.repeat(64);
      report.sha256=reference.executable;
      report.systemConfigSha256=reference.settings;
      for (const [k,s] of report.drive.simulation.samples.entries()) {
        s.speed=reference.speed[k];
        s.distance=reference.distance[k];
      }
      return report;
    }));
    const {predecessorsBalanced,mode,builds,pairs}=compareBuilds(rows,n);
    assert(predecessorsBalanced);
    assert.equal(mode,"worker");
    assert.equal(builds.C,"2".repeat(64));
    assert.equal(pairs.length,n*(n-1)/2);
    for (const {from,to,metrics,byOrder} of pairs) {
      assert.equal(metrics.wallMs.difference.median,160*(from.charCodeAt(0)-to.charCodeAt(0)));
      assert.equal(byOrder.forward.count,orders.length/2);
      assert.equal(byOrder.reverse.count,orders.length/2);
    }
    assert.throws(()=>compareBuilds(rows.slice(n),n),/balanced/);
    assert.throws(()=>compareBuilds([...rows,...rows],n),/Duplicate/);
    const changed=structuredClone(rows);
    changed[n].engine.mode="loop";
    changed[n].probe.promotions="loop";
    assert.throws(()=>compareBuilds(changed,n),/Expected/);
    rows.at(-1).engine.sha256="9".repeat(64);
    assert.throws(()=>compareBuilds(rows,n),/Expected/);
    rows[1].engine.sha256=rows[0].engine.sha256;
    assert.throws(()=>compareBuilds(rows,n),/distinct/);
  }
});

function policySquare(modes,builds) {
  const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  const orders=modes.length===6 ? ["015243","120354","231405","342510","453021","504132"] :
    modes.length===4 ? ["0132","1203","2310","3021"] : ["012","120","201","210","021","102"];
  return orders.flatMap((order,round)=>[...order].map(d=>{
    const mode=modes[d],report=fixture(mode,210+round*7-Number(d));
    if (builds) report.engine.sha256=builds[d].repeat(64);
    report.sha256=reference.executable;
    report.systemConfigSha256=reference.settings;
    report.probe.promotions=mode==="worker"?false:mode==="promote"?true:mode;
    report.installedLoops=[];
    for (const [k,s] of report.drive.simulation.samples.entries()) {
      s.speed=reference.speed[k];
      s.distance=reference.distance[k];
    }
    return report;
  }));
}

test("direct call comparisons require one unchanged auto control and balanced fresh runs",()=>{
  const modes=["auto","auto-call","auto-return","auto-values"];
  const rows=policySquare(modes,"1234");
  for(const r of rows) {
    r.probe.promotions="auto";
    if(r.engine.mode!=="auto")r.engine.autoSha256=rows[0].engine.sha256;
  }
  const {rounds,pairs,predecessorsBalanced}=compareDirectCalls(rows);
  assert.equal(rounds,4);
  assert.equal(predecessorsBalanced,true);
  assert.equal(pairs.length,6);
  for(const [i,p] of pairs.slice(0,3).entries()) {
    assert.deepEqual([p.from,p.to,p.wins],[modes[i],modes[i+1],4]);
    assert.equal(p.byOrder.forward.count,2);
    assert.equal(p.byOrder.reverse.count,2);
  }
  assert.throws(()=>compareDirectCalls(rows.slice(0,12)),/four-round/);
  assert.throws(()=>compareDirectCalls(rows.toReversed()),/automatic build|Expected/);
  const last=rows.at(-1);
  last.history={};
  assert.throws(()=>compareDirectCalls(rows),/fresh/);
  delete last.history;
  last.engine.autoSha256="f".repeat(64);
  assert.throws(()=>compareDirectCalls(rows),/automatic build/);
});

test("function body runs keep the four configurations and original auto build paired",()=>{
  const modes=["auto","auto-adaptive-share","auto-inline-share","auto-sparse-share"];
  const rows=policySquare(modes,"1234");
  for (const r of rows) {
    r.probe.promotions="auto";
    if (r.engine.mode!=="auto") r.engine.autoSha256=rows[0].engine.sha256;
  }
  const {pairs,rounds,predecessorsBalanced}=compareFunctionBodies(rows);
  assert.equal(rounds,4);
  assert(predecessorsBalanced);
  assert.equal(pairs.length,6);
  for (const [i,p] of pairs.entries()) {
    if (i<3) assert.deepEqual([p.from,p.to],[modes[i],modes[i+1]]);
    assert.equal(p.wins,4);
    assert.equal(p.byOrder.forward.count,2);
    assert.equal(p.byOrder.reverse.count,2);
  }
  assert.throws(()=>compareFunctionBodies(rows.slice(4)),/four-round/);
  for (const change of [r=>r.history={},r=>r.engine.mode="auto-inline",
    r=>r.engine.autoSha256="f".repeat(64),r=>r.detailed=true]) {
    const mixed=structuredClone(rows);
    change(mixed.at(-1));
    assert.throws(()=>compareFunctionBodies(mixed),/fresh|Expected|untraced/);
  }
});

test("internal ABIs separate admission, return, value transport and shared body effects",()=>{
  const modes=["auto","auto-priced-call","auto-priced-return",
    "auto-adaptive","auto-adaptive-share","auto-priced-return-share"];
  const rows=policySquare(modes,"123456");
  for (const r of rows) {
    r.probe.promotions="auto";
    if(r.engine.mode!=="auto") r.engine.autoSha256=rows[0].engine.sha256;
  }
  const {rounds,pairs,predecessorsBalanced}=compareInternalAbi(rows);
  assert.equal(rounds,6);
  assert(predecessorsBalanced);
  for(const p of pairs) {
    assert.equal(p.byOrder.forward.count,3);
    assert.equal(p.byOrder.reverse.count,3);
    assert.equal(p.wins,p.from===modes[5]?0:6);
    assert.equal(p.metrics.p90Ms.difference.median,modes.indexOf(p.from)-modes.indexOf(p.to));
  }
  for (const [i,j] of [[0,4],[2,3],[3,4],[2,5],[5,4]])
    assert(pairs.some(p=>p.from===modes[i] && p.to===modes[j]));
  assert.throws(()=>compareInternalAbi(rows.slice(6)),/six-round/);
  const swapped=rows.slice();
  [swapped[2],swapped[4]]=[swapped[4],swapped[2]];
  assert.throws(()=>compareInternalAbi(swapped),/Expected/);
  for(const change of [r=>r.history={},r=>r.engine.autoSha256="a".repeat(64),
    r=>r.engine.sha256=rows[1].engine.sha256,r=>r.engine.mode="auto-call"]) {
    const mixed=structuredClone(rows);
    change(mixed.at(-1));
    assert.throws(()=>compareInternalAbi(mixed),/fresh|Expected/);
  }
});

test("automatic selection uses a page control on the same build and keeps all installation misses",()=>{
  const modes=["worker","promote","paths","auto"];
  const rows=policySquare(modes);
  const result=compareSelection(rows);
  assert.equal(result.predecessorsBalanced,true);
  assert.equal(result.rounds,4);
  const [primary]=result.pairs;
  assert.deepEqual([primary.from,primary.to,primary.wins],["promote","auto",4]);
  assert.equal(primary.metrics.wallMs.difference.median,-320);
  assert.equal(primary.byOrder.forward.count,2);
  assert.equal(primary.byOrder.reverse.count,2);
  assert.throws(()=>compareSelection(rows.slice(0,12)),/four-round/);
  assert.throws(()=>compareSelection(rows.toReversed()),/Expected/);
  assert.throws(()=>compareSelection(policySquare(modes,"1112")),/configuration/);
  rows[2].probe.promotions=true;
  assert.throws(()=>compareSelection(rows),/policy/);
});

test("a promotion change has a same-build worker and a same-policy paths control",()=>{
  const rows=policySquare(["worker","paths","paths"],"121");
  const {pairs,predecessorsBalanced}=comparePromotionBuilds(rows);
  assert(predecessorsBalanced);
  assert.deepEqual(pairs.map(p=>[p.from,p.to,p.metrics.wallMs.difference.median,p.wins]),
    [["worker","previous",-160,6],["worker","candidate",-320,6],["previous","candidate",-160,6]]);
  assert.throws(()=>comparePromotionBuilds(rows.slice(0,9)),/six-round/);
  assert.throws(()=>comparePromotionBuilds(policySquare(["worker","paths","paths"],"123")),/one build/);
  assert.throws(()=>comparePromotionBuilds(policySquare(["worker","paths","paths"],"111")),/another/);
  assert.throws(()=>comparePromotionBuilds(policySquare(["worker","loop","paths"],"121")),/Expected/);
  [rows[3],rows[4]]=[rows[4],rows[3]];
  assert.throws(()=>comparePromotionBuilds(rows),/Expected/);
});

test("policy comparisons include missing installations and keep both launch orders",()=>{
  const rows=policySquare(["worker","loop","paths"]);
  const result=comparePolicies(rows),pair=result.pairs[1];
  assert(result.predecessorsBalanced);
  assert.equal(result.rounds,6);
  assert.equal(pair.from,"worker");
  assert.equal(pair.to,"paths");
  assert.equal(pair.metrics.wallMs.difference.median,-320);
  assert.equal(pair.wins,6);
  assert.equal(pair.byOrder.forward.count,3);
  assert.equal(pair.byOrder.reverse.count,3);
  assert(pair.byOrder.forward.median>0 && pair.byOrder.reverse.median>0);
  assert.throws(()=>comparePolicies(rows.slice(0,9)),/whole six/);
  assert.throws(()=>comparePolicies(rows.toReversed()),/Expected/);
  assert.throws(()=>comparePolicies([...rows,...rows]),/Duplicate/);
  rows[8].engine.sha256="8".repeat(64);
  assert.throws(()=>comparePolicies(rows),/configuration/);
  rows[8].engine.sha256=rows[0].engine.sha256;
  rows[5].detailed=true;
  assert.throws(()=>comparePolicies(rows),/untraced/);
  rows[5].detailed=false;
  ++rows[1].drive.simulation.samples[117].speed;
  assert.throws(()=>comparePolicies(rows),/HUD/);
});

test("startup comparisons reject training, changing seeds and switched instrumentation",()=>{
  function run(mode,gap) {
    const r=fixture(mode,gap);
    r.probe.promotions=true;
    r.engine.seed="5".repeat(64);
    r.engine.studySha256="7".repeat(64);
    return r;
  }
  const a=run("reuse-profile",125), b=run("reuse-tier2",120);
  assert.equal(compareTrackMania([a,b]).engines[0].seed,a.engine.seed);
  assert.throws(()=>compareTrackMania([a,run("learn",100)]),/training/);
  const next=run("reuse-tier2",118);
  next.engine.studySha256="9".repeat(64);
  assert.throws(()=>compareTrackMania([a,b,next,run("reuse-profile",129)]),/stable builds/);
  b.engine.seed="6".repeat(64);
  assert.throws(()=>compareTrackMania([a,b]),/same frozen seed/);
  delete b.engine.seed;
  assert.throws(()=>compareTrackMania([a,b]),/needs a frozen startup seed/);
});

test("A01 pairs use launch order, recompute frame times and separate within-build drift",()=>{
  const reports=[fixture("tier0",400),fixture("worker",200),fixture("worker",240),fixture("tier0",300)];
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

test("A01 measures successful key delivery through the next canvas copy and the exit tail",()=>{
  const a=fixture("worker",300),b=fixture("promote",200);
  for (const r of [a,b]) r.drive.accepted=r.drive.inputs.map(({frame},i)=>
    r.drive.simulation.samples[frame-1].presented-(r===a?20:10)-i);
  const {metrics}=compareTrackMania([a,b]);
  assert.equal(metrics.inputFrameMs.a.median,24.5);
  assert.equal(metrics.inputFrameP90Ms.b.median,18);
  assert.equal(metrics.inputFrameMs.difference.median,-10);
  assert.equal(metrics.exitMs.a.median,40000);
  b.drive.accepted[2]=0;
  assert.throws(()=>compareTrackMania([a,b]),/outside its tick/);
  b.drive.accepted.pop();
  assert.throws(()=>compareTrackMania([a,b]),/incomplete input/);
  delete b.drive.accepted;
  assert.equal(compareTrackMania([a,b]).metrics.inputFrameMs,undefined);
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

test("the packaged desktop omits the policy even if an explicit policy would do the same work",()=>{
  const page=fixture("full",300),desktop=fixture("desktop",295);
  page.probe.promotions=true;
  delete desktop.probe.promotions;
  assert.deepEqual(compareTrackMania([page,desktop]).engines.map(e=>e.mode),["full","desktop"]);
  for (const forced of [false,true,"auto"]) {
    desktop.probe.promotions=forced;
    assert.throws(()=>compareTrackMania([page,desktop]),/verified CPU policy/);
  }
});

test("an A01 report distinguishes private promotion policies on the same build",()=>{
  for(const mode of ["loop","paths"]) {
    const baseline=fixture("worker",300),candidate=fixture(mode,295);
    for (const other of [false,true,mode==="paths"?"loop":"paths"]) {
      candidate.probe.promotions=other;
      assert.throws(()=>compareTrackMania([baseline,candidate]),/verified CPU policy/);
    }
    candidate.probe.promotions=mode;
    assert.equal(compareTrackMania([baseline,candidate]).pairs.length,1);
  }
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
    const reports=[fixture("tier0",400),fixture("worker",300)];
    change(reports[1]);
    assert.throws(()=>compareTrackMania(reports),/Run 2|changed in run 2/,String(change));
  }
});

test("A01 views compare all binary32 words independently of rounded HUD readings",()=>{
  const a=fixture("tier0",200),b=fixture("worker",400);
  for (const report of [a,b]) {
    report.views=true;
    for (const [i,s] of report.drive.simulation.samples.entries()) {
      const matrix=new Float32Array(16);
      for (const j of [0,5,10,15]) matrix[j]=1;
      matrix[12]=i;
      s.view={draws:15,perspective:8,count:6,next:2,bits:[...new Uint32Array(matrix.buffer)]};
    }
  }
  assert.throws(()=>compareTrackMania([a,b]),/untraced/);
  assert.throws(()=>compareTrackManiaViews([a,a]),/Duplicate/);
  b.detailed=true;
  const view=b.drive.simulation.samples[5].view;
  assert.equal(compareTrackManiaViews([a,b])[0].changed,0);
  view.bits[1]=0x80000000;
  ++view.bits[0];
  const [record]=compareTrackManiaViews([a,b]);
  assert.equal(record.changed,1);
  assert.equal(record.words,2);
  assert.equal(record.hud.distance.changed,0);
  assert.deepEqual(record.first,{timeMs:1800,element:0,a:0x3f800000,b:0x3f800001});
  view.bits[0]=0x7fc00000;
  assert.throws(()=>compareTrackManiaViews([a,b]),/nonfinite view at 1800 ms/);
  view.next=view.count;
  assert.throws(()=>compareTrackManiaViews([a,b]),/no unique view/);
  for (const s of b.drive.simulation.samples) s.view=a.drive.simulation.samples[0].view;
  assert.throws(()=>compareTrackManiaViews([a,b]),/stationary/);
});

test("an A01 diagnostic capture detects one-bit view changes against the recorded drive",()=>{
  const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));
  const report=fixture("worker",240);
  report.sha256=reference.executable;
  report.systemConfigSha256=reference.settings;
  report.views=true;
  report.detailed=true;
  const samples=report.drive.simulation.samples;
  for (const [i,sample] of samples.entries()) {
    sample.speed=reference.speed[i];
    sample.distance=reference.distance[i];
    sample.view={draws:12,perspective:9,count:8,next:1,bits:reference.views[i].slice()};
  }
  assert.deepEqual(checkTrackMania(report).views,{changed:0,words:0});
  const bits=samples[16].view.bits;
  bits[3]=0x80000000;
  ++bits[12];
  const result=checkTrackMania(report);
  assert.equal(result.changed,0);
  assert.deepEqual(result.views,{changed:1,words:2,first:{timeMs:2240,element:3,a:0,b:0x80000000}});
  delete samples[21].view;
  assert.throws(()=>checkTrackMania(report),/no unique view/);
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
  const traced={...report,detailed:true};
  assert.deepEqual(checkTrackMania(traced),checkTrackMania(report));
  assert.throws(()=>compareTrackMania([traced,fixture("tier0",400)]),/untraced/);
  assert.throws(()=>checkTrackMania({...traced,detailed:undefined}),/explicit trace/);
  samples[16].speed++;
  samples[16].distance--;
  samples[32].distance++;
  const {changed,first}=checkTrackMania(report);
  assert.equal(changed,2);
  assert.deepEqual(checkTrackMania(traced),checkTrackMania(report));
  assert.deepEqual(first,{timeMs:2240,expected:{speed:113,distance:38},actual:{speed:114,distance:37}});
  assert.throws(()=>checkTrackMania({...report,systemConfigSha256:"4".repeat(64)}),/recorded A01/);
  assert.throws(()=>checkTrackMania({...report,sha256:"5".repeat(64)}),/recorded A01/);
  samples[100].tick++;
  assert.throws(()=>checkTrackMania(report),/simulation/);
});

test("A01 automatic replay isolates selection records from code packs and fresh starts",()=>{
  const training=fixture("auto",276),report=fixture("auto",170);
  training.probe.promotions=report.probe.promotions="auto";
  training.history={profiles:2,modules:0,choicePages:2,packs:0,packBytes:0};
  report.history={...training.history,training};
  const cold=fixture("auto",162);
  cold.probe.promotions="auto";
  const other=fixture("profile",172),seed=fixture("profile",278);
  other.probe.promotions=seed.probe.promotions=true;
  seed.history={profiles:4,modules:0,packs:0,packBytes:0};
  other.history={...seed.history,training:seed};
  assert.equal(compareTrackMania([report,other]).signature.training,training.engine.sha256);
  assert.throws(()=>compareSelection(Array(16).fill(report)),/fresh profiles/);
  for(const change of [
    r=>r.history.choicePages--,r=>r.history.training=cold,r=>r.history.training=seed,
    r=>r.history.modules++,r=>r.history.training.history.choicePages=0,
    r=>r.history.training.engine.sha256="7".repeat(64),r=>r.history.packs++,
  ]) {
    const broken=structuredClone(report);
    change(broken);
    assert.throws(()=>compareTrackMania([broken,other]),/Run 1/);
  }
});

test("A01 replays need the same training build, recorded profiles and isolated pack use",()=>{
  function trained(packed,gap) {
    const training=fixture("profile",gap+100);
    const report=fixture(packed?"profile-aot":"profile",gap);
    training.probe.promotions=report.probe.promotions=true;
    training.history={profiles:17,modules:0,packs:0,packBytes:0};
    report.history={...training.history,training};
    if (packed) {
      report.engine.sha256="4".repeat(64);
      Object.assign(report.history,{packs:2,packBytes:5930});
    }
    return report;
  }
  const a=trained(false,160),b=trained(true,164);
  const result=compareTrackMania([a,b]);
  assert.equal(result.signature.training,a.engine.sha256);
  assert.equal(result.metrics.wallMs.a.median,160*160);
  assert.equal(result.metrics.wallMs.b.median,160*164);
  for(const change of [
    r=>delete r.history.training, r=>r.history.modules++,r=>r.history.profiles=0,
    r=>r.history.packs=0,r=>r.history.packBytes=-1,r=>r.history.training.history.packs++,
    r=>r.history.training.history.modules++,r=>r.history.training.drive=r.drive,
    r=>r.history.training.engine.sha256="9".repeat(64),r=>r.history.training.engine.sha256=r.engine.sha256,
    r=>r.history.training.systemConfigSha256="6".repeat(64),r=>r.history.training.ok=false,
    r=>r.history.training.history.training=structuredClone(a),
  ]) {
    const broken=structuredClone(b);
    change(broken);
    assert.throws(()=>compareTrackMania([a,broken]),/Run 2|changed in run 2/,String(change));
  }
  assert.throws(()=>compareTrackMania([fixture("promote",166),b]),/changed in run 2/);
  assert.throws(()=>compareTrackMania([a.history.training,b]),/completed training/);
});
