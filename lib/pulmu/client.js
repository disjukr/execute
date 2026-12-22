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
  const fraction = opportunities & 4 ? 0.25 : opportunities & 8 ? 0.12 : opportunities & 2 ? 0.08 : 0.04;
  const costMs = Math.max(0.05, (elapsed || 0)*1.5, (wasmBytes || 0)/12000) + (installMs || 0);
  // Short samples can be below timer resolution. Reject outliers from
  // descheduled workers and discount a high fraction of side exits.
  const activeMs = measuredMs > 0 ? Math.min(measuredMs,retired/10000) : retired/1000000;
  const savedMs = activeMs * fraction * (calls / (calls+misses));
  return {costMs,savedMs};
}

export function createPulmuClient(send, trace = false, builtinKeys) {
  const pending = [], slots = new Map(), requested = new Map(), free = [];
  const waiting = new Map();
  let head = 0, installMs = 0;
  let lastRetired = 0n, lastMisses = 0n, invalidated = 0;
  function propose(core, image, rva, range, reason) {
    const pc = image.base + BigInt(rva);
    if (requested.get(pc) === image.key) return;
    const pageOffset = Number(pc & 4095n);
    const offset = Math.min(rva - range.begin, pageOffset);
    const span = offset + Math.min(range.end - rva, 4096 - pageOffset);
    const at = core.linearCode(pc - BigInt(offset), BigInt(span));
    if (!at) return;
    const bytes = new Uint8Array(core.memory.buffer, Number(at), span).slice();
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
      f = new WebAssembly.Instance(module, {env:{memory:core.memory, page:core.pulmuPage}}).exports.f;
      slot = (members ? undefined : prior?.slot) ?? free.pop() ?? core.pulmuTable.grow(1);
    } catch (error) {
      console.warn("Pulmu module unavailable", error);
      return;
    }
    if (members) {
      // A short budget or a cold execute TLB can still use the original.
      if (!core.installPulmuCycle(pc, slot)) {
        free.push(slot);
        return;
      }
      core.pulmuTable.set(slot, f);
      prior.cycle = slot;
      // Only one image's RVAs are meaningful to the persistent profile.
      // A mixed EXE/DLL trace stays local to the observed layout.
      const base = pc - BigInt(prior.rva);
      if (members.every(m => m.pc - BigInt(slots.get(m.pc).rva) === base))
        prior.prediction = members.map(m => [slots.get(m.pc).rva, m.retired]);
      return;
    }
    // Allocation can yield the mapping lease. In particular, a peer
    // terminating this process must still unwind the normal worker path.
    const kind = candidate ? 4 : tier === "tier2" ? 3 : cache === "pack" ? 2 : Number(!!precompiled);
    if (!core.installPulmu(pc, slot, span, prefix, kind, update.entryCharge ?? 0)) {
      if (!prior) free.push(slot);
      return;
    }
    if (prior?.cycle !== undefined) releaseSlot(core, prior.cycle);
    core.pulmuTable.set(slot, f);
    slots.set(pc, {slot, version, rva, span, prefix, tier, opportunities, elapsed, wasmBytes,
      installMs:candidate ? performance.now()-start : 0});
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
    for (const {pc,retired} of plan) {
      const record = slots.get(pc);
      if (!record) {
        const plans = waiting.get(pc) ?? [];
        plans.push(plan);
        waiting.set(pc,plans);
        return;
      }
      if (record.traced || retired > record.span) return;
      cycle.push({pc,retired,record});
    }
    pending.push({cycle,replay:true});
  }

  // The CPU asks for a short sequence only when a new address gets hot.
  // Stop at the first gap. Require two matching laps before compiling.
  let path = [], testing = -1, size = 0;
  function sample(pc, next, retired, record) {
    if (pc === next || !slots.has(next) || record.traced || !retired || retired > record.span ||
        (path.length && path.at(-1).next !== pc && testing === -1)) return false;
    if (testing !== -1) {
      const edge = path[testing];
      if (pc !== edge.pc || next !== edge.next || retired !== edge.retired || record !== edge.record) return false;
      if (++testing < path.length) return true;
      pending.push({cycle:path});
      return false;
    }
    size += record.span + 16;
    if (size > 4096) return false;
    path.push({pc, next, retired, record});
    const start = path.findIndex(edge => edge.pc === next);
    if (start >= 0) {
      path = path.slice(start);
      testing = 0;
    }
    return true;
  }

  // As with initial compilation, only take snapshots between CPU slices
  // while the worker owns the mapping lease.
  function snapshot(core, cycle, replay) {
    const pc = cycle[0].pc;
    const length = cycle.reduce((n, edge) => n + 16 + edge.record.span, 0);
    if (length > 4096) return;
    const bytes = new Uint8Array(length);
    const view = new DataView(bytes.buffer);
    let offset = 0;
    const members = [];
    for (const {pc, retired, record} of cycle) {
      const {span, prefix, version} = record;
      if (record.traced || slots.get(pc) !== record) return;
      const at = core.linearCode(pc - BigInt(prefix), BigInt(span));
      if (!at) return;
      view.setBigUint64(offset, pc, true);
      view.setUint16(offset + 8, prefix, true);
      view.setUint16(offset + 10, Number(retired), true);
      view.setUint32(offset + 12, span, true);
      offset += 16;
      bytes.set(new Uint8Array(core.memory.buffer, Number(at), span), offset);
      offset += span;
      members.push({pc, version, retired:Number(retired)});
    }
    for (const edge of cycle) edge.record.traced = true;
    send({kind:"pulmuTrace", pc, members, bytes, replay}, [bytes.buffer]);
  }

  function releaseSlot(core, slot) {
    core.pulmuTable.set(slot, null);
    free.push(slot);
  }

  function promote(core, {pc,record,profile}) {
    if (slots.get(pc) !== record || record.cycle !== undefined || record.traced) return;
    const {version,span,prefix} = record;
    const at = core.linearCode(pc - BigInt(prefix), BigInt(span));
    if (!at) return;
    const bytes = new Uint8Array(core.memory.buffer,Number(at),span).slice();
    send({kind:"pulmuPromote",pc,version,bytes,offset:prefix,profile},[bytes.buffer]);
  }

  function release(core, pc, record) {
    slots.delete(pc);
    releaseSlot(core, record.slot);
    if (record.cycle !== undefined) releaseSlot(core, record.cycle);
  }

  function unmap(core, {base, size}) {
    const end = base + BigInt(size);
    for (const pc of waiting.keys())
      if (pc >= base && pc < end) waiting.delete(pc);
    for (const pc of requested.keys())
      if (pc >= base && pc < end) requested.delete(pc);
    for (const [pc, record] of slots) {
      if (pc < base || pc >= end) continue;
      core.uninstallPulmu(pc);
      release(core, pc, record);
    }
  }

  function report(core, final = false) {
    if (!trace || (!final && !slots.size && !invalidated)) return;
    const charged = core.threadInstructionCharge();
    if (!charged) return;
    const retired = core.pulmuRetired(), misses = core.pulmuMisses();
    if (!final && retired === lastRetired && misses === lastMisses) return;
    lastRetired = retired;
    lastMisses = misses;
    send({kind:"pulmuStats", installed:slots.size, calls:core.pulmuCalls(), retired,
      cycleRetired:core.pulmuCycleRetired(), precompiledRetired:core.pulmuPrecompiledRetired(),
      packedRetired:core.pulmuPackedRetired(), tier2Retired:core.pulmuTier2Retired(),
      builtinCalls:core.builtinLeafCalls(), charged, misses, invalidated, final,
      cpuMs:core.cpuMs(), pulmuMs:core.pulmuMs(), serviceMs:core.serviceMs(), installMs});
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
    retire(core, pc) {
      const record = slots.get(pc);
      if (!record) return;
      ++invalidated;
      release(core, pc, record);
      requested.delete(pc);
      send({kind:"pulmuRetire", pc, version:record.version});
    },
    observe(pc, next, retired, calls, misses, balance, ms) {
      const record = slots.get(pc);
      if (!record || record.traced || record.cycle !== undefined || record.tier !== "tier1" || !record.opportunities) return 0;
      const estimate = pulmuInvestment(record,retired,calls,misses,ms);
      if (misses > calls || estimate.savedMs < estimate.costMs) return 1;
      const profile = {...estimate, retired, calls, misses, balance, next};
      pending.push({promotion:{pc,record,profile}});
      return 0;
    },
    learn(pc, next, retired, promoted) {
      if (builtinKeys) return 0;
      const record = slots.get(pc);
      if (record && promoted) {
        const hint = {kind:"pulmuLearn", pc, version:record.version, cycle:record.prediction};
        // A tiny successor can stay below the independent JIT threshold
        // even when its caller is hot. Follow just the observed edge.
        if (!slots.has(next) && !requested.has(next)) hint.next = next;
        send(hint);
      }
      if (record && sample(pc, next, retired, record)) return 1;
      path = [];
      size = 0;
      testing = -1;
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
          snapshot(core, update.cycle, update.replay);
          ++head;
        } else if (update.forget) {
          unmap(core,update.forget);
          ++head;
        } else if (update.image) {
          const index = update.index ?? 0;
          if (!index && update.cycles) {
            const {base,size} = update.image;
            for (const plan of update.cycles) {
              if (plan.every(([rva]) => rva < size))
                replay(plan.map(([rva,retired]) => ({pc:base+BigInt(rva), retired})));
            }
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
