// SPDX-License-Identifier: MIT
// Read only under the process worker's mapping lease. A function range is
// a scheduling hint. The CPU checks execute permission and the generated
// function checks the live bytes on every call.
export function pulmuRange(core, image, rva) {
  const { base, size, unwind, unwindSize } = image;
  if (!Number.isSafeInteger(rva) || rva < 0 || rva >= size) return null;
  const leaf = { begin: rva, end: size, unwind: false };
  // IMAGE_RUNTIME_FUNCTION_ENTRY records are sorted by BeginAddress.
  // Missing or unusable unwind information is normal for leaf functions.
  if (!unwind || unwindSize % 12 || unwind + unwindSize > size) return leaf;
  let lo = 0, hi = unwindSize / 12;
  while (lo < hi) {
    const mid = Math.floor((lo + hi) / 2);
    const at = core.linearRead(base + BigInt(unwind + mid * 12), 8n);
    if (!at) return leaf;
    const view = new DataView(core.memory.buffer, Number(at), 8);
    const begin = view.getUint32(0, true), end = view.getUint32(4, true);
    if (end <= begin || end > size) return leaf;
    if (rva < begin) hi = mid;
    else if (rva >= end) lo = mid + 1;
    else return { begin, end, unwind: true };
  }
  return leaf;
}

// Forecast one more observation window. Static fractions are deliberately
// estimates: reward scans and loops more than an arbitrary CFG. Include
// native compilation and installation, even after an in-memory cache hit.
export function pulmuInvestment(record, retired, calls, misses, measuredMs) {
  const {opportunities, elapsed, installMs, wasmBytes} = record;
  const fraction = opportunities & 32 ? 0.4 : opportunities & 4 ? 0.25 : opportunities & 8 ? 0.12 : opportunities & 2 ? 0.08 : 0.04;
  const costMs = Math.max(0.05, (elapsed || 0)*1.5, (wasmBytes || 0)/12000) + (installMs || 0);
  // Short samples can be below timer resolution. Reject outliers from
  // descheduled workers and discount a high fraction of side exits.
  const activeMs = measuredMs > 0 ? Math.min(measuredMs,retired/10000) : retired/1000000;
  const savedMs = activeMs * fraction * (calls / (calls+misses));
  return {costMs,savedMs};
}

