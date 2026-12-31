// SPDX-License-Identifier: MIT
// node dev/game-logic/audit-tier1.mjs build/tiers/a01-...
import {existsSync,readFileSync} from "node:fs";
import {readBodyTimes} from "../pulmu-body-times.mjs";
import {join} from "node:path";
import {pathToFileURL} from "node:url";
import {bypassedSteps} from "../../pulmu/tier3/promotion/candidates.mjs";

const id=row=>row.thread+"/"+row.pc;
const binding=row=>row.thread+"/"+row.instance;
const sum=(rows,key="estimatedMs")=>rows.reduce((n,row)=>n+row[key],0);
const percent=(n,d)=>d?100*n/d:0;
function delta(after,before,key) {
  const value=Number(after[key])-Number(before?.[key]??0);
  if (!Number.isSafeInteger(value) || value<0) throw Error("Invalid cumulative "+key);
  return value;
}

// A binding can receive several offers. Report the furthest observed
// outcome once. Receiving a pair as its target does not nominate a source.
export function promotionStage({cache,promotion:p}) {
  if (!p) return "unknown";
  if (p.promoted) return "promoted";
  if (p.cfgInstalled) return "cfg";
  if (p.merged) return "merged";
  if (cache==="fallback" || cache==="replaced") return cache;
  if (!p.eligible) return "ineligible";
  if (p.pathJob || p.functionJob || p.callJob) {
    for (const key of ["replacement","late","otherHead","stale","missing","labels"])
      if (p[key]) return key;
    const stops=Object.keys(p).filter(k=>k.startsWith("spine") && p[k]);
    if (stops.length) return stops.length>1 ? "multipleStops" : stops[0];
    if (p.unsupported || p.declined) return p.unsupported ? "unsupported" : "declined";
    return p.callJob ? "callJob" : p.functionJob ? "functionJob" : "pathJob";
  }
  for (const key of ["pending","passPrice","callPrice","pages","fewVisits","noRows","unobserved",
    "considered","mergeJob","suppressed","sameBody","peerTier","missingPeer"])
    if (p[key]) return key;
  if (p.pairs) return "otherPair";
  if (!p.edges) return "noEdges";
  if (p.edges===p.self) return "self";
  if (p.edges-p.self<8) return "fewEdges";
  return "dispersed";
}

// Body timing subtracts clock cost and clamps at zero *after* grouping
// by thread/tier/PC. Split that same estimate across successive bindings
// in proportion to their positive corrected samples, preserving the total.
export function installations(costs,{start,end}) {
  if (!start.session || start.session!==end.session ||
      start.capturedMs!==costs.fromMs || end.capturedMs!==costs.toMs)
    throw Error("Mismatched drive snapshots");
  const before=new Map((start.promotions??[]).map(e=>[binding(e),e]));
  const clocks=new Map(costs.totals.filter(t=>t.tier==="tier1").map(t=>[t.thread,t.clockNs]));
  const byPc=new Map();
  for (const e of end.promotions) {
    if (!e.timing) continue;
    const prev=before.get(binding(e));
    if (prev && (prev.pc!==e.pc || prev.bodyId!==e.bodyId)) throw Error("Binding changed identity");
    const samples=delta(e.timing,prev?.timing,"samples");
    if (!samples) continue;
    const ns=delta(e.timing,prev?.timing,"ns");
    const corrected=Math.max(0,ns-samples*clocks.get(e.thread));
    const key=id(e);
    if (!byPc.has(key)) byPc.set(key,[]);
    const p=e.promotion;
    if (p && (p.self>p.edges || p.run>8 || p.run>p.edges-p.self || (p.pairs && p.run!==8)))
      throw Error("Invalid pair evidence");
    byPc.get(key).push({thread:e.thread,pc:e.pc,instance:e.instance,bodyId:e.bodyId,
      cache:e.cache,links:e.links,promotion:p,stage:promotionStage(e),samples,ns,corrected,
      calls:delta(e,prev,"calls"),retired:delta(e,prev,"retired"),
      slots:e.frameInputs===undefined ? undefined : e.frameInputs+e.frameOutputs,
      driveEdges:p ? delta(p,prev?.promotion,"edges") : 0,
      drivePairs:p ? delta(p,prev?.promotion,"pairs") : 0});
  }
  return costs.entries.filter(e=>e.tier==="tier1").flatMap(entry=>{
    const rows=byPc.get(id(entry))??[];
    if (sum(rows,"samples")!==entry.samples || sum(rows,"ns")!==entry.sampledNs)
      throw Error("Missing samples at "+id(entry));
    const total=sum(rows,"corrected");
    if (entry.estimatedMs>0 && !(total>0)) throw Error("Missing clock correction");
    return rows.map(row=>({...row,image:entry.image,rva:entry.rva,
      estimatedMs:total ? row.corrected/total*entry.estimatedMs : 0}));
  });
}

