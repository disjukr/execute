// SPDX-License-Identifier: MIT
// File-relative learning is advisory. No guest addresses, stack values,
// executable bodies or references to mapped files are persisted here.
export function createPulmuHistory(version) {
  const dirty=new Set();
  let timer;
  const valid=n=>Number.isInteger(n) && n>=0 && n<4096;
  const score=n=>Number.isFinite(n) && n>0 ? Math.min(n,1e9) : 0;
  // Prefer roots where the measured promotion repaid its cost. A slow
  // or failed version can still justify warming the generic baseline.
  const priority=r=>r.work*(r.before && r.after && !r.failure
    ? Math.min(1.5,Math.max(1,r.before/r.after)) : 1);
  const ranked=history=>[...history.roots.values()].sort((a,b)=>priority(b)-priority(a) || a.pc-b.pc);
  function ensure(page) {
    return page.history ??= {roots:new Map(),starts:new Set(),edges:new Set(),groups:new Set()};
  }
  function root(history,pc) {
    if (!history.roots.has(pc)) history.roots.set(pc,{pc,work:0,ms:0});
    return history.roots.get(pc);
  }
  function dirtyPage(page) {
    page.history.used=Date.now();
    dirty.add(page);
    timer ??= setTimeout(flush,250);
  }
  async function flush() {
    clearTimeout(timer);
    timer=undefined;
    const pending=new Map();
    for (const page of dirty) {
      const {scope,cache,rva}=page.disk;
      const {history,key}=page;
      const record={key,rva,version,roots:ranked(history).slice(0,64),
        starts:[...history.starts].slice(0,256),edges:[...history.edges].slice(0,64),
        groups:[...history.groups].slice(0,32)};
      if (page.weights?.size) {
        // Numeric, page-relative fields only. Keep a small bounded
        // confidence window so a new run can replace stale evidence.
        record.weights=Array.from(page.weights.values(),row=>{
          const samples=Math.min(256,row.samples);
          const taken=samples ? Math.round(row.taken*samples/row.samples) : 0;
          return [row.pc,row.visits,row.size,row.slow,taken,samples,row.site??-1,row.target??-1];
        });
      }
      if (!pending.has(cache)) pending.set(cache,[]);
      pending.get(cache).push([[scope,rva,key],record]);
    }
    dirty.clear();
    await Promise.allSettled([...pending].map(async ([cache,rows])=>cache.learn(rows)));
  }
  // Indirect hints are replayed in order. The last local target at a
  // branch site gets the original leading target's bias, if it matches.
  function leaders(hints) {
    const targets=new Map();
    if (hints instanceof Uint32Array && hints.length<=3*4096)
      for (const hint of hints) if (hint>=0x1000000 && hint<0x2000000)
        targets.set((hint>>>12)&4095,hint&4095);
    return targets;
  }
  function observe(page,artifact,subscription) {
    const {weights,sites}=artifact;
    if (!(weights instanceof BigUint64Array) || !weights.length || weights.length>128) return;
    const exits=new Map(), targets=leaders(artifact.indirect);
    if (sites instanceof Uint32Array && sites.length<=128)
      for (const n of sites) if (n<0x1000000) exits.set(n>>>12,n&4095);
    const rows=page.weights ??= new Map();
    // Adjacent jobs can include the same snapshot of a prepared block.
    // Count that CPU subscription at most once for each offset.
    const seen=subscription.observed ??= new Set();
    for (const word of weights) {
      const pc=Number(word&4095n),visits=Number((word>>12n)&16383n);
      const size=Number((word>>26n)&255n),slow=Number((word>>34n)&1n);
      const taken=Number((word>>35n)&16383n),samples=Number(word>>49n);
      if (seen.has(pc) || !visits || !size || samples>16383 || taken>samples) continue;
      const prior=rows.get(pc);
      if (!prior && rows.size>=128) continue;
      seen.add(pc);
      const site=exits.get(pc),target=targets.get(site);
      if (!prior || prior.restored) {
        rows.set(pc,{pc,visits,size,slow,taken,samples,site,target});
        continue;
      }
      // A newly split block has a different terminal instruction.
      if (prior.size!==size) continue;
      prior.visits=Math.min(16383,prior.visits+visits);
      prior.slow|=slow;
      if (!samples || prior.conflict) continue;
      if (prior.samples && (prior.site!==site || prior.target!==target)) {
        // Keep the work estimate. Refuse to vote for a branch whose
        // leading PC differs between threads.
        prior.samples=prior.taken=0;
        prior.conflict=true;
      } else {
        prior.site=site;
        prior.target=target;
        prior.taken+=taken;
        prior.samples+=samples;
      }
    }
  }
  function weights(page,hints) {
    if (!page.weights?.size) return;
    const targets=leaders(hints);
    return BigUint64Array.from(page.weights.values(),row=>{
      const {pc,visits,size,slow,site,target}=row;
      let {taken,samples}=row;
      if (blocked(page,pc) || (site!==undefined && (target===undefined || targets.get(site)!==target))) {
        taken=samples=0;
      } else if (samples>16383) {
        // Saturating both fields independently can turn 50% into 100%.
        taken=Math.round(taken*16383/samples);
        samples=16383;
      }
      return BigInt(pc+visits*4096+size*2**26+slow*2**34) | BigInt(taken)<<35n | BigInt(samples)<<49n;
    });
  }
  function record(page,artifact,subscription) {
    if (artifact.tier===1 && subscription) observe(page,artifact,subscription);
    if (!page.disk?.cache?.learn || artifact.tier!==1 || !valid(artifact.root)) return;
    const history=ensure(page);
    const stat=root(history,artifact.root);
    // Retain the strongest run. Repeated launches should not make an
    // obsolete root permanently outrank a newly expensive one.
    stat.work=Math.max(stat.work,score(artifact.work));
    stat.ms=Math.max(stat.ms,score(artifact.compileMs));
    for (const pc of artifact.starts) if (valid(pc)) history.starts.add(pc);
    for (const edge of artifact.indirect ?? [])
      if (Number.isInteger(edge) && edge>=0x1000000 && edge<0x2000000) history.edges.add(edge);
    dirtyPage(page);
  }
  function note(page,{pc,peer,before,after,reason}) {
    if (!page.disk?.cache?.learn || !valid(pc)) return;
    const history=ensure(page);
    if (valid(peer)) {
      // These are observed entry-to-entry transfers, not the addresses
      // of indirect instructions. They can nominate roots only.
      history.groups.add(pc*4096+peer);
      history.starts.add(pc);
      history.starts.add(peer);
    } else {
      const stat=root(history,pc);
      stat.before=score(before);
      stat.after=score(after);
      if (reason==="guard" || reason==="split" || reason==="slower") {
        stat.failure=reason;
        stat.failedAt=Date.now();
      }
    }
    dirtyPage(page);
  }
  function restore(page,record) {
    const {roots,starts,edges,groups}=record;
    if (!Array.isArray(roots) || roots.length>64 || !Array.isArray(starts) || starts.length>256 ||
        !Array.isArray(edges) || edges.length>64 || !Array.isArray(groups) || groups.length>32) return;
    const history=ensure(page);
    history.used=Number.isFinite(record.used) ? record.used : Date.now();
    // A week without use halves a site's influence. Failed guards are
    // specific to the compiler and a recent workload, not a permanent ban.
    const days=Number.isFinite(record.used) ? Math.max(0,Date.now()-record.used)/86400000 : 0;
    const decay=2**-Math.floor(days/7);
    for (const item of roots) if (valid(item?.pc)) {
      const stat=root(history,item.pc);
      stat.work=Math.max(stat.work,score(item.work)*decay);
      stat.ms=Math.max(stat.ms,score(item.ms));
      if (record.version===version && days<7) {
        stat.before=score(item.before);
        stat.after=score(item.after);
        if (["guard","split","slower"].includes(item.failure) && Number.isFinite(item.failedAt) &&
            Math.abs(Date.now()-item.failedAt)<7*86400000) {
          stat.failure=item.failure;
          stat.failedAt=item.failedAt;
        }
      }
    }
    for (const pc of starts) if (valid(pc)) history.starts.add(pc);
    for (const n of edges) if (Number.isInteger(n) && n>=0x1000000 && n<0x2000000) history.edges.add(n);
    for (const n of groups) if (Number.isInteger(n) && n>=0 && n<0x1000000) history.groups.add(n);
    if (record.version===version && days<7 && Array.isArray(record.weights) && record.weights.length<=128) {
      const rows=page.weights ??= new Map();
      for (const values of record.weights) {
        if (!Array.isArray(values) || values.length!==8 || !values.every(Number.isInteger)) continue;
        const [pc,visits,size,slow,taken,samples,site,target]=values;
        if (!valid(pc) || !(visits>0 && visits<=16383) || !(size>0 && size<=255) ||
            (slow!==0 && slow!==1) || taken<0 || taken>samples || samples>256 ||
            (site!==-1 && !valid(site)) || (target!==-1 && (!valid(target) || site===-1)) ||
            rows.has(pc) || rows.size>=128) continue;
        rows.set(pc,{pc,visits,size,slow,taken,samples,restored:true,
          site:site===-1?undefined:site,target:target===-1?undefined:target});
      }
    }
    // Previous delivery cost is an estimate of the value of preparing
    // this page early. Cap it to keep a single stalled job from winning.
    return ranked(history).reduce((sum,r)=>sum+priority(r)*(1+Math.min(4,r.ms)),0);
  }
  function touch(page) {
    if (page.history && page.disk?.cache?.learn && Date.now()-page.history.used>=3600000)
      dirtyPage(page);
  }
  function blocked(page,pc) {
    return !!page.history?.roots.get(pc)?.failure;
  }
  function baseline(page) {
    const history=page.history;
    const entries=new Set();
    for (const item of ranked(history)) {
      if (item.work<512 || entries.size>=32 || page.entries.has(item.pc) || page.hot.has(item.pc)) continue;
      entries.add(item.pc);
      for (const group of history.groups) if ((group>>>12)===item.pc && entries.size<32)
        entries.add(group&4095);
    }
    if (!entries.size) return;
    const hints=new Set([...entries,...history.starts,...history.edges]);
    return {entries:[...entries],hints:Uint32Array.from(hints)};
  }
  return {record,note,restore,baseline,weights,blocked,touch,flush};
}
