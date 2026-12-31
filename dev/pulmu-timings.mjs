// SPDX-License-Identifier: MIT
// These are compiler decisions, including work later superseded or
// discarded. Each physical job contributes once regardless of subscribers.
function compilerDecisions(stats) {
  const generation=[],passes=[],skipped=[],profileCoverage=[];
  const tiers=stats?.compilationByTier ?? (stats?.compilation && {all:stats.compilation});
  for (const [tier,m] of Object.entries(tiers??{})) {
    if (!m.jobs) continue;
    const {jobs,wasmBytes,browserMs,queueMs,subscribers,frameInputs,frameOutputs,wasmLocals}=m;
    const emitMs=Object.values(m.timings??{}).reduce((sum,t)=>sum+t,0);
    if (m.blocks) {
      const {blocks,weightedBlocks,sampledBranches,sampledIndirect,preferredPaths,advisedBlocks,mixedBlocks}=m;
      const percent=n=>n===undefined ? null : 100*n/blocks;
      const groups=(m.profiledReadGroups??0)+(m.profiledWriteGroups??0)+(m.profiledSections??0);
      profileCoverage.push({tier,blocks,weightedBlocks,weightedPercent:percent(weightedBlocks),
        sampledBranches,sampledIndirect,preferredPaths,advisedBlocks,mixedBlocks,mixedPercent:percent(mixedBlocks),
        ...(groups && {profiledGroups:groups,profiledGroupPercent:percent(groups)}),
        ...(m.regionBlocks && {regionBlocks:m.regionBlocks,regionAdvised:m.regionAdvised,
          regionWeighted:m.regionWeighted,regionPaths:m.regionPaths,
          regionWeightedPercent:m.regionWeighted===undefined ? null : 100*m.regionWeighted/m.regionBlocks})});
    }
    generation.push({tier,jobs,subscribers,wasmBytes,emitMs,browserMs,queueMs,frameInputs,frameOutputs,wasmLocals,
      workerStarts:m.workerStarts,startupMs:m.startupMs,coldJobs:m.coldJobs,dispatchMs:m.dispatchMs,
      preparedModules:m.preparedModules,entrySetupMs:m.entrySetupMs});
    const {mixedBlocks,cachedMixed,integerPaths,pathLoops,forwardedLoads,reusedLoads,restoredRanges,
      x87Groups,hoisted,inductions,sampledLoops,sustainedLoops,unrolledLoops,unrolledDeadWrites}=m;
    passes.push({tier,mixedBlocks,cachedMixed,integerPaths,pathLoops,forwardedLoads,reusedLoads,restoredRanges,
      x87Groups,hoisted,inductions,sampledLoops,sustainedLoops,unrolledLoops,unrolledDeadWrites,
      arrayLoops:m.arrayLoops,alignedArrays:m.alignedArrays,sampledArrays:m.sampledArrays,
      vectorReductions:m.vectorReductions,recordPaths:m.recordPaths,recordBlocks:m.recordBlocks,
      recordCalls:m.recordCalls,deadStores:m.deadStores,recordLoops:m.recordLoops,
      advisedBlocks:m.advisedBlocks,avoidedMixed:m.avoidedMixed,avoidedArrays:m.avoidedArrays,
      avoidedPaths:m.avoidedPaths,failedGuards:m.failedGuards,
      profiledReadGroups:m.profiledReadGroups,profiledWriteGroups:m.profiledWriteGroups,
      profiledSections:m.profiledSections,profiledChecksSaved:m.profiledChecksSaved});
    for (const [pass,reasons] of [
      ["mixed",["mixedPolicy","mixedCold","mixedShape","mixedBarrier","mixedAddress","mixedExtent",
        "mixedAccess","mixedOverlap","mixedEffect"]],
      ["countdown",["nonCountedLoops","shortLoops","largeLoops","effectLoops","changedCounters","restrictedLoops"]],
      ["array",["skippedArrays"]],
    ]) {
      for (const reason of reasons) if (m[reason]>0) skipped.push({tier,pass,reason,count:m[reason]});
    }
  }
  return {generation,profileCoverage,passes,skipped:skipped.sort((a,b)=>b.count-a.count)};
}