function groups(rows,select) {
  const all=sum(rows),result=new Map();
  for (const row of rows) {
    const key=select(row);
    if (!result.has(key)) result.set(key,[]);
    result.get(key).push(row);
  }
  return [...result].map(([key,list])=>{
    const ms=sum(list),calls=sum(list,"calls"),retired=sum(list,"retired");
    return {key,pcs:new Set(list.map(id)).size,rows:list.length,samples:sum(list,"samples"),
      calls,retired,ms,percent:percent(ms,all),steps:calls?retired/calls:0,
      nsPerStep:retired?ms*1e6/retired:0};
  }).sort((a,b)=>b.ms-a.ms);
}

function lengthClass(e) {
  const n=e.retired/e.calls;
  return n<8?"<8":n<16?"8-15":n<32?"16-31":n<64?"32-63":n<256?"64-255":"256+";
}

// One observer can be shared by many public labels. Decode the advice
// once per physical block and use interval visits, never public calls.
export function observedBlocks(costs,trace) {
  const hints=new Map();
  for (const {thread,bodyId,pc,blockCounts,unlinkedBlocks} of trace.end.promotions) {
    function add(at,size,word) {
      if (word===undefined) return;
      const key=[thread,bodyId,at].join("/");
      if (hints.has(key)) throw Error("Duplicate observed block");
      hints.set(key,{size,word});
    }
    for (const [offset,size,,,word] of blockCounts??[])
      add((BigInt(pc)&-4096n)+BigInt(offset),size,word);
    // A private page has no public PC from which to infer its base.
    for (const [address,size,,,word] of unlinkedBlocks??[]) add(address,size,word);
  }
  const result={blocks:0,visits:0,steps:0,checks:0,writers:0,branches:0,cycles:0,mixed:{}};
  const codes=["none","accepted","shape","barrier","address","extent","access","overlap","effect"];
  for (const {thread,body,pc,size,visits,taken} of costs.blocks) {
    const hint=hints.get([thread,body,pc].join("/"));
    if (!hint) continue;
    if (size!==hint.size) throw Error("Block size changed");
    const {word}=hint;
    ++result.blocks;
    result.visits+=visits;
    result.steps+=size*visits;
    result.checks+=(word&15)*visits;
    if (word&256) result.writers+=visits;
    if (word&512) result.cycles+=visits;
    if (taken!==undefined) result.branches+=visits;
    const code=codes[(word>>>4)&15]??"unknown";
    result.mixed[code]=(result.mixed[code]??0)+visits;
  }
  return result;
}

