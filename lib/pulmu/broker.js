// SPDX-License-Identifier: MIT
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
      foldedLoops:record.foldedLoops, unrolledLoops:record.unrolledLoops, ...(record.linked && {linked:true})};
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
  const imports = new Set();
  const preferences = new WeakMap();
  const snapshots = trace && new WeakMap();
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
  function request(worker, pc, reason = "hot") {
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
      send(worker, {image, reason:compile ? reason : "builtin", rvas:[rva]});
      return;
    }
  }
  // A hint never loads a DLL. Resolve the whole path only after all
  // its images have appeared, then snapshot each live member as usual.
  function resolveImports() {
    if (!imports.size) return;
    const loaded = new Map();
    for (const image of images.values()) loaded.set(image.key,loaded.has(image.key) ? undefined : image);
    for (const item of imports) {
      const {worker,image,plan} = item;
      const {returnRva,forward} = plan;
      if (images.get(image.base) !== image || returnRva >= image.size) {
        imports.delete(item);
        continue;
      }
      const members = [], requests = new Map();
      for (const [rva,count,key] of plan.members) {
        const owner = key ? loaded.get(key) : image;
        if (!owner || rva >= owner.size) break;
        members.push({pc:owner.base+BigInt(rva),retired:BigInt(count)});
        if (!key) continue;
        if (!requests.has(owner)) requests.set(owner,[]);
        requests.get(owner).push(rva);
      }
      if (members.length !== plan.members.length) continue;
      imports.delete(item);
      const end = returnRva === undefined ? undefined : image.base+BigInt(returnRva);
      for (const current of workers()) {
        if (current !== worker) continue;
        let hint = forward ? {importPath:members} : {boundPath:{members,end}};
        for (const [owner,rvas] of requests) {
          send(worker,{image:owner,rvas,...hint,reason:"profile"});
          hint = undefined;
        }
      }
    }
  }
  function learnedLinks(pc,members) {
    if (!members?.length || members[0].pc !== pc) return;
    const first = functions.get(pc);
    const base = pc - BigInt(first.rva);
    const result = [], origins = new Map([[first.key,base]]);
    for (const member of members) {
      const entry = functions.get(member.pc);
      if (!entry || entry.version !== member.version) return;
      const origin = member.pc - BigInt(entry.rva);
      // A key shared by two distinct mappings is ambiguous on relaunch.
      if (origins.has(entry.key) && origins.get(entry.key) !== origin) return;
      origins.set(entry.key,origin);
      result.push(origin === base ? [entry.rva,member.retired] : [entry.rva,member.retired,entry.key]);
    }
    return result;
  }
  function learnedImport(pc, members) {
    if (members?.length !== 2 && members?.length !== 3) return;
    const steps = learnedLinks(pc,members);
    if (!steps || steps.at(-2)[2] || steps.at(-2)[1] !== 1 || steps.at(-1)[1] !== 1) return;
    const [target,,key] = steps.at(-1);
    return {length:steps[0][1],target,key:key ?? functions.get(pc).key,
      ...(steps.length === 3 && {jump:steps[1][0]})};
  }
  // Number the participating images by first use. Only stable keys,
  // relative PCs and instruction bytes go to the shared compiler. The
  // ordered live bases stay here until installation in this worker.
  function portableTrace(message) {
    const {pc,members,bytes,end} = message;
    if (!bytes || members[0]?.pc !== pc) return;
    const {key,rva} = functions.get(pc);
    const base = pc - BigInt(rva);
    const image = images.get(base);
    if (!image || (base & 4095n) || (end !== undefined && (end < base || end >= base+BigInt(image.size)))) return;
    const source = bytes.slice();
    const view = new DataView(source.buffer,source.byteOffset,source.byteLength);
    const ids = new Map([[base,0]]), bases = [], keys = [], normalized = [];
    let at = 0;
    for (const member of members) {
      const entry = functions.get(member.pc);
      const origin = member.pc - BigInt(entry.rva);
      const owner = images.get(origin);
      if (!owner || owner.key !== entry.key || (origin & 4095n) || at + 16 > source.length ||
          view.getBigUint64(at,true) !== member.pc || view.getUint16(at+10,true) !== member.retired) return;
      const prefix = view.getUint16(at+8,true), span = view.getUint32(at+12,true);
      if (prefix > entry.rva || entry.rva-prefix+span > owner.size) return;
      if (!ids.has(origin)) {
        ids.set(origin,ids.size);
        bases.push(origin);
        keys.push(owner.key);
      }
      const address = (BigInt(ids.get(origin)) << 32n) | BigInt(entry.rva);
      view.setBigUint64(at,address,true);
      normalized.push({pc:address,retired:member.retired});
      at += span + 16;
    }
    if (at !== source.length) return;
    return {bases, job:{kind:message.kind, key, rva, tier:"trace", bytes:source, members:normalized,
      replay:message.replay, retarget:!!functions.get(pc).learnedCycle,
      end:end === undefined ? undefined : end-base, forward:message.forward, images:keys}};
  }
  function forget(base) {
    const image = images.get(base);
    if (!image) return;
    images.delete(base);
    for (const item of imports) if (item.image === image) imports.delete(item);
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
  function continuation(worker, pc, record, next) {
    const {callEnd, result, rva} = record;
    if (!callEnd || callEnd >= result.span) return;
    const delta = callEnd - result.prefix;
    const image = images.get(pc-BigInt(rva));
    const target = pc+BigInt(delta);
    if (!delta || !image || rva+delta < 0 || rva+delta >= image.size || target === next) return;
    const prior = functions.get(target);
    if (prior) subscribe(worker,prior);
    else send(worker,{image,reason:"resume",rvas:[rva+delta]});
  }
  function publish(pc, record, reason, result, profile) {
    if (functions.get(pc) !== record) return;
    record.ticket = undefined;
    const {span, prefix = 0, module, error, elapsed, foldedLoops, unrolledLoops, startup, precompiled,
      tier, metrics, cache, opportunities, wasmBytes} = result;
    if (error) console.warn("Pulmu compilation failed", error);
    if (!module) return;
    if (reason === "promote") {
      if (tier !== "tier2" || record.result.span !== span || record.result.prefix !== prefix) return;
      record.version = ++version;
      cancelStaleTraces();
    }
    record.layout = result.layout;
    record.callEnd = result.callEnd;
    record.result = {pc, rva:record.rva, span, prefix, module, version:record.version, precompiled,
      cache, tier, opportunities, elapsed, wasmBytes, entryCharge:result.entryCharge};
    if (record.callEnd && ((reason === "hot" && record.callEnd < span) || reason === "resume"))
      record.result.follow = true;
    const image = images.get(pc-BigInt(record.rva));
    if (image?.main) record.result.main = true;
    if (trace) {
      record.result.imageName = image?.name;
      if (image?.bundled) record.result.packKey = record.key;
      if (result.linked) record.result.linked = true;
    }
    for (const current of workers()) {
      if (!record.subscribers.has(current)) continue;
      send(current, record.result);
      // A return site within an already hot span can itself start a
      // short loop. Prepare one hop without chasing speculative calls.
      if (reason === "hot" && record.callEnd < span) continuation(current,pc,record);
    }
    trace?.({kind:"pulmuCompiled", pc, span, prefix, reason, elapsed, foldedLoops, unrolledLoops,
      startup, precompiled, tier, metrics, cache, profile});
  }
  // Workers may be terminated together at process exit. Keep their latest
  // changed rows here so every final breakdown refers to the same slice
  // as its totals. A slot or PC can be reused by a different translation.
  function statistics(worker, {changes, ...event}) {
    if (!trace) return;
    const snapshot = snapshots.get(worker) ?? {rows:new Map(), next:0};
    if (changes) for (const [id,row] of changes) snapshot.rows.set(id,row);
    if (event.final || event.cpuMs >= snapshot.next) {
      snapshot.next = event.cpuMs + 1000;
      snapshot.last = undefined;
      if (snapshot.rows.size) event.entries = [...snapshot.rows.values()];
    } else snapshot.last = event;
    if (event.final) snapshots.delete(worker);
    else snapshots.set(worker,snapshot);
    trace(event);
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
      resolveImports();
      // The loader can use packaged functions before the JIT has enough
      // samples. Other threads subscribe through their usual hot blocks.
      if (table) {
        const rvas = Object.keys(table).filter(key => !table[key].lazy).map(Number);
        if (rvas.length) send(worker, {image, rvas, reason:"builtin"});
      }
      compile?.({kind:"pulmuRead", key:image.key}, ({rvas,cycles,advanced,paths,layouts,forwards,bound}) => {
        if (!rvas?.length || images.get(image.base) !== image) return;
        if (advanced?.length) preferences.set(image,{advanced:new Set(advanced),layouts:new Map(layouts)});
        for (const current of workers()) {
          if (current !== worker) continue;
          send(worker, {image, rvas, cycles, ...(paths && {paths}), reason:"profile"});
          for (const {rva,jump,length,key,target} of forwards ?? []) {
            const members = [[rva,length]];
            if (jump !== undefined) members.push([jump,1]);
            members.push([target,1,key]);
            imports.add({worker,image,plan:{members,forward:true}});
          }
          for (const plan of bound ?? []) imports.add({worker,image,plan});
          resolveImports();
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
      const preference = preferences.get(image);
      if (preference?.advanced.has(message.rva)) {
        const layout = preference.layouts.get(message.rva);
        message = {...message,tier:"tier2",...(layout && {layout})};
      }
      const receive = result => {
        if (message.tier === "tier2" && !result.module && functions.get(pc) === record && compile) {
          record.ticket = compile({...message,tier:"tier1",layout:undefined}, fallback => publish(pc,record,message.reason,fallback));
        } else publish(pc,record,message.reason,result);
      };
      if (!builtin) {
        record.ticket = build(message,receive);
        return;
      }
      const start = performance.now();
      precompiledPulmu(libraries, {...message, bundled:image.bundled}, packs).then(result => {
        if (functions.get(pc) !== record) return;
        if (result) receive({...result, elapsed:performance.now()-start});
        else record.ticket = build?.(message,receive);
      });
      return;
    }
    if (kind === "pulmuStats") return statistics(worker,message);
    if (kind === "pulmuRetire") {
      if (functions.get(pc)?.version === message.version) {
        functions.get(pc).ticket?.cancel?.();
        functions.delete(pc);
        cancelStaleTraces();
      }
      return;
    }
    if (!compile) return;
    if (kind === "pulmuFollow") {
      const record = functions.get(pc);
      if (record?.result?.follow && record.version === message.version && pc !== message.next)
        request(worker,message.next,"follow");
      return;
    }
    if (kind === "pulmuPromote") {
      const record = functions.get(pc);
      if (!record || record.version !== message.version || record.attempted ||
          record.result?.tier !== "tier1" || !record.result.opportunities ||
          record.result.span !== message.bytes.length || record.result.prefix !== message.offset) return;
      record.attempted = true;
      // Subscribers and new threads continue using the baseline while
      // the lower-priority job runs. Publish only to a live mapping.
      const {bytes,offset,profile} = message;
      let layout;
      if (profile?.length && typeof profile.next === "bigint") {
        // Across images only the instruction count is reusable. Never
        // persist a load address or an inter-image displacement.
        const base = pc - BigInt(record.rva);
        const image = images.get(base);
        const inside = image && profile.next >= base && profile.next < base+BigInt(image.size);
        layout = {length:profile.length,delta:inside ? Number(profile.next-pc) : 0};
      }
      record.ticket = compile({kind:"pulmuCompile",key:record.key,rva:record.rva,bytes,offset,
        ...(layout && {layout}),tier:"tier2",reason:"promote"}, result => publish(pc,record,"promote",result,profile));
      return;
    }
    if (kind === "pulmuTrace") {
      // A path prediction is local to the thread that observed it.
      // Each contributing translation must still be live at installation.
      const valid = () => message.members.every(({pc, version}) => version !== undefined && functions.get(pc)?.version === version);
      if (!valid()) return;
      const job = {valid};
      traces.add(job);
      let portable = portableTrace(message);
      const finish = ({module, error, elapsed, metrics, cache}) => {
        if (!module && portable?.bases.length && valid()) {
          // A direct rel32 branch can depend on the live inter-image
          // distance. It cannot be represented by independent bases.
          portable = undefined;
          job.ticket = compile(message,finish);
          return;
        }
        traces.delete(job);
        if (error) console.warn("Pulmu compilation failed", error);
        if (!module || !valid()) return;
        const inline = message.end !== undefined || message.forward;
        const forwarding = message.forward ? {forward:true} : {};
        for (const current of workers()) {
          if (current !== worker) continue;
          if (portable && cache !== "disk") {
            const record = functions.get(pc);
            record.traceModules ??= new WeakMap();
            record.traceModules.set(worker,module);
          }
          send(worker, {pc, module, members:message.members, ...forwarding,
            ...(portable?.bases.length && {bases:portable.bases}), ...(message.end !== undefined && {end:message.end})});
        }
        trace?.({kind:"pulmuCycle", pc, length:message.members.length, elapsed, metrics,
          replay:!!message.replay, ...forwarding, ...(inline && {inline:true}), ...(cache && {cache})});
      };
      job.ticket = compile(portable?.job ?? message,finish);
      return;
    }
    if (kind === "pulmuLearn") {
      const record = functions.get(pc);
      if (!record || record.version !== message.version) return;
      if (message.next !== undefined) request(worker, message.next);
      const update = !!record.learned;
      // A short return site often stays below the independent JIT
      // threshold. Follow a hot caller's unique continuation once,
      // without reading the guest's stack or predicting a callee.
      const cycle = message.cycle ?? learnedLinks(pc,message.foreign);
      if (!update && !cycle && !message.forward) continuation(worker,pc,record,message.next);
      const advanced = record.result?.tier === "tier2";
      const forward = learnedImport(pc,message.forward);
      // The first hot path is the best startup hint. Later phases earn
      // their own binaries without evicting the path used at launch.
      const path = cycle || forward;
      const first = path && !record.learnedCycle;
      const module = path && record.traceModules?.get(worker);
      if (update && !first && !module && (!advanced || record.learnedTier)) return;
      if (advanced) record.learnedTier = true;
      record.learned = true;
      if (first) record.learnedCycle = true;
      compile({kind, key:record.key, rva:record.rva, cycle:first ? cycle : undefined, update,
        ...(first && forward && {forward}),
        ...(advanced && record.layout && {layout:record.layout}),
        ...(first && message.returnRva !== undefined && {returnRva:message.returnRva}), ...(advanced && {tier:"tier2"})}, ({stored, cached, cachedTrace}) => {
        if (stored) trace?.({kind:"pulmuProfiled", pc, cached, ...(cachedTrace && {cachedTrace})});
      }, record.result?.module, module);
      if (path) record.traceModules?.delete(worker);
      return;
    }
  }
  update.hot = request;
  update.close = () => {
    if (snapshots) for (const worker of workers()) {
      const snapshot = snapshots.get(worker);
      if (snapshot?.last && snapshot.rows.size)
        trace({...snapshot.last,entries:[...snapshot.rows.values()]});
      snapshots.delete(worker);
    }
    prepared?.close?.();
    for (const record of functions.values()) record.ticket?.cancel?.();
    functions.clear();
    images.clear();
    imports.clear();
    cancelStaleTraces();
  };
  return update;
}
