// SPDX-License-Identifier: MIT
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
      send({kind:"pulmuBaseline",id,...request},[request.wasm.buffer]);
    } catch (error) {
      pending.delete(id);
      throw error;
    }
    return {cancel() {
      if (pending.delete(id)) send({kind:"pulmuBaseline",id,cancel:true});
    }};
  }
  baseline.receive=({id,...result})=>{
    const receive=pending.get(id);
    pending.delete(id);
    receive?.(result);
  };
  return baseline;
}

export function createPulmuBaselineBroker() {
  const requests=new WeakMap();
  function handle(worker,{id,wasm,cancel}) {
    let jobs=requests.get(worker);
    if (cancel) {
      jobs?.delete(id);
      return;
    }
    if (!jobs) requests.set(worker,jobs=new Set());
    jobs.add(id);
    const begin=performance.now();
    function finish(module) {
      if (!jobs.delete(id)) return;
      Atomics.add(worker.jitNotifications,0,1);
      worker.postMessage({kind:"pulmuBaseline",id,module,elapsed:performance.now()-begin});
    }
    WebAssembly.compile(wasm).then(finish,()=>finish());
  }
  function close(worker) {
    requests.get(worker)?.clear();
    requests.delete(worker);
  }
  return {handle,close};
}
