// SPDX-License-Identifier: MIT
// One compiler module per process group, with a private arena per worker.
// Profile I/O on the first worker runs independently of the CPU queue.
function pulmuWorkerFactory() {
  let compiler;
  return () => {
    const worker = new Worker("pulmu-worker.js");
    compiler ??= fetch("pulmu.wasm").then(async response => {
      if (!response.ok) throw Error("Pulmu HTTP " + response.status);
      return WebAssembly.compile(await response.arrayBuffer());
    }).catch(error => {
      console.warn("Pulmu compiler unavailable", error);
      return null;
    });
    compiler.then(module => worker.postMessage({kind:"pulmuInit", module}));
    return worker;
  };
}

// Use the workers' existing user-time accounting. Threads sleeping in a
// host call or on a mapping lock do not reserve an entire host processor.
export function pulmuGuestLoad(processes) {
  const previous = new WeakMap();
  let last, load = 0;
  return now => {
    if (last !== undefined && now - last < 32) return load;
    let busy = 0;
    for (const {workers} of processes()) {
      for (const {userTime} of workers.values()) {
        const ticks = Atomics.load(userTime, 0);
        busy += Number(ticks - (previous.get(userTime) ?? ticks));
        previous.set(userTime, ticks);
      }
    }
    if (last !== undefined) load = busy / (10000 * (now - last));
    last = now;
    return load;
  };
}

function pulmuPriority({reason, kind, tier}) {
  if (kind === "pulmuTrace" || reason === "hot" || reason === "entry") return 0;
  if (reason === "profile" || reason === "startup") return 1;
  return tier === "tier2" ? 3 : 2;
}

function pulmuJobKey({kind, key, rva, tier = "tier1", bytes, end, members, layout, forward, variant}) {
  return kind === "pulmuTrace" ? [forward ? "forward" : "trace",key,rva,tier,bytes.length,end,members?.length,variant].join(":") :
    [key, rva, tier, layout?.length, layout?.delta].join(":");
}

function matchesPulmuBytes(bytes, offset, source) {
  if (offset < 0 || offset + source.length > bytes.length) return false;
  for (let i = 0; i < source.length; ++i)
    if (bytes[i + offset] !== source[i]) return false;
  return true;
}

// A profitable translation can move at most half a priority class.
// This keeps aging effective even when predictions are noisy or a
// warm job keeps collecting new subscribers.
function pulmuEstimate(message) {
  const {costMs,savedMs}=message.forecast ?? {};
  if (message.kind!=="pulmuPageCompile" || !(costMs>0) || !Number.isFinite(costMs) ||
      !(savedMs>=0) || !Number.isFinite(savedMs)) return;
  return {costMs,savedMs,advance:Math.min(8,2*Math.log2(1+savedMs/costMs))};
}

