// SPDX-License-Identifier: MIT
import { samePulmuPage } from "../memory/page-key.mjs";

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

function pulmuPriority({reason, tier}) {
  if (reason === "hot") return 0;
  if (reason === "startup") return 1;
  return tier === "tier2" ? 3 : 2;
}

// A profitable translation can move at most half a priority class.
// This keeps aging effective even when predictions are noisy or a
// warm job keeps collecting new subscribers.
function pulmuEstimate(message) {
  const {costMs,savedMs}=message.forecast ?? {};
  if (!(costMs>0) || !Number.isFinite(costMs) ||
      !(savedMs>=0) || !Number.isFinite(savedMs)) return;
  // A paid-back private version can advance by up to one more ms
  // inside the same class. Never turn profile confidence into work.
  const credit=message.passPlan && message.forecast.paid===true ? 1 : 0;
  return {costMs,savedMs,advance:Math.min(8,credit+2*Math.log2(1+savedMs/costMs))};
}

export function createPulmuCompiler(start, {
  measure = false, onJob, cores = globalThis.navigator?.hardwareConcurrency ?? 1, guestLoad = () => 0,
  maxWorkers = Infinity, awaitReady = false, reportReady = false,
} = {}) {
  if (maxWorkers !== Infinity && (!Number.isSafeInteger(maxWorkers) || maxWorkers < 1))
    throw RangeError("Invalid compiler worker limit");
  const pool = new Set(), pending = new Map(), saves = new Map();
  const queues = [new Set(), new Set(), new Set(), new Set()];
  const compiling = new Map();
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
      const {reason,tier} = job.message;
      onJob({kind:"pulmuJob",outcome,elapsed:elapsed ?? 0,promotion:reason === "promote",
        ...(job.estimate && {costMs:job.estimate.costMs,savedMs:job.estimate.savedMs}),
        ...(result.metrics && {
          metrics:result.metrics, subscribers:job.listeners.size, sourceBytes:job.message.bytes.length,
        }),
        tier});
    }
    if (!job.listeners.size) return;
    let shared = false;
    for (const {notify} of job.listeners) {
      notify(shared ? {...result, cache:"joined", metrics:undefined, elapsed:0} : result);
      shared = true;
    }
    job.listeners.clear();
  }

  function saved(slot, id) {
    const write = saves.get(id);
    if (write?.slot !== slot) return;
    saves.delete(id);
    write.resolve();
  }

  function stop(slot) {
    for (const [id,write] of saves) if (write.slot === slot) saved(slot,id);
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
        if (data.kind === "pulmuCacheSettled") return saved(slot,data.id);
        const request = pending.get(data.id);
        if (request?.slot !== slot) return;
        pending.delete(data.id);
        if (data.cachePending) {
          const write = {slot};
          write.done = new Promise(resolve => { write.resolve = resolve; });
          saves.set(data.id,write);
          delete data.cachePending;
        }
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
    if (message.windows || hash===undefined ||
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
    if (cached?.hash!==hash || !samePulmuPage(cached.bytes,bytes)) return upload();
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
      if (++slot.uses === 4 && awaitReady && running === pool.size && canGrow &&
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
        if (measure && result.metrics) {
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
    if (failed) { receive({}); return; }
    // Only the baseline broker supplies a coverage key. Control-flow
    // profiles affect layout and discovery. Every indirect transfer is
    // still checked against the actual PC, so a superset of roots can
    // serve another request with different local observations.
    const covering = !exact && message.tier === "tier1" && !message.windows && message.coverage;
    const key = covering ? "baseline:"+covering : message.tier+":"+message.rva+":"+message.key;
    const jobs = compiling.get(key) ?? new Set();
    let job;
    for (const other of jobs) {
      const old = other.message;
      if (covering && !message.entries.every(pc=>old.entries.includes(pc))) continue;
      if (samePulmuPage(message.bytes, old.bytes)) { job = other; break; }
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

  // Overlap loading the first compiler with guest startup. Do not
  // fabricate a job or retry a failed worker on every new process.
  schedule.prepare = () => { if (!failed && !pool.size) spawn(); };
  // A single deadline covers delivered code and profile writes. Cache
  // storage is optional. Never strand the owner on a stalled database.
  schedule.flush = ({profiles, timeout = 2000} = {}) => {
    if (!saves.size && !profiles) return;
    const writes = Array.from(saves.values(),write => write.done);
    if (profiles) writes.push(profiles);
    return new Promise(resolve => {
      const timer = setTimeout(resolve,timeout);
      Promise.allSettled(writes).then(() => {
        clearTimeout(timer);
        resolve();
      });
    });
  };
  return schedule;
}
