// SPDX-License-Identifier: MIT
// Serialized in a diagnostic page. Use the last *complete* snapshot
// per thread so its time totals and entry counters have the same age.
// A newer summary can arrive between reports with per-entry samples.
export function captureBodyTimes({session,capturedMs,threads,entries}) {
  return {
    session,capturedMs,
    threads:threads.filter(t=>t.timings?.length===21).map(({thread,timings:t})=>({
      thread,clock:t[20],tier1:t[1],tier2:t[2],
    })),
    entries:entries.filter(e=>e.timing && (e.tier==="tier1" || e.tier==="tier2")).map(
      ({thread,tier,instance,image,rva,pc,timing})=>({thread,tier,instance,image,rva,pc,...timing})),
  };
}

// Linked calls are sampled at jittered intervals. Estimate the time
// share from measured nanoseconds in the same thread and tier, using
// adjacent reads for the clock cost. A few short samples can fall below
// that noise floor. Pool by PC before subtracting the clock cost.
export function bodyTimes(end,start) {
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
    for (const tier of ["tier1","tier2"]) {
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
    entries.push({...row,sampledNs:ns,estimatedMs:corrected*basis.factor,percent:100*corrected/basis.ns});
  }
  return {fromMs:start?.capturedMs??0,toMs:end.capturedMs,totals,
    entries:entries.sort((a,b)=>b.estimatedMs-a.estimatedMs)};
}