export function createPulmuCompiler(start = pulmuWorkerFactory(), {
  measure = false, onJob, cores = globalThis.navigator?.hardwareConcurrency ?? 1, guestLoad = () => 0,
  maxWorkers = Infinity, awaitReady = false, reportReady = false,
} = {}) {
  if (maxWorkers !== Infinity && (!Number.isSafeInteger(maxWorkers) || maxWorkers < 1))
    throw RangeError("Invalid compiler worker limit");
  const pool = new Set(), pending = new Map(), hints = new Map();
  const queues = [new Set(), new Set(), new Set(), new Set()];
  const compiling = new Map(), modules = new Map();
  const artifacts = new WeakMap();
  // Release the checked source and path key even when an unloaded image
  // never appears again. A delayed callback must leave a replacement alone.
  const collected = new FinalizationRegistry(({key,ref}) => {
    if (modules.get(key)?.module === ref) modules.delete(key);
  });
  let serial = 0, running = 0, queued = 0, failed = false, canGrow = true;
  let peak = 0;

  function complete(job, result) {
    const jobs = compiling.get(job.key);
    jobs.delete(job);
    if (!jobs.size) compiling.delete(job.key);
    // Count work once, even when no mapping survives to publish it.
    // Disk restoration includes I/O in elapsed, so retain only the
    // measured native compilation time for that case.
    if (onJob) {
      const outcome = !job.listeners.size ? (job.running ? "abandoned" : "cancelled") :
        result.unchanged ? "unchanged" : result.unsupported ? "unsupported" :
        !result.module ? "failed" : result.cache === "disk" ? "restored" : "built";
      const elapsed = result.cache === "disk" ? result.metrics?.browserMs : result.elapsed;
      const {kind,reason,tier} = job.message;
      onJob({kind:"pulmuJob",outcome,elapsed:elapsed ?? 0,promotion:reason === "promote",
        ...(job.estimate && {costMs:job.estimate.costMs,savedMs:job.estimate.savedMs}),
        ...(kind === "pulmuPageCompile" && result.metrics && {
          metrics:result.metrics, subscribers:job.listeners.size, sourceBytes:job.message.bytes.length,
        }),
        tier:kind === "pulmuTrace" ? "trace" : tier ?? "tier1"});
    }
    if (!job.listeners.size) return;
    const {module, span, prefix = 0} = result;
    const {bytes, offset = 0, kind} = job.message;
    const portable = kind === "pulmuTrace" && job.message.tier === "trace";
    if (module && (kind === "pulmuCompile" || portable) && span > prefix && prefix >= 0 &&
        offset >= prefix && offset - prefix + span <= bytes.length) {
      // Keep just the checked span, never a page, process, subscriber or
      // mapping. Allow a cold native module to be collected under pressure.
      const source = bytes.slice(offset - prefix, offset - prefix + span);
      const {tier, foldedLoops, unrolledLoops, opportunities, wasmBytes, entryCharge, callEnd} = result;
      const metadata = {span, prefix, tier, foldedLoops, unrolledLoops, opportunities, wasmBytes, entryCharge, callEnd,
        ...(result.layout && {layout:result.layout}),
        ...(portable && {images:job.message.images,forward:!!job.message.forward,variant:job.message.variant}),
        ...(portable && job.message.end !== undefined && {returnRva:Number(job.message.end)})};
      const ref = new WeakRef(module);
      const prior = modules.get(job.key);
      if (prior) collected.unregister(prior.module);
      modules.set(job.key, {source, module:ref, ...metadata});
      collected.register(module,{key:job.key,ref},ref);
      if (result.wasm) {
        // Only a later, verified heat notification can persist the bytes.
        artifacts.set(module, {source, wasm:result.wasm, ...metadata});
        delete result.wasm;
      }
    }
    let shared = false;
    for (const {notify} of job.listeners) {
      notify(shared ? {...result, cache:"joined", metrics:undefined, elapsed:0} : result);
      shared = true;
    }
    job.listeners.clear();
  }

  function stop(slot) {
    clearTimeout(slot.timeout);
    slot.worker.terminate?.();
    pool.delete(slot);
  }

  function releaseIdle(slot) {
    if (slot.busy || !pool.has(slot) || slot === first()) return;
    clearTimeout(slot.timeout);
    slot.timeout = setTimeout(() => {
      if (slot !== first() && !slot.busy) stop(slot);
    }, slot.uses >= 8 ? 20000 : 5000);
    slot.timeout.unref?.();
  }

  function failure(slot, error) {
    if (slot && !pool.has(slot)) return;
    console.warn("Pulmu worker unavailable", error);
    canGrow = false;
    if (slot) stop(slot);
    failed = !pool.size;
    for (const [id, request] of pending) {
      if (request.slot !== slot) continue;
      pending.delete(id);
      request.receive({});
    }
    if (failed) {
      for (const queue of queues) {
        for (const job of queue) complete(job, {});
        queue.clear();
      }
      queued = 0;
    }
    pump();
  }

  function spawn() {
    try {
      const started = measure && performance.now();
      const worker = start(), slot = {worker, starting:awaitReady || reportReady, uses:0};
      pool.add(slot);
      worker.onerror = event => {
        event.preventDefault();
        failure(slot, event.message || "Compiler worker failed to start");
      };
      worker.onmessage = ({data}) => {
        if (data.kind === "pulmuCompilerReady") {
          if (!pool.has(slot) || !slot.starting) return;
          slot.starting = false;
          if (measure) slot.startupMs = performance.now()-started;
          if (awaitReady) pump();
          return;
        }
        const request = pending.get(data.id);
        if (request?.slot !== slot) return;
        pending.delete(data.id);
        request.receive(data);
      };
      return slot;
    } catch (error) { failure(undefined, error); }
  }

  function submit(slot, message, receive) {
    if (!slot) return receive({});
    const id = ++serial;
    pending.set(id, {slot, receive});
    // Keep all fetch windows until completion for collision-free
    // deduplication and live-span verification.
    try { slot.worker.postMessage({...message, id, measure}); }
    catch (error) { failure(slot, error); }
  }

  // One acknowledged fetch window per compiler cache slot. An input
  // hash only selects a candidate. Check the private copy including
  // lookahead bytes before omitting any data from the wire message.
  function submitCompile(slot, message, receive) {
    const {inputHash:hash,bytes}=message;
    if (message.kind!=="pulmuPageCompile" || message.windows || hash===undefined ||
        !(bytes instanceof Uint8Array) || bytes.length>4110)
      return submit(slot,message,receive);
    const index=(hash^(hash>>16))&63;
    const windows=slot.windows ??= [];
    const cached=windows[index];
    function upload(copy=new Uint8Array(bytes)) {
      windows[index]=undefined;
      // A caller can recycle its own buffer after submission. Use
      // the same independent snapshot for posting and comparison.
      submit(slot,{...message,bytes:copy,inputSlot:index},result=>{
        if (result.retainedInput && result.id) windows[index]={id:result.id,hash,bytes:copy};
        receive(result);
      });
    }
    if (cached?.hash!==hash || cached.bytes.length!==bytes.length ||
        !matchesPulmuBytes(cached.bytes,0,bytes)) return upload();
    submit(slot,{...message,bytes:undefined,inputSlot:index,inputId:cached.id},result=>{
      // A dropped worker snapshot can cost one full resend. The retry
      // uses the real bytes and never requires another reference.
      if (result.missingInput) return upload(cached.bytes);
      if (result.metrics) result.metrics.referencedInputBytes=cached.bytes.length;
      receive(result);
    });
  }

  function first() { return pool.values().next().value; }

  function pump() {
    if (!queued || failed) return;
    const now = performance.now();
    const available = Math.max(1, cores - 1 - Math.max(1, Math.ceil(guestLoad(now))));
    // Grow sublinearly in outstanding work. Let one additional cold
    // worker join the first one, then ramp up as workers finish jobs.
    const target = Math.min(maxWorkers, available, Math.ceil(Math.sqrt(queued + running)));
    while (queued && running < target) {
      // Bound queue inspection. An older request wins a tie, and
      // a steady stream of new work cannot keep an old one waiting.
      let job, best=Infinity;
      for (const q of queues) {
        let seen=0;
        for (const candidate of q) {
          const score=candidate.queuedAt+candidate.priority*16-(candidate.estimate?.advance ?? 0);
          if (score<best) { job=candidate; best=score; }
          if (++seen===8) break;
        }
      }
      // Revisit the worker that lifted this input if it is free. Never
      // wait for a particular worker, or depend on this hint for safety.
      const hash = job.message.inputHash;
      const index = (hash ^ (hash >> 16)) & 63;
      let slot;
      for (const current of pool) if (!current.busy && !(awaitReady && current.starting)) {
        slot ??= current;
        if (hash === undefined || current.inputs?.[index] === hash) { slot = current; break; }
      }
      // Leave jobs in the priority queues while an extra compiler is
      // loading. An earlier worker can often finish several of them by
      // the time the new instance is ready. The first worker can always
      // take a job, even during startup or after a peer failed.
      if (!slot && first()?.starting && !first().busy) slot = first();
      if (!slot && canGrow && pool.size < Math.min(target,Math.max(2, peak + 1))) {
        slot = spawn();
        if (awaitReady && slot?.starting && slot !== first()) {
          releaseIdle(slot);
          break;
        }
      }
      if (!slot) break;
      if (hash !== undefined) (slot.inputs ??= [])[index] = hash;
      clearTimeout(slot.timeout);
      queues[job.priority].delete(job);
      --queued;
      ++running;
      slot.busy = true;
      job.running = true;
      const parallel = running;
      // Sustained page compilation gets one spare after several real
      // submissions. A one-off request still loads only one compiler.
      if (awaitReady && job.message.kind === "pulmuPageCompile" &&
          ++slot.uses === 4 && running === pool.size && canGrow &&
          pool.size < Math.min(available,maxWorkers,3)) {
        const standby = spawn();
        if (standby) releaseIdle(standby);
      }
      const queueMs = now - job.queuedAt;
      const sent = measure && performance.now();
      const cold = slot.starting;
      submitCompile(slot, job.message, result => {
        peak = Math.max(peak, parallel);
        --running;
        slot.busy = false;
        if (result.metrics) Object.assign(result.metrics, {parallel, queueMs});
        if (job.message.queueTime) result.queueMs = Math.max(0,queueMs);
        if (measure && job.message.kind === "pulmuPageCompile" && result.metrics) {
          if (!slot.measured) {
            slot.measured = true;
            result.metrics.workerStarts = 1;
            result.metrics.startupMs = slot.startupMs ?? 0;
          }
          if (cold) result.metrics.coldJobs = 1;
          // Includes worker startup, message delivery and event-loop
          // scheduling. Disk lookup is measured at the other endpoint.
          result.metrics.dispatchMs = Math.max(0, performance.now()-sent-
            (result.elapsed ?? 0)-(result.metrics.lookupMs ?? 0));
        }
        complete(job, result);
        pump();
        releaseIdle(slot);
      });
    }
  }

  function schedule(message, receive, exact = false) {
    // The same call site may see several stable targets in successive
    // phases. Keep a separate module for each verified relative path.
    if (message.kind === "pulmuTrace" && message.tier === "trace") {
      const {forward,end,images,members} = message;
      const variant = JSON.stringify([!!forward,end === undefined ? null : Number(end),images,
        members?.map(m=>[Number(m.pc),m.retired])]);
      message = {...message,variant};
    }
    if (message.reason === "entry") {
      const profile = hints.get(message.key)?.result;
      message = {...message, knownHot:profile?.rvas?.includes(message.rva)};
    }
    // Only the baseline broker supplies a coverage key. Control-flow
    // profiles affect layout and discovery. Every indirect transfer is
    // still checked against the actual PC, so a superset of roots can
    // serve another request with different local observations.
    const covering = !exact && message.kind === "pulmuPageCompile" && message.tier === "tier1" &&
      !message.windows && message.coverage;
    const key = covering ? "baseline:"+covering : pulmuJobKey(message), offset = message.offset ?? 0;
    const hit = modules.get(key);
    if (hit) {
      const module = hit.module.deref();
      if (!module) modules.delete(key);
      else if (matchesPulmuBytes(message.bytes, offset - hit.prefix, hit.source)) {
        const {source, ...metadata} = hit;
        receive({...metadata, module, cache:"memory", elapsed:0});
        return;
      }
    }
    const jobs = compiling.get(key) ?? new Set();
    let job;
    for (const other of jobs) {
      const old = other.message;
      if (covering && !message.entries.every(pc=>old.entries.includes(pc))) continue;
      if ((old.offset ?? 0) === offset && old.bytes.length === message.bytes.length &&
          matchesPulmuBytes(message.bytes, 0, old.bytes)) { job = other; break; }
    }
    function raise(priority = 0) {
      if (!job.running && job.priority > priority && queues[job.priority].delete(job)) {
        job.priority = priority;
        queues[priority].add(job);
      }
    }
    const priority = pulmuPriority(message);
    if (!job) {
      job = {message, key, priority, queuedAt:performance.now(), listeners:new Set()};
      compiling.set(key, jobs);
      jobs.add(job);
      queues[priority].add(job);
      ++queued;
    } else raise(priority);
    // A requested block may have failed to decode or been skipped by
    // the other CPU's installed set. Retry the original shape once if
    // the finished module fails to supply the promised coverage.
    let retry;
    const listener = {estimate:pulmuEstimate(message),notify:covering && job.message.key !== message.key ? result=>{
      if (failed || (result.module && message.entries.every(pc=>result.starts?.includes(pc)))) receive(result);
      else retry=schedule(message,receive,true);
    } : receive};
    job.listeners.add(listener);
    // The same page can be requested by several CPUs. Use the best
    // current estimate once, without counting overlapping work twice.
    if (!job.running && listener.estimate && (!job.estimate || listener.estimate.advance>job.estimate.advance))
      job.estimate=listener.estimate;
    pump();
    return {
      raise,
      cancel() {
        if (retry) return retry.cancel();
        if (!job.listeners.delete(listener) || job.running) return;
        if (job.listeners.size) {
          if (listener.estimate && listener.estimate===job.estimate) {
            job.estimate=undefined;
            for (const {estimate} of job.listeners)
              if (estimate && (!job.estimate || estimate.advance>job.estimate.advance)) job.estimate=estimate;
          }
          return;
        }
        queues[job.priority].delete(job);
        --queued;
        complete(job, {});
      },
    };
  }

  function compile(message, receive, learnedModule, learnedTrace) {
    if (failed) { receive({}); return; }
    const {key, kind} = message;
    if (kind === "pulmuLearn") {
      hints.delete(key);
      const artifact = artifacts.get(learnedModule);
      if (artifact) {
        artifacts.delete(learnedModule);
        message = {...message, artifact};
      }
      const traceArtifact = artifacts.get(learnedTrace);
      if (traceArtifact) {
        artifacts.delete(learnedTrace);
        message = {...message, traceArtifact};
      }
      return submit(first() ?? spawn(), message, receive);
    }
    if (kind !== "pulmuRead") return schedule(message, receive);
    if (!key) return;
    let record = hints.get(key);
    if (record?.result) return receive(record.result);
    if (record) {
      record.waiting.push(receive);
      return;
    }
    record = {waiting:[receive]};
    hints.set(key, record);
    submit(first() ?? spawn(), message, result => {
      record.result = result;
      for (const notify of record.waiting) notify(result);
      record.waiting.length = 0;
    });
  }
  // Overlap loading the first compiler with guest startup. Do not
  // fabricate a job or retry a failed worker on every new process.
  compile.prepare = () => { if (!failed && !pool.size) spawn(); };
  compile.prefetch = key => compile({kind:"pulmuRead", key}, () => {});
  return compile;
}
