// Each process shares decoded slots and their Wasm modules. Each worker
// has its own instance table. Send only the generations it tries to run.
// Messages from two workers can arrive in either order, including a
// request reaching the broker before the compiling worker's publication.
export function createSharedJitCache(workers, compile = bytes => WebAssembly.compile(bytes)) {
  const slots = new Map();

  function send(worker, slot, generation, module) {
    Atomics.add(worker.jitNotifications, 0, 1);
    worker.postMessage({slot, generation, module});
  }

  function notify(slot, record, module) {
    for (const worker of workers()) {
      if (record.subscribers.has(worker)) send(worker, slot, record.generation, module);
    }
  }

  return function update(worker, {kind, slot, generation, bytes}) {
    let record = slots.get(slot);
    if (record && generation < record.generation) return;
    if (kind === "jitRetire" || record?.generation !== generation) {
      if (record?.module) notify(slot, record, null);
      if (kind === "jitRetire") {
        // Keep the generation so a late request or compile cannot revive it.
        slots.set(slot, {generation});
        return;
      }
      record = {generation, subscribers: new WeakSet()};
      slots.set(slot, record);
    }
    if (!record.subscribers) return;
    if (!record.subscribers.has(worker)) {
      record.subscribers.add(worker);
      if (record.module) send(worker, slot, generation, record.module);
    }
    if (kind !== "jitCompile" || record.started) return;
    record.started = true;
    compile(bytes).then(module => {
      if (slots.get(slot) !== record) return;
      record.module = module;
      notify(slot, record, module);
    }).catch(error => console.error("kwemu JIT compilation failed", error));
  };
}
