// SPDX-License-Identifier: MIT
// Compare independent, uninstrumented round trips in actual launch order.
import {readFileSync} from "node:fs";
import {isDeepStrictEqual} from "node:util";
import {cpuModes,launchOrder,promotionPolicy} from "./bench-cpu.mjs";
import {driveSimulation} from "./trackmania-clock.mjs";
import {fixedInputs,frameGaps} from "./trackmania-solo.mjs";

const digest=/^[0-9a-f]{64}$/;

function verify(report,index,purpose="timing",learning=false) {
  const views=purpose==="views";
  const {target,engine,probe,inputs,drive,stages}=report;
  const check=(condition,message)=>{
    if (!condition) throw Error("Run "+(index+1)+" "+message);
  };
  check(target==="tm" && report.ok===true && report.status==="Exit code 0" &&
    !report.engineError && !report.driveError,"must be a successful TrackMania exit");
  if (views) check(report.views===true,"needs --tm-views");
  else if (purpose==="reference") check(typeof report.detailed==="boolean" && !report.views,
    "needs an explicit trace setting and no camera observations");
  else check(report.detailed===false && !report.views,"must be untraced");
  check(cpuModes.includes(engine?.mode) && digest.test(engine.sha256) &&
    probe && probe.promotions===promotionPolicy(engine.mode),"has no verified CPU policy");
  check(digest.test(report.sha256) && digest.test(report.systemConfigSha256) &&
    probe.systemConfigRead===true && probe.resources===764 && probe.resourceBytes===488555492,
    "has incomplete game or SystemConfig data");
  check(report.noOpponent===true && inputs?.roundtrip===true && inputs.fixed===true && inputs.presentKeys===true &&
    inputs.openings===(purpose==="series"?report.openings.length:1) &&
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
  if (!views) check(samples.every(sample=>!sample.view),"contains diagnostic view samples");
  const sim=driveSimulation(samples,stalled);
  check(sim.stopped===-1 && sim.wallMs>0 && sim.wallMs<stages.leave-stages.drive &&
    sim.wallMs===drive.elapsedMs && sim.rate===drive.simulation.rate,
    "has an interrupted or inconsistent simulation");
  check(isDeepStrictEqual(drive.steeringTicks,drive.inputs.map(s=>samples[s.frame-1].tick)),
    "has unverified steering ticks");
  const {medianMs,p90Ms,worstMs}=frameGaps(samples.map(s=>s.presented));
  const signature={executable:report.sha256,settings:report.systemConfigSha256,
    fonts:report.localFonts,compiler:report.localCompiler,inputs};
  const reuse=engine.mode.startsWith("reuse-");
  if (reuse) check(digest.test(engine.seed) && digest.test(engine.studySha256),"needs a frozen startup seed and harness");
  if (engine.mode==="learn") check(purpose==="reference","cannot use training for timings");
  const choices=engine.mode==="auto" && report.history?.choicePages!==undefined;
  const replay=choices || engine.mode==="profile" || engine.mode==="profile-aot";
  if (replay) {
    const h=report.history;
    const packed=engine.mode==="profile-aot";
    check(Number.isSafeInteger(h?.profiles) && h.profiles>0 && h.modules===0,
      "needs recorded profiles and no compiled modules");
    check(choices ? h.choicePages===h.profiles : h.choicePages===undefined,
      "has a different selection profile");
    check(Number.isSafeInteger(h.packs) && Number.isSafeInteger(h.packBytes) &&
      (packed ? h.packs>0 && h.packBytes>0 : h.packs===0 && h.packBytes===0),"has the wrong AOT pack policy");
    if (learning) {
      check(!packed && h.training===undefined,"needs one training launch with no packs");
    } else {
      check(h.training?.engine?.mode===(choices?"auto":"profile") &&
        (!choices || h.training.history?.choicePages!==undefined),"needs a completed training launch");
      const first=verify(h.training,index,purpose,true);
      check(isDeepStrictEqual(first.signature,signature) && !isDeepStrictEqual(first.samples,samples),
        "has mismatched or reused training data");
      check((first.cpu.sha256===engine.sha256)!==packed,"has an invalid replay build");
      signature.training=first.cpu.sha256;
    }
  } else check(!report.history,"cannot use history during a cold launch");
  const metrics={menuMs:stages.menu,loadMs:stages.ready-stages.white,
    gridMs:stages.start-stages.opponents,startMs:stages.start,motionMs:stages.drive,
    wallMs:sim.wallMs,medianMs,p90Ms,worstMs,exitMs:stages.quit-stages.leave};
  // At each verified steering tick measure from delivery to the
  // following canvas copy. This excludes the scripted input lead
  // and makes no claim about physical display or input latency.
  if (drive.accepted!==undefined) {
    check(Array.isArray(drive.accepted) && drive.accepted.length===drive.inputs.length,
      "has incomplete input times");
    const delays=drive.inputs.map(({frame},i)=>{
      const t=drive.accepted[i];
      check(Number.isFinite(t) && t>=samples[frame-2].presented && t<samples[frame-1].presented,
        "has an input time outside its tick");
      return samples[frame-1].presented-t;
    }).sort((x,y)=>x-y);
    metrics.inputFrameMs=median(delays);
    metrics.inputFrameP90Ms=delays[Math.ceil(delays.length*0.9)-1];
  }
  return {cpu:{mode:engine.mode,sha256:engine.sha256,
    ...(reuse && {seed:engine.seed,studySha256:engine.studySha256})},signature,metrics,samples,rate:sim.rate};
}

// These are the rounded HUD values from two independent JIT runs per
// CPU. Never derive a new expectation from the report being checked.
const reference=JSON.parse(readFileSync(new URL("./fixtures/trackmania-a01.json",import.meta.url)));

export function checkTrackMania(report,index=0) {
  return checkReference(report,index,false);
}

function checkReference(report,index,learning) {
  const run=report.views ? viewRun(report,index,learning) : verify(report,index,"reference",learning);
  return againstReference(report,index,run);
}

function againstReference(report,index,run) {
  const {cpu,signature,samples}=run;
  if (signature.executable!==reference.executable || signature.settings!==reference.settings ||
      !isDeepStrictEqual(report.drive.inputs.map(({frame,key})=>[frame,key]),reference.controls))
    throw Error("Run "+(index+1)+" does not match the recorded A01 game, settings and inputs");
  const result={cpu,samples:samples.length,changed:0};
  if (report.history?.training) {
    const first=checkReference(report.history.training,index,true);
    if (first.changed || first.views?.changed)
      throw Error("Run "+(index+1)+" differs from the reference during training");
  }
  if (report.views) {
    if (reference.views?.length!==samples.length || reference.views.some(bits=>
      !Array.isArray(bits) || bits.length!==16 || !bits.every(v=>(v>>>0)===v)))
      throw Error("Incomplete A01 view reference");
    result.views=diffViews(reference.views,run);
  }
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

// Compare the actual binary32 words submitted for perspective geometry.
// A constant transform gives no evidence about the car's movement.
function viewBits({view,timeMs},index) {
  const bits=view?.bits;
  if (!Array.isArray(bits) || bits.length!==16 || !bits.every(v=>(v>>>0)===v) ||
      ![view.draws,view.perspective,view.count,view.next].every(Number.isSafeInteger) ||
      view.next<0 || view.count<=view.next || view.count+view.next>view.perspective ||
      view.perspective>view.draws)
    throw Error("Run "+(index+1)+" has no unique view at "+timeMs+" ms");
  if (!new Float32Array(Uint32Array.from(bits).buffer).every(Number.isFinite))
    throw Error("Run "+(index+1)+" has a nonfinite view at "+timeMs+" ms");
  return bits;
}

function viewRun(report,index,learning=false) {
  const run=verify(report,index,"views",learning===true);
  run.bits=run.samples.map(sample=>viewBits(sample,index));
  if (run.bits.every(row=>isDeepStrictEqual(run.bits[0],row)))
    throw Error("Run "+(index+1)+" has a stationary view");
  return run;
}

function diffViews(expected,run) {
  const result={changed:0,words:0};
  for (const [i,row] of run.bits.entries()) {
    let changes=0;
    for (const [j,word] of row.entries()) if (word!==expected[i][j]) {
      ++changes;
      result.first??={timeMs:run.samples[i].timeMs,element:j,a:expected[i][j],b:word};
    }
    if (changes) ++result.changed;
    result.words+=changes;
  }
  return result;
}

export function compareTrackManiaViews(reports) {
  if (reports.length<2) throw Error("Supply at least two view captures");
  const [first,...others]=reports.map((r,i)=>viewRun(r,i));
  return others.map((run,i)=>{
    if (!isDeepStrictEqual(run.signature,first.signature)) throw Error("Game, settings or inputs changed in run "+(i+2));
    if (isDeepStrictEqual(first.samples,run.samples)) throw Error("Duplicate view capture");
    return {a:first.cpu,b:run.cpu,samples:run.samples.length,...diffViews(first.bits,run),
      hud:trajectory([first],[run])};
  });
}

// Five variants in the same order as the puzzle benchmark. Keep pairs
// within a round, including profile vs fresh promotion and each extra
// tier vs its predecessor. An odd square balances positions. A reversed
// second square balances predecessor effects.
export function compareStartup(reports) {
  const modes=["worker","promote","reuse-profile","reuse-tier1","reuse-tier2"];
  const n=modes.length,rounds=reports.length/n;
  if (!rounds || rounds%n) throw Error("Supply whole five-round startup squares in launch order");
  return compareSquare(reports,modes,[[0,1],[1,2],[2,3],[3,4],[1,4],[0,4]]);
}

// All six permutations of the three CPU policies in one immutable
// runtime. Include runs that never installed a path. Eligibility is
// determined by the selected policy and successful drive, not by hits.
export function comparePolicies(reports) {
  const modes=["worker","loop","paths"];
  if (!reports.length || reports.length%(2*modes.length**2))
    throw Error("Supply whole six-round policy squares in launch order");
  return compareSquare(reports,modes,[[0,1],[0,2],[1,2]],true);
}

// Four fresh-start policies on one immutable build. Compare explicit
// page promotion with automatic path selection first, including misses.
export function compareSelection(reports) {
  const modes=["worker","promote","paths","auto"];
  if (!reports.length || reports.length%(modes.length**2))
    throw Error("Supply whole four-round selection squares in launch order");
  if (reports.some(report=>report.history))
    throw Error("Selection squares require fresh profiles");
  return compareSquare(reports,modes,[[1,3],[0,3],[2,3],[0,1],[0,2],[1,2]],true);
}

// The process worker has one injected option. Its original digest
// ties every experimental run to the same unmodified auto control.
export function compareDirectCalls(reports) {
  const modes=["auto","auto-call","auto-return","auto-values"];
  if (!reports.length || reports.length%(modes.length**2))
    throw Error("Supply whole four-round direct-call squares in launch order");
  return callSquare(reports,modes,[[0,1],[1,2],[2,3],[0,2],[0,3],[1,3]]);
}

// Only the adaptive arms select a convention in the worker. Force
// ordinary call and return on the same nomination, delay and version
// policy, and measure each with both layouts where applicable.
export function compareInternalAbi(reports) {
  const modes=["auto","auto-priced-call","auto-priced-return",
    "auto-adaptive","auto-adaptive-share","auto-priced-return-share"];
  if (!reports.length || reports.length%(modes.length**2))
    throw Error("Supply whole six-round internal ABI squares in launch order");
  return callSquare(reports,modes,[
    [0,1],[1,2],[2,3],[3,4],[2,5],[5,4],[0,2],[0,3],[0,4],[0,5],
  ]);
}

// Compare the production policy with the same shared convention on
// either side of inlining, then include the range, stack and GVN passes.
export function compareFunctionBodies(reports) {
  const modes=["auto","auto-adaptive-share","auto-inline-share","auto-sparse-share"];
  if (!reports.length || reports.length%(modes.length**2))
    throw Error("Supply whole four-round function-body squares in launch order");
  return callSquare(reports,modes,[[0,1],[1,2],[2,3],[0,2],[0,3],[1,3]]);
}

function callSquare(reports,modes,pairs) {
  const base=reports[0].engine?.sha256;
  const builds=Object.fromEntries(reports.slice(0,modes.length).map(({engine})=>[engine?.mode,engine?.sha256]));
  if (new Set(Object.values(builds)).size!==modes.length || reports.some(({engine,history})=>
    history || (engine?.mode==="auto" ? engine.sha256 : engine?.autoSha256)!==base))
    throw Error("Direct calls need fresh profiles on the same automatic build");
  return compareSquare(reports,modes,pairs,true,{builds});
}

// Both controls belong to the same round. The worker-only arm must
// use the candidate binary. The other control must run the old binary
// with exactly the same promotion policy as the candidate.
export function comparePromotionBuilds(reports) {
  if (!reports.length || reports.length%18)
    throw Error("Supply whole six-round promotion squares in launch order");
  const policies={worker:"worker",previous:"paths",candidate:"paths"};
  const [worker,previous,candidate]=reports.slice(0,3).map(r=>r.engine?.sha256);
  if (candidate!==worker || previous===candidate)
    throw Error("Expected worker and candidate on one build and previous on another");
  return compareSquare(reports,Object.keys(policies),[[0,1],[0,2],[1,2]],true,
    {policies,builds:{worker,previous,candidate}});
}

// Compare successive changes or a two-factor experiment while keeping
// the CPU policy fixed. The first round identifies the builds. Use the
// puzzle benchmark's order even for four arms (A, B, D, C on round one).
export function compareBuilds(reports,n) {
  if (![3,4].includes(n) || !reports.length || reports.length%(n===3?18:16))
    throw Error("Supply complete, balanced squares of three or four builds in launch order");
  const labels=[..."ABCD"].slice(0,n),builds={};
  const mode=reports[0].engine?.mode;
  for (const [i,label] of launchOrder(labels,0).entries())
    builds[label]=reports[i].engine?.sha256;
  if (new Set(Object.values(builds)).size!==n) throw Error("Expected distinct builds");
  const pairs=labels.flatMap((_,i)=>labels.slice(i+1).map((_,j)=>[i,i+j+1]));
  return compareSquare(reports,labels,pairs,true,{mode,builds});
}

// All starts in one browser share a process, compiled code and caches.
// Verify each start against the fixture, then compare whole launches.
// Menu, restart and countdown time must not enter frame percentiles.
export function checkOpenings(report,index=0) {
  const {openings,inputs,stages}=report;
  const check=(ok,message)=>{
    if (!ok) throw Error("Run "+(index+1)+" "+message);
  };
  check(!report.history && inputs?.notices===false && report.installedLoops===undefined &&
    Array.isArray(openings) && openings.length>=2 && inputs.openings===openings.length,
    "needs fresh repeated starts without installation notices");
  const gaps=[],delays=[],rates=[],samples=[];
  let first,wallMs=0,after=0,tick=-1;
  for (const [i,entry] of openings.entries()) {
    const {start,accelerating,drive:motion,...drive}=entry;
    if (!i) check(start===stages?.start && accelerating===stages.accelerating && motion===stages.drive,
      "has stale first-start times");
    if (i+1===openings.length) check(isDeepStrictEqual(drive,report.drive),"has a stale last drive");
    const part={...report,drive,stages:{...stages,start,accelerating,drive:motion}};
    const run=verify(part,index,"series");
    check(!againstReference(part,index,run).changed,"changed A01 HUD on start "+(i+1));
    check(drive.accepted && start>after && run.samples[0].tick>tick &&
      run.samples[0].presented>=0,"has reused or overlapping starts or missing steering times");
    first??=run;
    after=motion+run.samples.at(-1).presented;
    tick=run.samples.at(-1).tick;
    for (let j=1;j<run.samples.length;j++) gaps.push(run.samples[j].presented-run.samples[j-1].presented);
    for (const [j,{frame}] of drive.inputs.entries()) delays.push(run.samples[frame-1].presented-drive.accepted[j]);
    samples.push(...run.samples);
    wallMs+=run.metrics.wallMs;
    rates.push(run.rate);
  }
  check(stages.leave>after,"has an unfinished last drive");
  gaps.sort((a,b)=>a-b);
  delays.sort((a,b)=>a-b);
  const quantile=(xs,p)=>xs[Math.ceil(p*xs.length)-1];
  const metrics={...first.metrics,wallMs,firstWallMs:first.metrics.wallMs,
    laterWallMs:wallMs-first.metrics.wallMs,otherMs:stages.leave-stages.drive-wallMs,
    medianMs:quantile(gaps,0.5),p90Ms:quantile(gaps,0.9),worstMs:gaps.at(-1),
    inputFrameMs:median(delays),inputFrameP90Ms:quantile(delays,0.9)};
  return {cpu:first.cpu,signature:first.signature,samples,metrics,rate:gaps.length*40/wallMs,rates};
}

export function compareOpenings(reports,{builds=false}={}) {
  if (!reports.length || reports.length%4) throw Error("Supply repeated-start pairs in AB BA order");
  const launches=[];
  // A JIT change needs the same promotion policy on both sides. Pin
  // each build digest to its position in the first pair for all rounds.
  const variants=builds?{mode:reports[0].engine?.mode,
    builds:{A:reports[0].engine?.sha256,B:reports[1].engine?.sha256}}:undefined;
  if (variants && variants.builds.A===variants.builds.B) throw Error("Expected two distinct builds");
  const modes=builds?["A","B"]:["promote","auto"];
  const result=compareSquare(reports,modes,[[0,1]],true,variants,(report,i)=>{
    const {rates,...run}=checkOpenings(report,i);
    launches.push({mode:run.cpu.mode,...(builds && {sha256:run.cpu.sha256}),
      metrics:run.metrics,rate:run.rate,rates});
    return run;
  });
  return {...result,launches};
}

function fixedRun(report,i) {
  const run=verify(report,i);
  if (againstReference(report,i,run).changed) throw Error("A01 differs from the fixed HUD reference");
  return run;
}

function compareSquare(reports,modes,comparisons,orders=false,variants,read=fixedRun) {
  const n=modes.length,rounds=reports.length/n;
  const runs=new Map(modes.map(m=>[m,[]])),seen=new Set();
  let signature,build,seed;
  for (const [i,report] of reports.entries()) {
    const run=read(report,i);
    const mode=launchOrder(modes,Math.floor(i/n))[i%n];
    const {cpu,metrics}=run;
    const policy=variants?.policies?.[mode]??variants?.mode??mode;
    if (cpu.mode!==policy || (variants && cpu.sha256!==variants.builds[mode]))
      throw Error("Expected "+mode+" at launch "+(i+1));
    signature??=run.signature;
    build??=cpu.sha256;
    if (cpu.seed) seed??=cpu.seed;
    const group=runs.get(mode);
    if (!isDeepStrictEqual(signature,run.signature) || (!variants && build!==cpu.sha256) ||
        (cpu.seed && cpu.seed!==seed) ||
        (group.length && !isDeepStrictEqual(cpu,group[0].cpu))) throw Error("A01 configuration changed");
    const id=JSON.stringify([report.stages,metrics,run.samples.map(s=>s.presented)]);
    if (seen.has(id)) throw Error("Duplicate A01 observation");
    seen.add(id);
    group.push(run);
  }
  const pairs=[];
  for (const [i,j] of comparisons) {
    const a=runs.get(modes[i]),b=runs.get(modes[j]),metrics={};
    for (const key of Object.keys(a[0].metrics))
      if ([...a,...b].every(r=>Number.isFinite(r.metrics[key])))
        metrics[key]=compareMetric(a.map((row,k)=>[row.metrics[key],b[k].metrics[key]]));
    const delta=a.map((row,k)=>(b[k].rate/row.rate-1)*100);
    const pair={from:modes[i],to:modes[j],metrics,
      rates:[a,b].map(group=>describe(group.map(r=>r.rate))),fpsPercent:describe(delta)};
    if (orders) {
      const forward=[],reverse=[];
      for (const [k,value] of delta.entries()) {
        const order=launchOrder(modes,k);
        (order.indexOf(modes[i])<order.indexOf(modes[j]) ? forward : reverse).push(value);
      }
      pair.wins=delta.filter(v=>v>0).length;
      pair.byOrder={forward:{count:forward.length,...describe(forward)},
        reverse:{count:reverse.length,...describe(reverse)}};
    }
    pairs.push(pair);
  }
  return {signature,...(variants??{build}),seed,rounds,predecessorsBalanced:rounds%(n%2?2*n:n)===0,pairs};
}

export function compareTrackMania(reports) {
  if (!reports.length || reports.length%2) throw Error("Supply complete A01 pairs in launch order");
  const runs=reports.map((report,i)=>verify(report,i)),a=[],b=[],pairs=[];
  const engines=runs.slice(0,2).map(r=>r.cpu);
  if (engines.every(e=>e.seed) && engines[0].seed!==engines[1].seed)
    throw Error("Startup reuse requires the same frozen seed");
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
    if (runs.every(r=>r.metrics[key]!==undefined))
      metrics[key]=compareMetric(a.map((r,i)=>[r.metrics[key],b[i].metrics[key]]));
  return {engines,signature:a[0].signature,pairs,balanced:a.length%2===0,metrics,
    rate:[a,b].map(group=>describe(group.map(r=>r.rate))),hud:trajectory(a,b)};
}

if (import.meta.main) {
  const paths=process.argv.slice(2);
  const check=paths[0]==="--check-reference";
  const views=paths[0]==="--compare-views";
  const startup=paths[0]==="--startup";
  const policies=paths[0]==="--policies";
  const selection=paths[0]==="--selection";
  const calls=paths[0]==="--direct-calls";
  const abi=paths[0]==="--internal-abi";
  const bodies=paths[0]==="--function-bodies";
  const openingBuilds=paths[0]==="--opening-builds";
  const openings=openingBuilds || paths[0]==="--openings";
  const builds=paths[0]==="--builds";
  const promotion=paths[0]==="--promotion-builds";
  if (check || views || startup || policies || selection || calls || abi || bodies || openings || builds || promotion) paths.shift();
  const count=builds?Number(paths.shift()):0;
  if (!paths.length) throw Error("Supply a fixed A01 report");
  const reports=paths.map(p=>JSON.parse(readFileSync(p,"utf8")));
  const result=views ? compareTrackManiaViews(reports) : check ? reports.map(checkTrackMania) :
    startup ? compareStartup(reports) : policies ? comparePolicies(reports) :
    openings ? compareOpenings(reports,{builds:openingBuilds}) : selection ? compareSelection(reports) : promotion ? comparePromotionBuilds(reports) :
    calls ? compareDirectCalls(reports) : abi ? compareInternalAbi(reports) :
    bodies ? compareFunctionBodies(reports) : builds ? compareBuilds(reports,count) :
    compareTrackMania(reports);
  console.log(JSON.stringify(result,null,2));
  if ((check || views) && result.some(r=>r.changed || r.views?.changed ||
    (views && (r.hud.speed.changed || r.hud.distance.changed)))) process.exitCode=1;
}
