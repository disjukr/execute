// SPDX-License-Identifier: MIT
import { pulmuPageKey, samePulmuPage } from "./pulmu-pages.js";

// The guest only yields to the worker message loop when a notification
// arrives. Waiting on WebAssembly.compile() in that same worker could
// leave it running Tier 0 forever. Complete compilation in the broker.
export function createPulmuBaselineClient(send) {
  let seq=0;
  const pending=new Map();
  function baseline(request,receive) {
    const id=++seq;
    pending.set(id,receive);
    try {
      // The guest retains the page snapshot for invalidation checks.
      // The multi-window buffer is a new copy. Never transfer a page
      // snapshot still used to validate the running CPU's translations.
      const transfer=request.windows ? request.bytes : request.hints ?? request.wasm;
      send({kind:"pulmuBaseline",id,...request},[transfer.buffer]);
    } catch (error) {
      pending.delete(id);
      throw error;
    }
    return {cancel() {
      if (pending.delete(id)) send({kind:"pulmuBaseline",id,cancel:true});
    }};
  }
  baseline.offload=true;
  baseline.pending=()=>pending.size!==0;
  baseline.receive=({id,...result})=>{
    const receive=pending.get(id);
    pending.delete(id);
    receive?.(result);
  };
  return baseline;
}

export function createPulmuBaselineBroker(compile) {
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
  function handle(worker,{id,wasm,cancel,...request}) {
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
    function finish({module,starts,elapsed,compileMs,wasmBytes,cache}={}) {
      if (jobs.get(id)!==job) return;
      jobs.delete(id);
      Atomics.add(worker.jitNotifications,0,1);
      worker.postMessage({kind:"pulmuBaseline",id,module,starts,elapsed,compileMs,wasmBytes,cache});
    }
    if (wasm) {
      const begin=performance.now();
      WebAssembly.compile(wasm).then(module=>finish({module,elapsed:performance.now()-begin}),()=>finish());
      return;
    }
    if (!compile) return finish();
    const {bytes,longMode,maximum,shared,entries,hints,installed}=request;
    const page=pulmuPageKey(bytes,longMode,maximum,shared);
    if (request.windows) {
      // The scheduler also checks every byte of the concatenated windows.
      // A region must never enter the registry or disk under one page key.
      const layout=request.windows.map(({delta,length})=>delta+":"+length);
      const key=["region",page.key,+!!request.atomicEpoch,layout.join(","),entries.join(","),
        request.edges.join(","),installed?.join(",")].join("/");
      const baseline=request.tier==="tier1";
      job.ticket=compile({...request,kind:"pulmuPageCompile",key,tier:baseline?"tier1":"tier2",
        reason:baseline?"hot":"promote",rva:Number(entries[0])},finish);
      return;
    }
    for (const hit of pages.get(page.key) ?? []) {
      if (!entries.every(pc=>hit.starts.includes(pc)) || !samePulmuPage(hit.bytes,bytes)) continue;
      const cost=recent.get(hit);
      recent.delete(hit);
      recent.set(hit,cost);
      return finish({...hit,elapsed:0,cache:"memory"});
    }
    const key=["baseline",page.key,entries.join(","),hints.join(","),installed.join(",")].join("/");
    job.ticket=compile({...request,kind:"pulmuPageCompile",key,coverage:page.key,inputHash:page.hash,
      tier:"tier1",reason:"hot",rva:entries[0]},result=>{
      if (result && !result.cache) remember(page.key,bytes,result);
      finish(result);
    });
  }
  function close(worker) {
    const jobs=requests.get(worker);
    requests.delete(worker);
    if (!jobs) return;
    for (const {ticket} of jobs.values()) ticket?.cancel();
    jobs.clear();
  }
  return {handle,close};
}
