// SPDX-License-Identifier: MIT
// Archived cost tables used tier2 for profile-directed paths. Only
// these aggregate figures can be migrated without their raw timing matrix.
export function readBodyTimes(data) {
  if (data.tierSchema===2) return data;
  if (data.tierSchema!==undefined) throw Error("Unknown Pulmu tier schema");
  const convert=rows=>rows.map(row=>{
    if (row.tier==="tier1") return row;
    if (row.tier==="tier2") return {...row,tier:"tier3"};
    throw Error("Invalid legacy JIT tier");
  });
  return {...data,tierSchema:2,entries:convert(data.entries),totals:convert(data.totals)};
}

// Serialized in a diagnostic page. Use the last *complete* snapshot
// per thread so its time totals and entry counters have the same age.
// A newer summary can arrive between reports with per-entry samples.
export function captureBodyTimes({session,capturedMs,threads,entries}) {
  if (threads.some(t=>t.timings && t.timings.length!==31)) throw Error("Incompatible Pulmu timer layout");
  return {
    tierSchema:2,session,capturedMs,
    // Even an untimed binding can receive its first sample after this cut.
    ...(entries.some(e=>e.promotion) && {promotions:entries.filter(e=>e.tier==="tier1")
      .map(({thread,instance,pc,bodyId,cache,frameInputs,frameOutputs,links,blockCounts,unlinkedBlocks,
        promotion,timing,calls,retired})=>({thread,instance,pc,bodyId,cache,frameInputs,
        frameOutputs,links,blockCounts,unlinkedBlocks,promotion,timing,calls,retired}))}),
    threads:threads.filter(t=>t.timings?.length===31).map(({thread,timings:t})=>({
      thread,clock:t[30],tier1:t[1],tier2:t[2],tier3:t[3],
    })),
    counts:entries.filter(e=>e.calls!==undefined && (e.tier==="tier1" || e.tier==="tier2" || e.tier==="tier3"))
      .map(e=>[e.thread,e.instance,e.tier,e.pc,+e.calls,+e.retired,+e.misses,+e.shortBudget]),
    graphs:entries.filter(e=>e.graphTiming && e.tier==="tier2").map(e=>({
      thread:e.thread,instance:e.instance,pc:e.pc,body:e.bodyId,bytes:e.bodyBytes,
      calls:+e.calls,retired:+e.retired,...e.graphTiming,
    })),
    // The optional q global belongs to a body, even if several
    // bindings refer to it. Keep it independent of timing samples.
    // Each caller binding owns two edge counters. Keep the binding
    // identity even when the same body serves multiple public PCs.
    callGroups:entries.filter(e=>e.callGroup?.direct!==undefined).map(
      ({thread,instance,bodyId:body,pc,callGroup})=>({thread,instance,body,pc,...callGroup})),
    functions:entries.filter(e=>e.functionCommits!==undefined)
      .map(e=>[e.thread,e.bodyId,e.pc,e.functionCommits,...(e.functionPaths ? [e.functionPaths] : [])]),
    // A page with no retired entry can acquire one between snapshots.
    // Key both representations by the original body and absolute PC.
    blocks:entries.flatMap(e=>[
      ...(e.blockCounts??[]).map(([offset,size,visits,direction])=>
        [e.thread,e.bodyId,String((BigInt(e.pc)&-4096n)+BigInt(offset)),size,visits,direction]),
      ...(e.unlinkedBlocks??[]).map(([pc,size,visits,direction])=>
        [e.thread,e.bodyId,pc,size,visits,direction]),
    ]),
    entries:entries.filter(e=>e.timing && (e.tier==="tier1" || e.tier==="tier2" || e.tier==="tier3")).map(
      ({thread,tier,instance,image,rva,pc,timing})=>({thread,tier,instance,image,rva,pc,...timing})),
  };
}

