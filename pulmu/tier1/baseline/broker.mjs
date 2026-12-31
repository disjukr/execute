// SPDX-License-Identifier: MIT
import { validPulmuGraph } from "../../tier2/graph.mjs";
import { pulmuFunctionBits, validPulmuCalls, validPulmuPlan } from "../../tier3/specialize/function-options.mjs";
import { pulmuPageKey, samePulmuPage } from "../../runtime/memory/page-key.mjs";

// The guest only yields to the worker message loop when a notification
// arrives. Waiting on WebAssembly.compile() in that same worker could
// leave it running Tier 0 forever. Complete compilation in the broker.
export function createPulmuBaselineClient(send, pageRefs=false) {
  let seq=0;
  const pending=new Map();
  function baseline({channels,...request},receive) {
    const id=++seq;
    pending.set(id,receive);
    const sources=[];
    const sourceBytes=channels ? channels.reduce((sum,c)=>sum+c.length,0) : request.bytes?.length??0;
    try {
      // The first request subscribes and supplies a clone of the immutable
      // snapshot. Subsequent requests on this port need only the page ID.
      // Never detach bytes still needed for validation on the CPU.
      if (channels) {
        for (const channel of channels) sources.push(channel.reference());
        request.sources=sources;
      }
      const transfer=request.windows ? request.bytes : request.hints ?? request.wasm;
      send({kind:"pulmuBaseline",id,...request},transfer ? [transfer.buffer] : []);
    } catch (error) {
      sources.forEach((ref,i)=>channels[i].abandon(ref));
      pending.delete(id);
      throw error;
    }
    const referenceBytes=sources.reduce((sum,ref,i)=>sum+(ref.source ? 0 : channels[i].length),0);
    return {sourceBytes,referenceBytes,cancel() {
      if (pending.delete(id)) send({kind:"pulmuBaseline",id,cancel:true});
    }};
  }
  baseline.offload=true;
  baseline.pageRefs=pageRefs;
  baseline.pending=()=>pending.size!==0;
  baseline.depth=()=>pending.size;
  baseline.receive=({id,...result})=>{
    const receive=pending.get(id);
    pending.delete(id);
    receive?.(result);
  };
  return baseline;
}

function postPulmuUpdate(worker,update) {
  const counter=worker.jitNotifications;
  Atomics.add(counter,0,1);
  try { worker.postMessage(update); }
  catch(error) {
    Atomics.sub(counter,0,1);
    throw error;
  }
}

// One compiler completion can satisfy several subscriptions. Let updates
// from this turn share a structured clone and a single wakeup. Never wait
// for another result, or keep an old worker's subscription alive.
export function createPulmuNotifications() {
  const pending=new WeakMap();
  function flush(worker,batch) {
    if (pending.get(worker)!==batch) return;
    pending.delete(worker);
    const {counter,items}=batch;
    if (counter!==worker.jitNotifications) return;
    postPulmuUpdate(worker,items.length===1 ? items[0] : {kind:"pulmuBatch",items});
  }
  function notify(worker,item) {
    let batch=pending.get(worker);
    if (!batch || batch.counter!==worker.jitNotifications) {
      batch={counter:worker.jitNotifications,items:[]};
      pending.set(worker,batch);
      queueMicrotask(()=>flush(worker,batch));
    }
    batch.items.push(item);
    if (batch.items.length===16) flush(worker,batch);
  }
  notify.close=worker=>pending.delete(worker);
  return notify;
}

