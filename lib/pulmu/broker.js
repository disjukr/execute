// One background compiler per process group. A failed optional compiler
// must never abort the guest or prevent normal kwemu JIT publication.
export function createPulmuCompiler(start = () => new Worker("pulmu-worker.js")) {
  let worker, failed = false, serial = 0;
  const pending = new Map();
  function disable(error) {
    failed = true;
    worker?.terminate();
    pending.clear();
    console.warn("Pulmu unavailable", error);
  }
  return (message, receive) => {
    if (failed) return;
    try {
      if (!worker) {
        worker = start();
        worker.onerror = event => {
          event.preventDefault();
          disable(event.message);
        };
        worker.onmessage = ({data}) => {
          const receive = pending.get(data.id);
          pending.delete(data.id);
          receive?.(data);
        };
      }
      const id = ++serial;
      pending.set(id, receive);
      worker.postMessage({...message, id}, message.bytes ? [message.bytes.buffer] : []);
    } catch (error) { disable(error); }
  };
}

export function createPulmuBroker(workers, compile, trace) {
  const images = new Map(), functions = new Map(), jitSlots = new Map();
  let version = 0;
  function send(worker, data) {
    Atomics.add(worker.jitNotifications, 0, 1);
    worker.postMessage({kind:"pulmu", ...data});
  }
  function subscribe(worker, record) {
    if (record.subscribers.has(worker)) return;
    record.subscribers.add(worker);
    if (record.result) send(worker, record.result);
  }
  function request(worker, pc) {
    for (const image of images.values()) {
      if (pc < image.base || pc >= image.base + BigInt(image.size)) continue;
      const record = functions.get(pc);
      if (record?.key === image.key) return subscribe(worker, record);
      send(worker, {image, reason:"hot", rvas:[Number(pc - image.base)]});
      return;
    }
  }
  return function update(worker, message) {
    const {kind, slot, generation, pc, image} = message;
    if (kind === "pulmuImage") {
      images.set(image.base, image);
      return;
    }
    if (kind === "pulmuCompile") {
      const old = functions.get(pc);
      if (old && old.key === message.key) return subscribe(worker, old);
      const record = {key:message.key, version:++version, subscribers:new WeakSet([worker])};
      functions.set(pc, record);
      compile(message, ({span, module, error, elapsed}) => {
        if (functions.get(pc) !== record) return;
        if (error) console.warn("Pulmu compilation failed", error);
        if (!module) return;
        record.result = {pc, span, module, version:record.version};
        for (const current of workers()) {
          if (record.subscribers.has(current)) send(current, record.result);
        }
        trace?.({kind:"pulmuCompiled", pc, span, reason:message.reason, elapsed});
      });
      return;
    }
    if (kind === "pulmuRetire") {
      if (functions.get(pc)?.version === message.version) functions.delete(pc);
      return;
    }
    if (kind === "pulmuStats") return trace?.(message);
    // Use the same subscriptions as the block JIT. A new worker may ask
    // for a hot address before the compiling worker's publication arrives.
    let state = jitSlots.get(slot);
    if (state && generation < state.generation) return;
    if (kind === "jitRetire") {
      jitSlots.set(slot, {generation, retired:true});
      return;
    }
    if (state?.generation !== generation) {
      state = {generation, waiting:new WeakSet()};
      jitSlots.set(slot, state);
    }
    if (state.retired) return;
    if (kind === "jitRequest") {
      if (state.pc !== undefined) request(worker, state.pc);
      else state.waiting.add(worker);
    }
    if (kind === "jitCompile") {
      state.pc = pc;
      request(worker, pc);
      for (const current of workers()) {
        if (current !== worker && state.waiting.has(current)) request(current, pc);
      }
    }
  };
}