// A single binding can include blocks on another page, without a
// dispatcher crossing or a timed entry there. These are completed
// block counts for the entire body. Never reassign entry times.
export function unlinkedWork(costs,{start,end}) {
  const bodies=new Map(),prior=new Map(start.promotions?.map(e=>[binding(e),e]));
  const key=(thread,body)=>thread+"/"+body;
  for (const e of end.promotions) {
    if (!e.unlinkedBlocks?.length) continue;
    const id=key(e.thread,e.bodyId);
    const pcs=new Set(e.unlinkedBlocks.map(b=>b[0]));
    if (bodies.has(id) || pcs.size!==e.unlinkedBlocks.length) throw Error("Duplicate unlinked block");
    bodies.set(id,{thread:e.thread,body:e.bodyId,pcs,entries:0,retired:0,
      visits:0,steps:0,localSteps:0,blocks:[]});
  }
  if (!bodies.size) return;
  for (const e of end.promotions) {
    const row=bodies.get(key(e.thread,e.bodyId));
    if (!row) continue;
    const retired=delta(e,prior.get(binding(e)),"retired");
    if (!retired) continue;
    row.entries++;
    row.retired+=retired;
    if (retired>(row.head?.retired??0)) row.head={pc:e.pc,retired};
  }
  for (const {thread,body,pc,size,visits} of costs.blocks) {
    const row=bodies.get(key(thread,body));
    if (!row) continue;
    if (row.pcs.has(pc)) {
      row.visits+=visits;
      row.steps+=visits*size;
      row.blocks.push({pc,size,visits});
    } else row.localSteps+=visits*size;
  }
  const active=[...bodies.values()].filter(b=>b.visits).sort((a,b)=>b.steps-a.steps);
  return {bodies:active.length,steps:sum(active,"steps"),visits:sum(active,"visits"),
    top:active.slice(0,15).map(({pcs,...rest})=>rest)};
}

function layout(parts) {
  const known=parts.filter(e=>e.slots!==undefined);
  const calls=sum(known,"calls"),slots=known.reduce((s,e)=>s+e.calls*e.slots,0);
  return {coveredMs:sum(known),calls,slots,slotsPerCall:calls?slots/calls:0};
}

// Layout records common prologue and epilogue slots only. The same
// PC may move to a different layout on replacement. Classify each
// installation after deciding which PCs are short in this interval.
function frameClass({slots}) {
  if(slots===undefined)return "unknown";
  return slots<16?"<16":slots<32?"16-31":slots<64?"32-63":"64+";
}

// Use the same short-entry and multi-PC sets as the full report. A
// shared body can have only one of its entries in a given category.
function barrier({stage}) {
  if (["noEdges","fewEdges","dispersed"].includes(stage)) return "sampling";
  if (stage.startsWith("spine") || stage==="multipleStops") return "spine";
  if (["ineligible","replaced","fallback"].includes(stage)) return "inactive";
  if (["passPrice","callPrice","pending","replacement"].includes(stage)) return "admission";
  if (stage==="merged" || stage==="promoted" || stage==="cfg" || stage==="suppressed") return stage;
  return "other";
}

function summary(entries,bindings) {
  const rows=entries.filter(e=>e.tier==="tier1");
  const totalMs=sum(entries),ms=sum(rows);
  const result={entries:entries.length,tier1:rows.length,totalMs,ms,percent:percent(ms,totalMs),
    samples:sum(rows,"samples"),calls:sum(rows,"calls"),retired:sum(rows,"retired"),
    lengths:groups(rows,lengthClass),images:groups(rows,e=>e.image)};
  if (bindings) {
    const active=new Set(rows.map(id));
    const parts=bindings.filter(e=>active.has(id(e)));
    if (Math.abs(ms-sum(parts))>1e-6) throw Error("Lost baseline time");
    result.promotions=groups(parts,e=>e.stage);
    // Keep sampled handoff readiness independent of an earlier CFG
    // admission. Promotions and their counterfactual barriers overlap.
    const graph=parts.filter(e=>e.stage==="cfg");
    if (graph.length) result.beforeGraph=groups(graph,e=>promotionStage({
      ...e,promotion:{...e.promotion,cfgInstalled:0},
    }));
    result.cache=groups(parts,e=>e.cache??"baseline");
    const short=new Set(rows.filter(e=>e.retired<16*e.calls).map(id));
    result.layout=layout(parts);
    const shortParts=parts.filter(e=>short.has(id(e)));
    result.shortLayout=layout(shortParts);
    result.shortLayouts=groups(shortParts,frameClass);
    const body=e=>e.thread+"/"+e.bodyId;
    const bodies=groups(parts.filter(e=>e.bodyId!==undefined),body);
    const shared=bodies.filter(g=>g.pcs>1);
    result.bodies={count:bodies.length,multiple:shared.length,multipleMs:sum(shared,"ms")};
    const multiple=new Set(shared.map(g=>g.key));
    result.barriers=groups(parts,barrier).map(row=>{
      const subset=parts.filter(e=>barrier(e)===row.key);
      const small=subset.filter(e=>short.has(id(e)));
      const sharedMs=items=>sum(items.filter(e=>multiple.has(body(e))));
      return {...row,shortMs:sum(small),multipleMs:sharedMs(subset),shortMultipleMs:sharedMs(small)};
    });
    result.byBody=bodies.slice(0,15);
    result.incomingOnlyMs=sum(parts.filter(e=>e.promotion?.incoming && !e.promotion.pairs));
    result.byFrequency=groups(parts,e=>!e.driveEdges?"none":e.driveEdges<8?"1-7":"8+");
    result.examples=parts.toSorted((a,b)=>b.estimatedMs-a.estimatedMs).slice(0,15);
  }
  return result;
}

