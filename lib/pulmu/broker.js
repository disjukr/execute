// One background compiler per process group. A failed compiler
// must never abort the guest or prevent normal kwemu JIT publication.
export function createPulmuCompiler(start = () => new Worker("pulmu-worker.js"), {measure = false} = {}) {
  let worker, failed = false, serial = 0;
  const pending = new Map();
  function disable(error) {
    failed = true;
    worker?.terminate();
    pending.clear();
    console.warn("Pulmu unavailable", error);
  }
  function submit(message, receive) {
    if (failed) return;
    try {
      if (!worker) {
        worker = start();
        worker.onerror = event => {
          event.preventDefault();
          disable(event.message || "Compiler worker failed to start");
        };
        worker.onmessage = ({data}) => {
          const receive = pending.get(data.id);
          pending.delete(data.id);
          receive?.(data);
        };
      }
      const id = ++serial;
      pending.set(id, receive);
      worker.postMessage({...message, id, measure}, message.bytes ? [message.bytes.buffer] : []);
    } catch (error) { disable(error); }
  }
  // Start the compiler worker and the profile lookup while the server is
  // initializing the guest. Loading a PE never waits on IndexedDB.
  const hints = new Map();
  function compile(message, receive) {
    if (message.kind === "pulmuLearn") hints.delete(message.key);
    if (message.kind !== "pulmuRead") return submit(message, receive);
    const {key} = message;
    if (failed || !key) return;
    let record = hints.get(key);
    if (record?.result) return receive(record.result);
    if (record) {
      record.waiting.push(receive);
      return;
    }
    record = {waiting:[receive]};
    hints.set(key, record);
    submit(message, result => {
      record.result = result;
      for (const notify of record.waiting) notify(result);
      record.waiting.length = 0;
    });
  }
  compile.prefetch = key => compile({kind:"pulmuRead", key}, () => {});
  return compile;
}

// Image keys are only hints. Check the complete live span after the
// loader has applied relocations, then use the usual per-entry guards.
export async function precompiledPulmu(libraries, {bundled, key, rva, bytes, offset = 0}) {
  if (!bundled) return;
  const record = libraries[key]?.[rva];
  if (!record || !bytes || !Number.isSafeInteger(offset) || offset < 0 || offset + record.source.length > bytes.length ||
      !record.source.every((byte,i) => bytes[offset+i] === byte)) return;
  try {
    record.module ??= WebAssembly.compile(Uint8Array.from(atob(record.wasm), c => c.charCodeAt(0)));
    return {module:await record.module, span:record.source.length, prefix:0, precompiled:true, tier:"aot",
      foldedLoops:record.foldedLoops, unrolledLoops:record.unrolledLoops};
  } catch {
    // An unavailable cached module does not disable fresh compilation.
  }
}

// A hot block can start inside a loop. Install the containing DLL entry
// so the normal function guard still checks the entire compiled span.
function builtinEntry(table, rva) {
  for (const key in table) {
    const start = Number(key);
    if (rva >= start && rva - start < table[key].source.length) return start;
  }
}