// Count only links that actually ran. Bodies share code but have
// separate PC counters. Their identity is local to one CPU thread.
function entryDistribution(entries) {
  const bins=new Map();
  for(const {thread,tier,bodyId,links,bodyBytes,linkIndex,calls,retired,frameInputs,frameOutputs,wasmLocals} of entries) {
    if (bodyId===undefined || !links || !BigInt(calls)) continue;
    const range=links===1?"1":links<=3?"2-3":links<=7?"4-7":links<=15?"8-15":links<=31?"16-31":"32+";
    const key=JSON.stringify([thread,tier,range]);
    let bin=bins.get(key);
    if(!bin) bins.set(key,bin={thread,tier,range,bodies:new Map(),entered:0,wasmBytes:0,calls:0n,retired:0n,first:0n,
      known:0n,inputs:0n,outputs:0n,locals:0n});
    if(!bin.bodies.has(bodyId)) bin.wasmBytes+=bodyBytes??0;
    const n=BigInt(calls);
    if(n>(bin.bodies.get(bodyId)??0n)) bin.bodies.set(bodyId,n);
    ++bin.entered;
    bin.calls+=n;
    bin.retired+=BigInt(retired);
    if ([frameInputs,frameOutputs,wasmLocals].every(n=>Number.isSafeInteger(n) && n>=0)) {
      bin.known+=n;
      bin.inputs+=n*BigInt(frameInputs);
      bin.outputs+=n*BigInt(frameOutputs);
      bin.locals+=n*BigInt(wasmLocals);
    }
    if(linkIndex===0) bin.first+=n;
  }
  return Array.from(bins.values(),({bodies,calls,first,retired,known,inputs,outputs,locals,...bin})=>{
    let hottest=0n;
    for(const n of bodies.values()) hottest+=n;
    const percent=n=>Number(10000n*n/calls)/100;
    return {...bin,functions:bodies.size,calls:String(calls),retired:String(retired),
      firstPercent:percent(first),hottestPercent:percent(hottest),
      ...(known>0n && {layoutCalls:String(known),layoutPercent:percent(known),
        readsPerCall:Number(inputs)/Number(known),writesPerCall:Number(outputs)/Number(known),
        localsPerCall:Number(locals)/Number(known)})};
  }).sort((a,b)=>Number(BigInt(b.calls)-BigInt(a.calls)));
}