export function createPulmuBaselineBroker(compile,notify=postPulmuUpdate) {
  const requests=new WeakMap();
  // Cover the interval between compilation and publication by the
  // requesting CPU, including when that thread is waiting in a syscall.
  // Only ordinary relocatable Tier 1 modules are eligible. Retain at
  // most 128 bodies and 8 MiB of source plus generated Wasm.
  const recent=new Map(), pages=new Map();
  let size=0;
  function remember(key,bytes,{module,starts,compileMs,wasmBytes}) {
    if (!module || !starts?.length || !wasmBytes) return;
    const cost=bytes.length+wasmBytes;
    if (cost>8*1024*1024) return;
    let bucket=pages.get(key);
    if (!bucket) pages.set(key,bucket=new Set());
    const record={key,bytes,module,starts,compileMs,wasmBytes};
    bucket.add(record);
    recent.set(record,cost);
    size+=cost;
    while (recent.size>128 || size>8*1024*1024) {
      const [old,weight]=recent.entries().next().value;
      recent.delete(old);
      size-=weight;
      const entries=pages.get(old.key);
      entries.delete(old);
      if (!entries.size) pages.delete(old.key);
    }
  }
  compile?.prepare?.();
  function handle(worker,{id,wasm,cancel,sources,...request},registry,owner) {
    let jobs=requests.get(worker);
    if (cancel) {
      const job=jobs?.get(id);
      jobs?.delete(id);
      job?.ticket?.cancel();
      return;
    }
    if (!jobs) requests.set(worker,jobs=new Map());
    const job={};
    jobs.set(id,job);
    function finish({module,starts,elapsed,compileMs,wasmBytes,cache,queueMs,missing,waitingForLabels,
        tier,deopt,unsupported,refusal}={}) {
      if (jobs.get(id)!==job) return;
      jobs.delete(id);
      notify(worker,{kind:"pulmuBaseline",id,module,starts,elapsed,compileMs,wasmBytes,cache,
        ...(request.tier==="tier2" && {tier,deopt,unsupported}),
        ...(request.countPasses && unsupported && {unsupported:true,refusal}),
        ...(missing && {missing,waitingForLabels}), ...(queueMs!==undefined && {queueMs})});
    }
    if (wasm) {
      const begin=performance.now();
      WebAssembly.compile(wasm).then(module=>finish({module,elapsed:performance.now()-begin}),()=>finish());
      return;
    }
    if (!compile) return finish();
    if (sources) {
      const {windows}=request;
      if (!registry || sources.length!==(windows?.length??1) || !sources.length || sources.length>8) return finish();
      const parts=[];
      let total=0;
      for (const [i,ref] of sources.entries()) {
        if (ref.source) registry.handle(worker,ref,owner);
        const bytes=registry.source(worker,ref.id,request);
        if (!bytes || (windows && windows[i].length!==bytes.length)) return finish();
        parts.push(bytes);
        total+=bytes.length;
      }
      if (parts.length===1) request.bytes=parts[0];
      else {
        request.bytes=new Uint8Array(total);
        let offset=0;
        for (const bytes of parts) {
          request.bytes.set(bytes,offset);
          offset+=bytes.length;
        }
      }
    }
    const {bytes,longMode,maximum,shared,entries,hints,installed}=request;
    if (request.tier==="tier2" && !validPulmuGraph(request)) return finish();
    const page=pulmuPageKey(bytes,longMode,maximum,shared);
    const profile=(request.advice==="returns" ? "/returns" : request.advice===true ? "/profile" : "")+
      (request.byteFills===true ? "/fill" : "");
    if ((request.directCalls || request.callPrefix || request.callRoots!==undefined || request.callChain!==undefined || request.indirectCall!==undefined || request.inlineHeat!==undefined) && !validPulmuCalls(request)) return finish();
    if (request.passPlan && !validPulmuPlan(request)) return finish();
    if (request.windows) {
      // The scheduler also checks every byte of the concatenated windows.
      // A region must never enter the registry or disk under one page key.
      const layout=request.windows.map(({delta,length})=>delta+":"+length);
      // Branch direction can select a different hot spine from the
      // same immutable inputs and labels. Keep these jobs distinct.
      if (request.fpFunctions && (request.tier!=="tier3" || longMode ||
          !pulmuFunctionBits(request.fpFunctions,request.hotPath,request.callLoop)))
        return finish();
      if (request.loopBody && (request.tier!=="tier3" || !longMode || request.hotPath ||
          request.callLoop || request.windows.length!==1 || entries.length!==1 ||
          request.edges.length || request.weights?.length!==1)) return finish();
      if ((request.hotPath || request.loopBody) && (!(request.weights instanceof BigUint64Array) ||
          !(request.advice instanceof Uint32Array) || !request.weights.length ||
          request.weights.length > 128 || request.weights.length !== request.advice.length))
        return finish();
      const path = request.tier==="tier2" ? "cfg-v1" : request.hotPath || request.loopBody
        ? [request.loopBody ? "body-"+request.loopBody : request.callLoop ? "paths" : "path",request.pairCount??0,
          request.weights.join(","),request.advice.join(",")].join("/")
        : request.callLoop ? "loop" : "region";
      const calls=request.indirectCall==="pair"?"/calls-v6-":request.indirectCall?"/calls-v5-":request.callChain?"/calls-v4-":request.callRoots?"/calls-v3-"+request.callRoots+"-":request.callPrefix?"/calls-v2-":"/calls-v1-";
      const variant=request.directCalls ? path+calls+request.directCalls+(request.countPasses?"/count":"")+
        (request.inlineHeat?"/heat-"+request.inlineHeat.join(","):"") :
        request.passPlan ? path+"/select-v1-"+request.passPlan.budget+(request.countPasses?"/count":"") :
        request.fpFunctions ? path+"/fp-"+request.fpFunctions :
        request.tier==="tier1" && request.countPasses ? path+"/count" : path;
      const key=[variant,page.key,+!!request.atomicEpoch,layout.join(","),entries.join(","),
        request.edges.join(","),installed?.join(",")].join("/")+profile;
      const baseline=request.tier==="tier1";
      job.ticket=compile({...request,kind:"pulmuPageCompile",key,tier:request.tier ?? "tier3",
        reason:baseline?"hot":"promote",rva:Number(entries[0])},finish);
      return;
    }
    const coverage=page.key+profile;
    for (const hit of pages.get(coverage) ?? []) {
      if (!entries.every(pc=>hit.starts.includes(pc)) || !samePulmuPage(hit.bytes,bytes)) continue;
      const cost=recent.get(hit);
      recent.delete(hit);
      recent.set(hit,cost);
      return finish({...hit,elapsed:0,cache:"memory"});
    }
    const key=["baseline",coverage,entries.join(","),hints.join(","),installed.join(",")].join("/");
    job.ticket=compile({...request,kind:"pulmuPageCompile",key,coverage,inputHash:page.hash,
      tier:"tier1",reason:"hot",rva:entries[0]},result=>{
      if (result && !result.cache) remember(coverage,bytes,result);
      finish(result);
    });
  }
  function close(worker) {
    notify.close?.(worker);
    const jobs=requests.get(worker);
    requests.delete(worker);
    if (!jobs) return;
    for (const {ticket} of jobs.values()) ticket?.cancel();
    jobs.clear();
  }
  return {handle,close};
}