export function createPulmuBroker(workers, compile, trace, prepared, libraries = {}) {
  const images = new Map(), functions = new Map();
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
    if (!images.size) return;
    for (const image of images.values()) {
      if (pc < image.base || pc >= image.base + BigInt(image.size)) continue;
      let rva = Number(pc - image.base);
      if (!compile) {
        rva = builtinEntry(libraries[image.key], rva);
        if (rva === undefined) return;
        pc = image.base + BigInt(rva);
      }
      const record = functions.get(pc);
      if (record?.key === image.key) return subscribe(worker, record);
      send(worker, {image, reason:compile ? "hot" : "builtin", rvas:[rva]});
      return;
    }
  }
  function forget(base) {
    const image = images.get(base);
    if (!image) return;
    images.delete(base);
    const end = base + BigInt(image.size);
    for (const pc of functions.keys())
      if (pc >= base && pc < end) functions.delete(pc);
    // Deliver removals and new installations on the same FIFO. Every
    // worker, including the loader, edits its table between CPU slices.
    for (const current of workers()) send(current, {forget:{base, size:image.size}});
  }
  function update(worker, message) {
    const {kind, pc} = message;
    if (kind === "pulmuForget") return forget(message.base);
    if (kind === "pulmuImage") {
      const image = {...message.image, mapping:++version};
      if (image.main) prepared?.mapped();
      forget(image.base);
      const table = image.bundled && libraries[image.key];
      if (!compile && !table) return;
      images.set(image.base, image);
      // The loader can use packaged functions before the JIT has enough
      // samples. Other threads subscribe through their usual hot blocks.
      if (table) {
        const rvas = Object.keys(table).map(Number);
        if (rvas.length) send(worker, {image, rvas, reason:"builtin"});
      }
      compile?.({kind:"pulmuRead", key:image.key}, ({rvas,cycles}) => {
        if (!rvas?.length || images.get(image.base) !== image) return;
        for (const current of workers()) {
          if (current === worker) send(worker, {image, rvas, cycles, reason:"profile"});
        }
      });
      return;
    }
    if (kind === "pulmuCompile") {
      const image = images.get(pc - BigInt(message.rva));
      if (!image || image.key !== message.key || message.rva >= image.size ||
          (message.mapping !== undefined && message.mapping !== image.mapping)) return;
      const builtin = image.bundled && libraries[image.key]?.[message.rva];
      if (!builtin && !compile) return;
      const old = functions.get(pc);
      if (old && old.key === message.key) return subscribe(worker, old);
      const record = {key:message.key, rva:message.rva, version:++version, subscribers:new WeakSet([worker])};
      functions.set(pc, record);
      const build = image.main && prepared ? prepared.compile : compile;
      function publish({span, prefix, module, error, elapsed, foldedLoops, unrolledLoops, startup, precompiled, tier, metrics}) {
        if (functions.get(pc) !== record) return;
        if (error) console.warn("Pulmu compilation failed", error);
        if (!module) return;
        record.result = {pc, rva:record.rva, span, prefix, module, version:record.version, precompiled};
        for (const current of workers()) {
          if (record.subscribers.has(current)) send(current, record.result);
        }
        trace?.({kind:"pulmuCompiled", pc, span, prefix, reason:message.reason, elapsed, foldedLoops, unrolledLoops,
          startup, precompiled, tier, metrics});
      }
      if (!builtin) return build(message,publish);
      const start = performance.now();
      precompiledPulmu(libraries, {...message, bundled:image.bundled}).then(result => {
        if (functions.get(pc) !== record) return;
        if (result) publish({...result, elapsed:performance.now()-start});
        else build?.(message,publish);
      });
      return;
    }
    if (kind === "pulmuStats") return trace?.(message);
    if (kind === "pulmuRetire") {
      if (functions.get(pc)?.version === message.version) functions.delete(pc);
      return;
    }
    if (!compile) return;
    if (kind === "pulmuTrace") {
      // A path prediction is local to the thread that observed it.
      // Each contributing translation must still be live at installation.
      const valid = () => message.members.every(({pc, version}) => functions.get(pc)?.version === version);
      if (!valid()) return;
      compile(message, ({module, error, elapsed, metrics}) => {
        if (error) console.warn("Pulmu compilation failed", error);
        if (!module || !valid()) return;
        for (const current of workers())
          if (current === worker) send(worker, {pc, module, members:message.members});
        trace?.({kind:"pulmuCycle", pc, length:message.members.length, elapsed, metrics, replay:!!message.replay});
      });
      return;
    }
    if (kind === "pulmuLearn") {
      const record = functions.get(pc);
      if (!record || record.version !== message.version) return;
      if (message.next !== undefined) request(worker, message.next);
      const update = !!record.learned;
      if (update && (!message.cycle || record.learnedCycle)) return;
      record.learned = true;
      if (message.cycle) record.learnedCycle = true;
      compile({kind, key:record.key, rva:record.rva, cycle:message.cycle, update}, ({stored}) => {
        if (stored) trace?.({kind:"pulmuProfiled", pc});
      });
      return;
    }
  }
  update.hot = request;
  return update;
}