export function audit(costs,trace) {
  const rows=costs.entries.toSorted((a,b)=>b.estimatedMs-a.estimatedMs);
  const bindings=trace && installations(costs,trace);
  return {all:summary(rows,bindings),after100:summary(rows.slice(100),bindings),
    ...(trace && costs.blocks && {advice:observedBlocks(costs,trace),unlinked:unlinkedWork(costs,trace)})};
}

// Post-run snapshots do not establish that an earlier binding was
// still live at delivery. Report structural conflicts, never charge
// the same body time again or infer the admission decision from them.
export function rotations(entries) {
  const rows=[], byThread=new Map();
  for (const {thread,pc,bodyId,pathTiming:t} of entries.filter(e=>e.pathTiming?.closed && e.pathTiming.quote)
    .sort((a,b)=>a.pathTiming.installedMs-b.pathTiming.installedMs)) {
    if (!byThread.has(thread)) byThread.set(thread,new Map());
    const prior=byThread.get(thread);
    const blocks=t.blocks.map(([pc,steps])=>({pc,steps}));
    const next={closed:true,head:pc,blocks,labels:new Set(blocks.map(b=>b.pc)),bodyId,quote:t.quote};
    for (const label of next.labels) {
      const old=prior.get(label);
      const loss=old && bypassedSteps(old,next);
      if (loss) rows.push({thread,prior:label,pc,priorBody:old.bodyId,bodyId,...loss,
        bypassNs:old.quote.gainNs*loss.omitted/loss.total,gainNs:t.quote.gainNs});
    }
    prior.set(pc,next);
  }
  return rows;
}

// These counters span tiers. Keep them outside the per-binding estimate.
export function traffic(start,end) {
  const before=new Map(start.threads.map(t=>[t.thread,t.transfers]));
  const counters={};
  for (const {thread,transfers} of end.threads) {
    for (const [key,value] of Object.entries(transfers??{})) {
      if (key==="maxTrips" || typeof value!=="number") continue;
      counters[key]=(counters[key]??0)+value-(before.get(thread)?.[key]??0);
    }
  }
  return counters;
}

if (process.argv[1] && import.meta.url===pathToFileURL(process.argv[1]).href) {
  if (!process.argv[2]) throw Error("Pass one or more graphics target output directories");
  for (const path of process.argv.slice(2)) {
    const read=file=>JSON.parse(readFileSync(join(path,file),"utf8"));
    const name="pulmu-drive-promotions.json";
    const report=audit(readBodyTimes(read("pulmu-drive-costs.json")),existsSync(join(path,name)) ? read(name) : undefined);
    if (existsSync(join(path,"pulmu-driven.json")))
      report.traffic=traffic(read("pulmu-drive.json"),read("pulmu-driven.json"));
    if (existsSync(join(path,"pulmu.json")))
      report.rotations=rotations(read("pulmu.json").entries??[]);
    console.log(JSON.stringify({path,...report}));
  }
}