// A sampled call can span many loop iterations. Preserve the independent
// cumulative counts for the same interval, including the start value of
// a body whose first timing sample arrives after the interval begins.
function intervalCounts(end,start) {
  const id=([thread,index])=>thread+"/"+index;
  const before=new Map(start?.counts?.map(a=>[id(a),a]));
  const work=new Map();
  const site=([thread,,tier,pc])=>[thread,tier,pc].join("/");
  for (const item of end.counts??[]) {
    const prior=before.get(id(item));
    if (prior && site(prior)!==site(item)) throw Error("CPU counter identity changed");
    const key=site(item);
    let sum=work.get(key);
    if (!sum) work.set(key,sum={calls:0,retired:0,misses:0,shortBudget:0});
    let i=4;
    for (const k of ["calls","retired","misses","shortBudget"]) {
      const n=item[i]-(prior?.[i]??0);
      if (!Number.isSafeInteger(n) || n<0) throw Error("Invalid cumulative "+k);
      sum[k]+=n;
      ++i;
    }
  }
  // Only an active Tier 1 instance exposes its observer. Do not fill
  // gaps for replaced or missing observers from the sampled call data.
  const previous=new Map(start?.blocks?.map(b=>[b.slice(0,3).join("/"),b]));
  const blocks=[];
  for (const item of end.blocks??[]) {
    const [thread,body,pc,size,total,direction]=item;
    const earlier=previous.get(item.slice(0,3).join("/"));
    if (earlier && (size!==earlier[3] || (direction<0)!==(earlier[5]<0))) throw Error("CPU block identity changed");
    const visits=total-(earlier?.[4]??0);
    const taken=direction<0?undefined:direction-(earlier?.[5]??0);
    if (!Number.isSafeInteger(visits) || visits<0 || (taken!==undefined &&
        (!Number.isSafeInteger(taken) || taken<0 || taken>visits))) throw Error("Invalid block counts");
    if (visits) blocks.push({thread,body,pc,size,visits,taken});
  }
  return {work,blocks};
}

// Each return path owns a counter, including equal-length branches.
// A body can be installed after the first snapshot. Validate absolute
// counts at each endpoint and repeat the checks for their differences.
function pathInterval(current,prior,commits) {
  function diff(after,before=0) {
    if (!Number.isSafeInteger(after) || after<before) throw Error("Invalid function path count");
    return after-before;
  }
  if (!Array.isArray(current?.arms) || !current.arms.length || current.arms.length>20 ||
      (prior && prior.arms.length!==current.arms.length)) throw Error("Invalid function paths");
  const started=diff(current.started,prior?.started),ready=diff(current.ready,prior?.ready);
  let total=0,instructions=0;
  const arms=Array.from(current.arms,(pair,i)=>{
    const prev=prior?.arms[i];
    if (!Array.isArray(pair) || pair.length!==2 || !Number.isInteger(pair[0]) ||
        pair[0]<=0 || pair[0]>65535 || (prev && pair[0]!==prev[0]))
      throw Error("Invalid function path length");
    const count=diff(pair[1],prev?.[1]);
    total+=count;
    instructions+=pair[0]*count;
    return [pair[0],count];
  });
  if (commits!==total || commits>ready || ready>started || !Number.isSafeInteger(instructions))
    throw Error("Inconsistent function paths");
  const result={started,ready,arms,instructions,aborted:started-commits,late:ready-commits};
  if (current.reasons!==undefined || prior?.reasons!==undefined) {
    const keys=Object.keys(current.reasons??{}).sort();
    if (!keys.length || (prior && keys.join("/")!==Object.keys(prior.reasons??{}).sort().join("/")))
      throw Error("Function rejection counters changed");
    result.reasons=Object.fromEntries(keys.map(k=>[k,diff(current.reasons[k],prior?.reasons[k])]));
    if (Object.values(result.reasons).reduce((n,x)=>n+x,0)!==started-ready)
      throw Error("Inconsistent function rejection counts");
  }
  return result;
}

function intervalFunctions(end,start) {
  // Count a body once and retain its observed labels. A replacement
  // at the same PC gets a fresh counter and an independent identity.
  function byBody(snapshot) {
    const result=new Map();
    for (const [thread,body,pc,total,paths] of snapshot?.functions??[]) {
      if (!Number.isSafeInteger(body) || !Number.isSafeInteger(total) || total<0)
        throw Error("Invalid function completion count");
      const key=thread+"/"+body;
      const row=result.get(key);
      const absolute=paths===undefined ? undefined : pathInterval(paths,undefined,total);
      if (row) {
        if (row.total!==total || JSON.stringify(absolute)!==JSON.stringify(row.paths))
          throw Error("Inconsistent function counter");
        if (!row.pcs.includes(pc)) row.pcs.push(pc);
      } else result.set(key,{thread,body,pcs:[pc],total,paths:absolute});
    }
    return result;
  }
  const previous=byBody(start),functions=[];
  for (const [key,{thread,body,pcs,total,paths}] of byBody(end)) {
    const prior=previous.get(key);
    const commits=total-(prior?.total??0);
    if (commits<0) throw Error("Invalid cumulative function completions");
    if (prior && !!prior.paths!==!!paths) throw Error("Function paths changed");
    const result={thread,body,pcs,commits};
    if (paths) result.paths=pathInterval(paths,prior?.paths,commits);
    functions.push(result);
  }
  return functions;
}