export function createPulmuClient(send, trace = false, builtinKeys) {
  const pending = [], slots = new Map(), requested = new Map(), free = [];
  const waiting = new Map(), incoming = new Map();
  const archived = trace ? [] : null;
  let counterId = 0;
  let head = 0, installMs = 0;
  let lastRetired = 0n, lastMisses = 0n, invalidated = 0;
  // Adjacent executable pages need not have adjacent physical backing.
  // Selection can use the first page alone. Promotion and path formation
  // need every byte of the translation they are replacing.
  function readCode(core, start, span, partial = false, target) {
    const first = Math.min(4096 - Number(start & 4095n), span);
    const head = core.linearCode(start, BigInt(first));
    if (!head) return;
    let tail;
    if (span > first) {
      tail = core.linearCode(start + BigInt(first), BigInt(span-first));
      if (!tail && !partial) return;
    }
    const bytes = target ?? new Uint8Array(tail ? span : first);
    bytes.set(new Uint8Array(core.memory.buffer, Number(head), first));
    if (tail) bytes.set(new Uint8Array(core.memory.buffer, Number(tail), span-first), first);
    return bytes;
  }
  function propose(core, image, rva, range, reason) {
    const pc = image.base + BigInt(rva);
    if (requested.get(pc) === image.key) return;
    const pageOffset = Number(pc & 4095n);
    // For very long functions keep room for both forward and backward
    // edges at an interior entry near the end of a page.
    const offset = Math.min(rva - range.begin, pageOffset, 4096 - Math.min(2048, range.end - rva));
    const span = Math.min(offset + range.end - rva, 4096);
    const bytes = readCode(core, pc - BigInt(offset), span, true);
    if (!bytes) return;
    requested.set(pc, image.key);
    send({kind:"pulmuCompile", pc, rva, key:image.key, mapping:image.mapping, reason, offset, bytes}, [bytes.buffer]);
  }

  function choose(core, image, rva, reason) {
    const range = pulmuRange(core, image, rva);
    if (!range) return;
    if (!builtinKeys && range.begin !== rva)
      propose(core, image, range.begin, range, "pdata");
    propose(core, image, rva, range, reason);
  }

  // The pointer is valid only until the next change to the dispatch
  // table. Copy values now, including translations about to be replaced.
  function counters(core, pc, record, at = Number(core.pulmuEntryStats(pc))) {
    if (!at) return;
    const buffer = core.memory.buffer;
    const [calls,retired,misses,traced,longest] = new BigUint64Array(buffer,at,5);
    if (!calls && !misses) return;
    const elapsed = new Float64Array(buffer,at+40,1)[0];
    const [skipped,shortBudget] = new BigUint64Array(buffer,at+80,2);
    const {image,rva,tier,cache,linked} = record;
    const row = {pc,image,rva,tier,cache,linked,calls,retired,misses,traced,longest,elapsed,skipped,shortBudget};
    if (record.packKey && calls && (cache === "pack" || record.hot)) {
      const [length,balance] = new BigUint64Array(buffer,at+48,2);
      row.training = {key:record.packKey,length:Number(length),balance,...(record.hot && {hot:true})};
    }
    return [record.counterId,row];
  }

  function archive(core,pc,record) {
    if (!trace) return;
    const row = counters(core,pc,record);
    if (row) archived.push(row);
  }

  function install(core, update) {
    const {pc, rva, span, prefix = 0, module, version, members, precompiled, cache, tier,
      opportunities, elapsed, wasmBytes} = update;
    if (!module) return;
    const prior = slots.get(pc);
    if (members && (!prior || prior.cycle !== undefined || members[0]?.pc !== pc ||
        !members.every(m => slots.get(m.pc)?.version === m.version))) return;
    const candidate = tier === "tier1" && !!opportunities;
    const start = candidate && performance.now();
    let f, slot;
    try {
      const env = {memory:core.memory,page:core.pulmuPage};
      update.bases?.forEach((base,i) => { env[i+1] = base; });
      f = new WebAssembly.Instance(module, {env}).exports.f;
      slot = (members ? undefined : prior?.slot) ?? free.pop() ?? core.pulmuTable.grow(1);
    } catch (error) {
      console.warn("Pulmu module unavailable", error);
      return;
    }
    if (members) {
      // A short budget or a cold execute TLB can still use the original.
      const inlineLength = update.forward ? (members.length === 3 ? members[0].retired+2 : 2) :
        update.end === undefined ? 0 : members[0].retired+members[1].retired;
      const traceLength = inlineLength || members.reduce((sum,m)=>sum+m.retired,0);
      if (!core.installPulmuCycle(pc, slot, traceLength, !!inlineLength)) {
        free.push(slot);
        return;
      }
      core.pulmuTable.set(slot, f);
      prior.cycle = slot;
      prior.inlineLength = inlineLength;
      prior.traceLength = traceLength;
      prior.members = members;
      prior.inlineSample = undefined;
      // The broker can turn live member versions into image keys and RVAs
      // once the trace has independently earned a launch hint.
      const base = pc - BigInt(prior.rva);
      if (update.forward) prior.forward = members;
      else if (update.bases) prior.foreign = members;
      else if (members.every(m => m.pc - BigInt(slots.get(m.pc).rva) === base))
        prior.prediction = members.map(m => [slots.get(m.pc).rva, m.retired]);
      if ((prior.prediction || prior.foreign) && inlineLength) prior.returnRva = Number(update.end - base);
      return;
    }
    // Allocation can yield the mapping lease. In particular, a peer
    // terminating this process must still unwind the normal worker path.
    const kind = candidate ? (opportunities & 32 ? 5 : update.follow ? 6 : 4) :
      tier === "tier2" ? 3 : cache === "pack" ? 2 : Number(!!precompiled);
    const previous = trace && prior && counters(core,pc,prior);
    if (!core.installPulmu(pc, slot, span, prefix, kind, update.entryCharge ?? 0)) {
      if (!prior) free.push(slot);
      return;
    }
    core.pulmuTable.set(slot, f);
    const installed = {slot, version, rva, span, prefix, tier, opportunities, elapsed, wasmBytes, main:update.main,
      installMs:candidate ? performance.now()-start : 0};
    if (opportunities & 32) installed.from = incoming.get(pc);
    incoming.delete(pc);
    if (trace) {
      if (previous) archived.push(previous);
      installed.counterId = ++counterId;
      installed.image = update.imageName;
      installed.cache = cache;
      installed.packKey = update.packKey;
      installed.linked = !!update.linked;
    }
    slots.set(pc,installed);
    // A peer may have upgraded our fallback after this thread linked a
    // local trace. Both translations still check their own source bytes.
    if (prior?.cycle !== undefined) {
      const {cycle,inlineLength,traceLength,prediction,returnRva,forward,foreign} = prior;
      if (span === prior.span && prefix === prior.prefix && core.installPulmuCycle(pc,cycle,traceLength,!!inlineLength))
        Object.assign(installed,{cycle,inlineLength,traceLength,prediction,returnRva,forward,foreign,members:prior.members});
      else releaseSlot(core,cycle);
    }
    const plans = waiting.get(pc);
    if (plans) {
      waiting.delete(pc);
      for (const plan of plans) replay(plan);
    }
  }

  // Rebuild hot cycles as soon as their individual functions are ready.
  // Always recheck the whole plan after waiting for a missing member.
  function replay(plan) {
    const cycle = [];
    for (const {pc,retired} of plan.members) {
      const record = slots.get(pc);
      if (!record) {
        const plans = waiting.get(pc) ?? [];
        plans.push(plan);
        waiting.set(pc,plans);
        return;
      }
      if (record.cycle !== undefined || retired > record.span) return;
      cycle.push({pc,retired,record});
    }
    pending.push({cycle,replay:true,end:plan.end,forward:plan.forward});
  }

  // Only a second matching observation after a profitable, stable vote
  // can link a caller to a callee. Keep the actual return address and
  // instruction counts, never register arguments or guest data.
  let caller, continuation;
  function targetCost(target) {
    return Math.max(target.span/100,(target.wasmBytes || 0)/12000);
  }
  // A shared jump may have no majority destination across all callers.
  // Require two matching observations from this particular call site,
  // including the target's live version. Never rely on a register value
  // remaining fixed across calls.
  function sampleJump(first,pc,next,record) {
    const owner = first.record;
    const target = slots.get(next);
    if (!target || target.cycle !== undefined || target.opportunities & 32 ||
        first.pc === next || first.retired >= 64n || owner.span+record.span+target.span+48 > 4096) return;
    const prior = owner.inlineSample;
    if (owner.inlineTarget === pc && owner.inlineBudget >= targetCost(target) &&
        prior?.version === record.version && prior.target === target.version &&
        prior.end === next && prior.callCount === first.retired) {
      pending.push({cycle:[first,{pc,retired:1n,record},{pc:next,retired:1n,record:target}],forward:true});
    }
    owner.inlineSample = {version:record.version,target:target.version,end:next,callCount:first.retired};
  }
  function sampleCall(pc, next, retired, record) {
    if (continuation) {
      const {job,target} = continuation;
      continuation = undefined;
      // Snapshot the complete return-site CFG if it led back to this
      // caller. Its branches need not have the same length on every lap.
      if (pc === job.end && target === record && record.cycle === undefined &&
          next === job.cycle[0].pc && retired && retired <= record.span)
        job.cycle.push({pc,retired,record});
    }
    const first = caller;
    caller = undefined;
    if (first?.next === pc && record && record.version === first.version &&
        record.cycle === undefined && retired && retired <= record.span) {
      const owner = first.record;
      if (slots.get(first.pc) !== owner || owner.cycle !== undefined || owner.triedTrace) return;
      if ((record.opportunities & 32) && retired === 1n)
        return sampleJump(first,pc,next,record);
      const offset = next - first.pc + BigInt(owner.prefix);
      if (next !== first.pc && next !== pc && offset > 0n && offset <= BigInt(owner.span)) {
        const prior = owner.inlineSample;
        if (owner.inlineTarget === pc && prior?.version === record.version && prior.end === next &&
            prior.retired === retired && prior.callCount === first.retired) {
          const job = {cycle:[first,{pc,retired,record}],end:next};
          pending.push(job);
          const target = slots.get(next);
          if (target && target.cycle === undefined && first.retired+retired <= 64n &&
              owner.span+record.span+target.span+48 <= 4096) continuation = {job,target};
        }
        owner.inlineSample = {version:record.version,end:next,retired,callCount:first.retired};
      }
    }
    if (!(record?.opportunities & 16) || record.triedTrace || record.cycle !== undefined ||
        pc === next || !retired || retired > record.span) return;
    const callee = slots.get(next);
    if (callee && callee.cycle === undefined && record.span+callee.span+32 <= 4096)
      caller = {pc,next,retired,record,version:callee.version};
  }

  // The CPU asks for a short sequence only when a new address gets hot.
  // Stop at the first gap. Require two matching laps before compiling.
  let path = [], testing = -1, size = 0, extending = false;
  function sample(pc, next, retired, record) {
    if (pc === next || !slots.has(next) || record.cycle !== undefined || !retired || retired > record.span ||
        (path.length && path.at(-1).next !== pc && testing === -1)) return false;
    if (testing !== -1) {
      const edge = path[testing];
      if (pc !== edge.pc || retired !== edge.retired || record !== edge.record) return false;
      if (next === edge.next) {
        if (++testing < path.length) return true;
        pending.push({cycle:path});
        return false;
      }
      // A shared jump can alternate between several callees within a
      // longer repeating sequence. Keep the matching prefix and try a
      // full second lap from the original head. The snapshot, including
      // repeated entries, must still fit in the compiler's input.
      if (!(record.opportunities & 32) || retired !== 1n) return false;
      path = path.concat(path.slice(0,testing));
      size = path.reduce((bytes,e) => bytes+16+e.record.span,0);
      testing = -1;
      extending = true;
    }
    size += record.span + 16;
    if (size > 4096) return false;
    path.push({pc, next, retired, record});
    const start = extending ? (path[0].pc === next ? 0 : -1) : path.findIndex(edge => edge.pc === next);
    if (start >= 0) {
      path = path.slice(start);
      testing = 0;
    }
    return true;
  }

  // As with initial compilation, only take snapshots between CPU slices
  // while the worker owns the mapping lease.
  function snapshot(core, cycle, replay, end, forward) {
    // A closed cycle has no intrinsic start. Anchor a mixed cycle at a
    // stable EXE entry so one app's paths do not compete for the same
    // system DLL profile. Rotation preserves every observed edge.
    if (!replay && !forward && end === undefined) {
      let first = -1;
      for (let i=0;i<cycle.length;++i) {
        if (cycle[i].record.main && (first < 0 || cycle[i].pc < cycle[first].pc)) first = i;
      }
      if (first > 0) cycle = cycle.slice(first).concat(cycle.slice(0,first));
    }
    const pc = cycle[0].pc;
    if (cycle[0].record.triedTrace) return;
    const length = cycle.reduce((n, edge) => n + 16 + edge.record.span, 0);
    if (length > 4096) return;
    const bytes = new Uint8Array(length);
    const view = new DataView(bytes.buffer);
    let offset = 0;
    const members = [];
    for (const {pc, retired, record} of cycle) {
      const {span, prefix, version} = record;
      if (record.cycle !== undefined || slots.get(pc) !== record) return;
      view.setBigUint64(offset, pc, true);
      view.setUint16(offset + 8, prefix, true);
      view.setUint16(offset + 10, Number(retired), true);
      view.setUint32(offset + 12, span, true);
      offset += 16;
      if (!readCode(core, pc - BigInt(prefix), span, false, bytes.subarray(offset,offset+span))) return;
      offset += span;
      members.push({pc, version, retired:Number(retired)});
    }
    cycle[0].record.triedTrace = true;
    send({kind:"pulmuTrace", pc, members, bytes, replay, end, ...(forward && {forward:true})}, [bytes.buffer]);
  }

  function releaseSlot(core, slot) {
    core.pulmuTable.set(slot, null);
    free.push(slot);
  }

  function promote(core, {pc,record,profile}) {
    if (slots.get(pc) !== record || record.cycle !== undefined) return;
    const {version,span,prefix} = record;
    const bytes = readCode(core, pc - BigInt(prefix), span);
    if (!bytes) return;
    send({kind:"pulmuPromote",pc,version,bytes,offset:prefix,profile},[bytes.buffer]);
  }

  function release(core, pc, record) {
    slots.delete(pc);
    releaseSlot(core, record.slot);
    if (record.cycle !== undefined) releaseSlot(core, record.cycle);
  }

  // The regular entry remains callable and can collect a different path
  // after a fresh heat window. Forget every sample tied to the old path.
  function unlink(core, record) {
    if (record.cycle === undefined) return;
    releaseSlot(core,record.cycle);
    record.cycle = record.members = record.prediction = record.returnRva = record.forward = record.foreign = undefined;
    record.inlineSample = record.inlineTarget = record.inlineBudget = record.samples = record.triedTrace = undefined;
  }

  function unmap(core, {base, size}) {
    const end = base + BigInt(size);
    const inside = pc => pc >= base && pc < end;
    for (const [pc,plans] of waiting) {
      const keep = plans.filter(plan => !plan.members.some(member => inside(member.pc)));
      if (keep.length) waiting.set(pc,keep);
      else waiting.delete(pc);
    }
    for (const [pc,from] of incoming)
      if (inside(pc) || inside(from.pc)) incoming.delete(pc);
    for (const pc of requested.keys())
      if (pc >= base && pc < end) requested.delete(pc);
    for (const [pc, record] of slots) {
      if (record.from && inside(record.from.pc)) record.from = undefined;
      if (!inside(pc)) {
        if (record.members?.some(m=>inside(m.pc))) {
          core.uninstallPulmuCycle(pc);
          unlink(core,record);
          ++invalidated;
        }
        continue;
      }
      archive(core,pc,record);
      core.uninstallPulmu(pc);
      release(core, pc, record);
    }
  }

  function report(core, final = false) {
    if (!trace || (!final && !slots.size && !invalidated && !archived.length)) return;
    const charged = core.threadInstructionCharge();
    if (!charged) return;
    const retired = core.pulmuRetired(), misses = core.pulmuMisses();
    if (!final && retired === lastRetired && misses === lastMisses) return;
    lastRetired = retired;
    lastMisses = misses;
    const cpuMs = core.cpuMs();
    // A peer can end this worker before it publishes another snapshot.
    // Forward only changed counters alongside the corresponding totals.
    const changes = archived.splice(0);
    let at = slots.size ? Number(core.pulmuChangedStats()) : 0;
    while (at) {
      const [pc,next] = new BigUint64Array(core.memory.buffer,at+64,2);
      changes.push(counters(core,pc,slots.get(pc),at));
      at = Number(next);
    }
    send({kind:"pulmuStats", installed:slots.size, calls:core.pulmuCalls(), retired,
      cycleRetired:core.pulmuCycleRetired(), precompiledRetired:core.pulmuPrecompiledRetired(),
      inlinedRetired:core.pulmuInlinedRetired(),
      packedRetired:core.pulmuPackedRetired(), tier2Retired:core.pulmuTier2Retired(),
      builtinCalls:core.builtinLeafCalls(), charged, misses, invalidated, final,
      cpuMs, pulmuMs:core.pulmuMs(), serviceMs:core.serviceMs(), installMs,
      ...(changes.length && {changes})});
  }

  return {
    trace,
    builtinsOnly:!!builtinKeys,
    image(core, image) {
      if (builtinKeys && (!image.bundled || !builtinKeys.includes(image.key))) return;
      send({kind:"pulmuImage", image});
      if (!builtinKeys && image.main && image.entry) choose(core, image, image.entry, "entry");
    },
    forget(base) { send({kind:"pulmuForget", base}); },
    retire(core, pc, traceOnly = false) {
      const record = slots.get(pc);
      if (!record) return;
      ++invalidated;
      if (traceOnly) {
        unlink(core,record);
        return;
      }
      archive(core,pc,record);
      release(core, pc, record);
      requested.delete(pc);
      send({kind:"pulmuRetire", pc, version:record.version});
    },
    observe(pc, next, retired, calls, misses, balance, ms, length) {
      const record = slots.get(pc);
      if (!record || record.cycle !== undefined || record.tier !== "tier1" || !record.opportunities) return 0;
      const estimate = pulmuInvestment(record,retired,calls,misses,ms);
      if (misses > calls || estimate.savedMs < estimate.costMs) return 1;
      if (record.opportunities & 32) {
        if (record.triedTrace || length !== 1 || balance <= calls / 2 || calls < 2 || pc === next) return 0;
        const target = slots.get(next);
        if (!target) return 1;
        if (target.cycle !== undefined || target.opportunities & 32 || record.span+target.span+32 > 4096) return 0;
        // Recompile the entire destination CFG. A single retired count
        // cannot describe the variable-length body of a string routine.
        if (estimate.savedMs < estimate.costMs + targetCost(target)) return 1;
        const cycle = [{pc,retired:1n,record},{pc:next,retired:1n,record:target}];
        const from = record.from;
        const source = from && slots.get(from.pc);
        if (source && source.version === from.version && source.cycle === undefined && !source.triedTrace && from.pc !== next &&
            from.retired <= source.span && source.span+record.span+target.span+48 <= 4096)
          cycle.unshift({...from,record:source});
        pending.push({cycle,forward:true});
        return 0;
      }
      if ((record.opportunities & 16) && !record.triedTrace && balance > calls / 2 &&
          calls > 1 && next !== pc && slots.has(next) && (record.samples ?? 0) < 2) {
        record.inlineTarget = next;
        record.inlineBudget = estimate.savedMs - estimate.costMs;
        record.samples = (record.samples ?? 0) + 1;
        return 3; // continue observing and sample the next pair now
      }
      if (!(record.opportunities & 15)) return 0;
      const profile = {...estimate, retired, calls, misses, balance, next};
      if ((record.opportunities & 1) && length > 0 && length <= record.span && balance > calls / 2 && calls > 1)
        profile.length = length;
      pending.push({promotion:{pc,record,profile}});
      return 0;
    },
    learn(pc, next, retired, promoted) {
      if (builtinKeys) return 0;
      const record = slots.get(pc);
      if (promoted === 2) {
        if (record && !slots.has(next) && !requested.has(next))
          send({kind:"pulmuFollow",pc,version:record.version,next});
        return 0;
      }
      if (record && promoted) {
        // Only train independently callable hot regions. A backward
        // prefix may cover bytes before the selected entry RVA.
        if (trace && record.packKey && !record.prefix && record.cycle === undefined) record.hot = true;
        const successor = slots.get(next);
        if (pc !== next && retired > 0n && retired < 64n && retired <= record.span) {
          if (successor?.opportunities & 32) successor.from = {pc,retired,version:record.version};
          // A single-instruction jump can get hot much later than the
          // caller. Keep the candidate while its first translation arrives.
          else if (!successor && (record.opportunities & 16 || record.tier === "tier2"))
            incoming.set(next,{pc,retired,version:record.version});
        }
        const hint = {kind:"pulmuLearn", pc, version:record.version, cycle:record.prediction};
        if (record.forward) hint.forward = record.forward;
        if (record.foreign) hint.foreign = record.foreign;
        if (record.returnRva !== undefined) hint.returnRva = record.returnRva;
        // A tiny successor can stay below the independent JIT threshold
        // even when its caller is hot. Follow just the observed edge.
        if (!slots.has(next) && !requested.has(next)) hint.next = next;
        send(hint);
      }
      sampleCall(pc,next,retired,record);
      if (record && sample(pc, next, retired, record)) return 1;
      path = [];
      size = 0;
      testing = -1;
      extending = false;
      // A call at the end of a matching lap (or at a gap) must not
      // start the same observation again. A fresh heat notification
      // or a profitable call vote can always request a new sample.
      caller = continuation = undefined;
      return 0;
    },
    enqueue(message) { pending.push(message); },
    install(core, deadline = Infinity) {
      // A long profile shares the worker's normal slice with guest work.
      // Finish at least one item, then resume from the same RVA next slice.
      while (head < pending.length) {
        const update = pending[head];
        if (update.promotion) {
          promote(core,update.promotion);
          ++head;
        } else if (update.cycle) {
          if (continuation?.job === update) continuation = undefined;
          snapshot(core, update.cycle, update.replay, update.end, update.forward);
          ++head;
        } else if (update.forget) {
          unmap(core,update.forget);
          ++head;
        } else if (update.image) {
          const index = update.index ?? 0;
          if (!index && update.importPath) replay({members:update.importPath,forward:true});
          if (!index && update.boundPath) replay(update.boundPath);
          if (!index && (update.cycles || update.paths)) {
            const {base,size} = update.image;
            function restore(plan, returnRva) {
              if (!plan.every(([rva]) => rva < size) || returnRva >= size) return;
              const members = plan.map(([rva,retired]) => ({pc:base+BigInt(rva), retired}));
              replay({members,end:returnRva === undefined ? undefined : base+BigInt(returnRva)});
            }
            for (const plan of update.cycles ?? []) restore(plan);
            for (const plan of update.paths ?? []) restore(plan.members,plan.returnRva);
          }
          choose(core, update.image, update.rvas[index], update.reason);
          update.index = index + 1;
          if (update.index >= update.rvas.length) ++head;
        } else {
          const start = trace && performance.now();
          install(core, update);
          if (trace) installMs += performance.now() - start;
          ++head;
        }
        if (head < pending.length && performance.now() >= deadline) break;
      }
      if (head === pending.length) {
        pending.length = 0;
        head = 0;
      }
      report(core);
    },
    report,
  };
}
