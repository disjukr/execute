// SPDX-License-Identifier: MIT
import { pulmuPageKey } from "./pulmu-pages.js";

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
    function finish({module,starts,elapsed,compileMs,wasmBytes}={}) {
      if (jobs.get(id)!==job) return;
      jobs.delete(id);
      Atomics.add(worker.jitNotifications,0,1);
      worker.postMessage({kind:"pulmuBaseline",id,module,starts,elapsed,compileMs,wasmBytes});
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
      const key=["region",page.key,+!!request.atomicEpoch,layout.join(","),entries.join(","),request.edges.join(",")].join("/");
      job.ticket=compile({...request,kind:"pulmuPageCompile",key,tier:"tier2",reason:"promote",rva:Number(entries[0])},finish);
      return;
    }
    const key=["baseline",page.key,entries.join(","),hints.join(","),installed.join(",")].join("/");
    job.ticket=compile({...request,kind:"pulmuPageCompile",key,tier:"tier1",reason:"hot",rva:entries[0]},finish);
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