// Linked calls are sampled at jittered intervals. Estimate the time
// share from measured nanoseconds in the same thread and tier, using
// adjacent reads for the clock cost. A few short samples can fall below
// that noise floor. Pool by PC before subtracting the clock cost.
export function bodyTimes(end,start) {
  if (end.tierSchema!==2 || (start && start.tierSchema!==2)) throw Error("Incompatible Pulmu tier schema");
  if (start && (!start.session || end.session!==start.session || end.capturedMs<start.capturedMs))
    throw Error("Expected ordered CPU snapshots of the same session");
  const key=e=>e.thread+"/"+e.instance;
  const initial=new Map(start?.entries.map(e=>[key(e),e]));
  const previous=new Map(start?.threads.map(t=>[t.thread,t]));
  function delta(after,before,field) {
    const n=after[field]-(before?.[field]??0);
    if (!Number.isSafeInteger(n) || n<0) throw Error("Invalid cumulative "+field);
    return n;
  }
  const {work,blocks}=intervalCounts(end,start);
  const groups=new Map();
  for (const e of end.entries) {
    const prev=initial.get(key(e));
    if (prev && (e.pc!==prev.pc || e.tier!==prev.tier))
      throw Error("CPU sample identity changed");
    const samples=delta(e,prev,"samples");
    if (!samples) continue;
    const {thread,tier,pc,image,rva}=e;
    const id=JSON.stringify([thread,tier,image,rva,pc]);
    let group=groups.get(id);
    if (!group) groups.set(id,group={thread,tier,pc,image,rva,samples:0,ns:0});
    group.samples+=samples;
    group.ns+=delta(e,prev,"ns");
  }
  const totals=[],scale=new Map();
  for (const t of end.threads) {
    const old=previous.get(t.thread);
    const n=delta(t.clock,old?.clock,"samples");
    if (!n) continue;
    const clockNs=delta(t.clock,old?.clock,"ns")/n;
    for (const tier of ["tier1","tier2","tier3"]) {
      const count=k=>delta(t[tier],old?.[tier],k);
      const samples=count("samples");
      if (!samples) continue;
      const calls=count("calls"),ns=Math.max(0,count("ns")-clockNs*samples);
      const factor=calls/samples/1e6;
      totals.push({thread:t.thread,tier,calls,samples,sampledNs:count("ns"),clockNs,estimatedMs:ns*factor});
      scale.set(t.thread+"/"+tier,{clockNs,ns,factor});
    }
  }
  const entries=[];
  for (const {ns,...row} of groups.values()) {
    const basis=scale.get(row.thread+"/"+row.tier);
    if (!basis?.ns) continue;
    const corrected=Math.max(0,ns-basis.clockNs*row.samples);
    const counts=work.get([row.thread,row.tier,row.pc].join("/"));
    entries.push({...row,...counts,sampledNs:ns,estimatedMs:corrected*basis.factor,percent:100*corrected/basis.ns});
  }
  const priorGraphs=new Map(start?.graphs?.map(e=>[key(e),e]));
  const graphs=(end.graphs??[]).map(e=>{
    const prev=priorGraphs.get(key(e));
    if (prev && (prev.pc!==e.pc || prev.body!==e.body)) throw Error("CPU graph identity changed");
    return {...e,prior:!!prev,calls:delta(e,prev,"calls"),retired:delta(e,prev,"retired")};
  });
  const functions=intervalFunctions(end,start);
  const priorCalls=new Map(start?.callGroups?.map(e=>[key(e),e]));
  const callGroups=(end.callGroups??[]).map(e=>{
    const prev=priorCalls.get(key(e));
    if (prev && ["body","pc","site","target","policy"].some(k=>prev[k]!==e[k]))
      throw Error("CPU call identity changed");
    const direct=delta(e,prev,"direct"),resumed=delta(e,prev,"resumed");
    if (resumed>direct || (e.policy==="call" && resumed)) throw Error("Invalid direct returns");
    return {...e,direct,resumed};
  });
  return {tierSchema:2,fromMs:start?.capturedMs??0,toMs:end.capturedMs,totals,blocks,
    ...(graphs.length && {graphs}),
    ...(functions.length && {functions}),
    ...(callGroups.length && {callGroups}),
    entries:entries.sort((a,b)=>b.estimatedMs-a.estimatedMs)};
}