// Linked timing samples exclude page discovery, guest waits and host
// calls. Keep exact execution counts and time spent on the next entry
// separate. Never scale an absent sample or mix clocks between threads.
export function pulmuTimings({threads,entries,stats},limit) {
  if (!Array.isArray(threads) || !threads.some(t=>t.timings?.length===31))
    throw Error("Expected a standalone Pulmu trace with linked timing samples");
  const clocks=new Map(), workers=[], bodies=[], transfers=[], images=new Map();
  const moves=[],translations=[],replay=[],registers=[],tier0=[],warmup=[],retries=[],hostWaits=[],baselines=[];
  const addressGuards=[],wakeSources=[];
  const tiers=["tier0","tier1","tier2","tier3","tier4"];
  const estimate=(clock,{samples,ns,calls})=>{
    const avgNs=samples ? Math.max(0,ns/samples-clock) : null;
    return {samples,avgNs,estimatedMs:samples && calls!==undefined ? avgNs*calls/1e6 : null};
  };
  for (const row of threads) {
    const {thread,timings:t,cpuMs,serviceMs,installMs}=row;
    for (const wait of row.hostWaits ?? []) {
      const {broker,...worker}=wait;
      const {wakes=[],...times}=broker??{};
      hostWaits.push({thread,...worker,...times,meanMs:wait.calls ? wait.ms/wait.calls : null});
      for (const wake of wakes)
        wakeSources.push({thread,operation:wait.operation,...wake});
    }
    if (row.usage) {
      const {baselines:bins,...usage}=row.usage;
      const {functions,called}=usage;
      translations.push({thread,...usage,calledPercent:functions ? 100*called/functions : null});
      for (const [group,data] of Object.entries(bins??{})) {
        const {functions,executed,firstMs,waitMs}=data;
        baselines.push({thread,group,...data,unused:functions-executed,
          meanFirstMs:executed ? firstMs/executed : null,meanWaitMs:executed ? waitMs/executed : null});
      }
    }
    if (!t || t.length!==31) continue;
    const clock=t[30].samples ? t[30].ns/t[30].samples : 0;
    clocks.set(thread,clock);
    const {prepared=0,pendingPrepared=0,batched=0,fullState=0,vectorState=0,systemState=0,
      handlerAttempts=row.transfers?.liftedAttempts??0,
      joinsRequested,joinsInstalled,joinCompileMs,redundant,linkFailures,
      leaseAttempts,leaseRetired,leaseContended}=row.transfers??{};
    workers.push({thread,cpuMs,serviceMs,installMs,clockNs:clock,
      ...(leaseAttempts===undefined ? {} : {leaseAttempts,leaseRetired,leaseContended}),
      ...(joinsRequested===undefined ? {} : {joinsRequested,joinsInstalled,joinCompileMs}),
      ...(redundant===undefined ? {} : {redundant,linkFailures}),
      interpreted:String(BigInt(row.charged)-BigInt(row.retired)),prepared,pendingPrepared,batched,fullState,vectorState,systemState,handlerAttempts});
    const m=row.transfers;
    if (m?.directRetired !== undefined) {
      // Linked samples cover only revisits. Use exact frame counters
      // for totals, including cold starts and deoptimization.
      const {directCalls:calls,directRetired:retired,directSteps:general,
        revisits:linkedCalls,revisited:linkedRetired,decodeBlocks,decodeSteps,decodeDeopt}=m;
      tier0.push({thread,calls,retired,perCall:calls ? retired/calls : null,
        linkedCalls,linkedRetired,pendingPrepared,
        pendingPercent:retired ? 100*pendingPrepared/retired : null,
        general,decodeBlocks,decodeSteps,decodeDeopt});
    }
    for (const reason of ["budget","guard","split","x87"]) {
      const exits=m?.[reason+"Exits"];
      if (!exits) continue;
      retries.push({thread,reason,exits,retired:m[reason+"Retired"],retryMs:m[reason+"RetryMs"],
        ...(reason==="budget" ? {} : {eligible:m[reason+"Eligible"],
          recompiled:m[reason+"Recompiled"],compileMs:m[reason+"CompileMs"]}),
        ...(reason==="guard" && {restored:m.guardRestored}),
        ...(reason==="guard" && m.factExits>0 && {
          facts:m.factExits,redirected:m.factRedirected,available:m.factAvailable,short:m.factShort,
          attempts:m.factAttempts,stalled:m.factStalled,again:m.factAgain,
          tier1:m.factRetired,tier0:m.guardRetired-m.factRetired})});
    }
    if (m?.warm1!==undefined) {
      const {warm1,warm4,warm16,warm64,warm256,warm512,warm1024,warm2048}=m;
      warmup.push({thread,prepared,pendingPrepared,warm1,warm4,warm16,warm64,warm256,warm512,warm1024,warm2048});
    }
    if (m?.loaded!==undefined && m?.stored!==undefined) {
      const {restores,saves,loaded,stored,carriedSlots}=m;
      registers.push({thread,restores,saves,loaded,stored,carriedSlots,
        slotsPerRestore:restores ? loaded/restores : null,
        slotsPerSave:saves ? stored/saves : null});
    }
    if (m?.sampleRuns!==undefined) {
      const {completedLoops,loopTrips,maxTrips,selfWork}=m;
      const counts=Object.fromEntries(Object.entries(m).filter(([key])=>/^sample[A-Z]/.test(key)));
      replay.push({thread,completedLoops,loopTrips,maxTrips,selfWork,
        meanTrips:completedLoops ? loopTrips/completedLoops : null,...counts});
    }
    for (const access of ["Read","Write","Both"]) {
      const hits=m?.["probe"+access+"Hits"],misses=m?.["probe"+access+"Misses"];
      if (hits+misses>0) addressGuards.push({thread,access,hits,misses,
        checks:hits+misses,hitPercent:100*hits/(hits+misses)});
    }
    // The same adapter serves interpreter and compiled moves. Inlined
    // and grouped operations bypass it, so these are a separate table.
    if (m?.load1!==undefined) {
      const sum=key=>[1,2,4,8,16].reduce((s,n)=>s+(m[key+n]??0),0);
      const loads=sum("load"),stores=sum("store"),attempts=loads+stores;
      const {unaligned=0,split=0,tagHits=0,readWriteHits=0,pageFaults=0,
        codeWrites=0,samePage=0,sameStripe=0,readLocks=0}=m;
      const successful=attempts-split-pageFaults;
      if (attempts) moves.push({thread,attempts,loads,stores,unaligned,split,tagHits,
        readWriteHits,readOnlyHits:m.readOnlyHits,pageFaults,codeWrites,samePage,sameStripe,readLocks,
        hitPercent:successful ? 100*tagHits/successful : null});
    }
    for (let i=0;i<tiers.length;i++) {
      const {calls,retired}=t[i];
      if (calls) bodies.push({thread,tier:tiers[i],calls,sampledRetired:retired,...estimate(clock,t[i])});
      for (let j=0;j<tiers.length;j++) {
        const edge=t[tiers.length*(1+i)+j];
        if (!edge.samples) continue;
        const {samples,avgNs}=estimate(clock,edge);
        transfers.push({thread,from:tiers[i],to:tiers[j],samples,avgNs});
      }
    }
  }
  for (const entry of entries) {
    if (!clocks.has(entry.thread)) continue;
    const {thread,image="<anonymous>",timing}=entry;
    const tier=entry.cache==="host" ? "host" : entry.tier;
    const key=JSON.stringify([thread,image,tier]);
    let group=images.get(key);
    if (!group) images.set(key,group={thread,image,tier,calls:0n,retired:0n,ns:0,samples:0,sampledRetired:0});
    group.calls+=BigInt(entry.calls);
    group.retired+=BigInt(entry.retired);
    if (!timing) continue;
    group.samples+=timing.samples;
    group.ns+=timing.ns;
    group.sampledRetired+=timing.retired;
  }
  const groups=Array.from(images.values(),({calls,retired,ns,samples,...group})=>({
    ...group,calls:String(calls),retired:String(retired),
    ...estimate(clocks.get(group.thread),{ns,samples,calls:Number(calls)}),
  }));
  const rank=(a,b)=>(b.estimatedMs??-1)-(a.estimatedMs??-1);
  return {...compilerDecisions(stats),
    workers:workers.sort((a,b)=>b.cpuMs-a.cpuMs).slice(0,limit),
    tier0:tier0.sort((a,b)=>b.retired-a.retired).slice(0,limit),
    hostWaits:hostWaits.sort((a,b)=>b.ms-a.ms).slice(0,limit),
    baselines:baselines.sort((a,b)=>b.functions-a.functions).slice(0,limit),
    wakeSources:wakeSources.sort((a,b)=>b.ms-a.ms).slice(0,limit),
    retries:retries.sort((a,b)=>b.exits-a.exits).slice(0,limit),
    warmup:warmup.sort((a,b)=>b.prepared-a.prepared).slice(0,limit),
    registers:registers.sort((a,b)=>(b.loaded+b.stored)-(a.loaded+a.stored)).slice(0,limit),
    replay:replay.sort((a,b)=>b.sampleRuns-a.sampleRuns).slice(0,limit),
    addressGuards:addressGuards.sort((a,b)=>b.checks-a.checks).slice(0,limit),
    outlinedMoves:moves.sort((a,b)=>b.attempts-a.attempts).slice(0,limit),
    translations:translations.sort((a,b)=>b.wasmBytes-a.wasmBytes).slice(0,limit),
    dispatch:entryDistribution(entries).slice(0,limit),
    bodies:bodies.sort(rank).slice(0,limit),images:groups.sort(rank).slice(0,limit),
    transfers:transfers.sort((a,b)=>b.samples-a.samples).slice(0,limit)};
}
