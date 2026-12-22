// Image keys are only hints. Check the complete live span after the
// loader has applied relocations, then use the usual per-entry guards.
export async function precompiledPulmu(libraries, {bundled, key, rva, bytes, offset = 0}, packs) {
  if (!bundled) return;
  try {
    const record = libraries[key]?.[rva] ?? await packs?.find(key,rva);
    if (!record || !bytes || !Number.isSafeInteger(offset) || offset < 0 || offset + record.source.length > bytes.length ||
        !record.source.every((byte,i) => bytes[offset+i] === byte)) return;
    if (!record.compile) record.module ??= WebAssembly.compile(Uint8Array.from(atob(record.wasm), c => c.charCodeAt(0)));
    const module = await (record.compile ? record.compile() : record.module);
    return {module, span:record.source.length, prefix:0, precompiled:true, tier:"aot", cache:record.compile ? "pack" : "inline",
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

export function createPulmuBroker(workers, compile, trace, prepared, libraries = {}, packs) {
  const images = new Map(), functions = new Map(), traces = new Set();
  let version = 0;
  function send(worker, data) {
    Atomics.add(worker.jitNotifications, 0, 1);
    worker.postMessage({kind:"pulmu", ...data});
  }
  function subscribe(worker, record) {
    record.ticket?.raise?.();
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
        const inline = builtinEntry(libraries[image.key], rva);
        if (inline === undefined) {
          if (packs?.range(image.key,rva)) packs.find(image.key,rva,true).then(entry => {
            if (!entry || images.get(image.base) !== image) return;
            for (const current of workers()) {
              if (current !== worker) continue;
              const record = functions.get(image.base + BigInt(entry.rva));
              if (record?.key === image.key) subscribe(worker,record);
              else send(worker,{image, reason:"builtin", rvas:[entry.rva]});
            }
          });
          return;
        }
        rva = inline;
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
    for (const [pc, record] of functions) {
      if (pc >= base && pc < end) {
        record.ticket?.cancel?.();
        functions.delete(pc);
      }
    }
    cancelStaleTraces();
    // Deliver removals and new installations on the same FIFO. Every
    // worker, including the loader, edits its table between CPU slices.
    for (const current of workers()) send(current, {forget:{base, size:image.size}});
  }
  function cancelStaleTraces() {
    for (const job of traces) {
      if (job.valid()) continue;
      traces.delete(job);
      job.ticket?.cancel?.();
    }
  }
  function update(worker, message) {
    const {kind, pc} = message;
    if (kind === "pulmuForget") return forget(message.base);
    if (kind === "pulmuImage") {
      const image = {...message.image, mapping:++version};
      if (image.main) prepared?.mapped();
      forget(image.base);
      const table = image.bundled && libraries[image.key];
      if (!compile && !table && !(image.bundled && packs?.keys.includes(image.key))) return;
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
      const builtin = image.bundled && (libraries[image.key]?.[message.rva] || packs?.range(image.key,message.rva));
      if (!builtin && !compile) return;
      const old = functions.get(pc);
      if (old && old.key === message.key) return subscribe(worker, old);
      const record = {key:message.key, rva:message.rva, version:++version, subscribers:new WeakSet([worker])};
      functions.set(pc, record);
      const build = image.main && prepared ? prepared.compile : compile;
      function publish({span, prefix, module, error, elapsed, foldedLoops, unrolledLoops, startup, precompiled, tier, metrics, cache}) {
        if (functions.get(pc) !== record) return;
        record.ticket = undefined;
        if (error) console.warn("Pulmu compilation failed", error);
        if (!module) return;
        record.result = {pc, rva:record.rva, span, prefix, module, version:record.version, precompiled, cache};
        for (const current of workers()) {
          if (record.subscribers.has(current)) send(current, record.result);
        }
        trace?.({kind:"pulmuCompiled", pc, span, prefix, reason:message.reason, elapsed, foldedLoops, unrolledLoops,
          startup, precompiled, tier, metrics, cache});
      }
      if (!builtin) {
        record.ticket = build(message,publish);
        return;
      }
      const start = performance.now();
      precompiledPulmu(libraries, {...message, bundled:image.bundled}, packs).then(result => {
        if (functions.get(pc) !== record) return;
        if (result) publish({...result, elapsed:performance.now()-start});
        else record.ticket = build?.(message,publish);
      });
      return;
    }
    if (kind === "pulmuStats") return trace?.(message);
    if (kind === "pulmuRetire") {
      if (functions.get(pc)?.version === message.version) {
        functions.delete(pc);
        cancelStaleTraces();
      }
      return;
    }
    if (!compile) return;
    if (kind === "pulmuTrace") {
      // A path prediction is local to the thread that observed it.
      // Each contributing translation must still be live at installation.
      const valid = () => message.members.every(({pc, version}) => functions.get(pc)?.version === version);
      if (!valid()) return;
      const job = {valid};
      traces.add(job);
      job.ticket = compile(message, ({module, error, elapsed, metrics}) => {
        traces.delete(job);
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
      compile({kind, key:record.key, rva:record.rva, cycle:message.cycle, update}, ({stored, cached}) => {
        if (stored) trace?.({kind:"pulmuProfiled", pc, cached});
      }, record.result?.module);
      return;
    }
  }
  update.hot = request;
  update.close = () => {
    prepared?.close?.();
    for (const record of functions.values()) record.ticket?.cancel?.();
    functions.clear();
    images.clear();
    cancelStaleTraces();
  };
  return update;
}
