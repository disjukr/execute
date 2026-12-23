// SPDX-License-Identifier: MIT
// Compile the main executable's entry and previously hot RVAs while the
// process worker is starting. These jobs cannot install anything themselves.
// The ordinary loader must still submit the corresponding live instructions.
export function preparePulmu(compile, file, key) {
  if (!key) return;
  // pulmuImageKey has already checked the PE32+ header and section table.
  // Only read file-backed executable bytes. The loader owns virtual padding,
  // page permissions, .pdata boundaries, relocations and import fixups.
  function inspect() {
    const pe = new DataView(file.buffer, file.byteOffset, file.byteLength);
    const nt = pe.getUint32(60, true), opt = nt + 24;
    const table = opt + pe.getUint16(nt + 20, true);
    const end = table + 40 * pe.getUint16(nt + 6, true);
    const sections = [];
    for (let p = table; p < end; p += 40) {
      if (!(pe.getUint32(p+36, true) & 0x20000000)) continue;
      const start = pe.getUint32(p+12, true), length = pe.getUint32(p+16, true);
      const offset = pe.getUint32(p+20, true);
      if (offset + length <= file.byteLength) sections.push({start, length, offset});
    }
    return {entry:pe.getUint32(opt+16, true), size:pe.getUint32(opt+56, true), sections};
  }
  const {entry, size, sections} = inspect();
  const jobs = new Map();
  function schedule(rva, tier, layout) {
    if (!file || !Number.isSafeInteger(rva) || rva < 0 || rva >= size) return;
    const prior = jobs.get(rva);
    if (prior) {
      if (tier !== "tier2" || prior.tier === tier) return;
      prior.ticket?.cancel?.();
    }
    const section = sections.find(s => rva >= s.start && rva - s.start < s.length);
    if (!section) return;
    const delta = rva - section.start, at = section.offset + delta;
    const available = Math.min(section.length - delta, size - rva);
    const offset = Math.min(delta, rva & 4095, 4096 - Math.min(2048, available));
    const length = Math.min(available, 4096 - offset);
    const source = new Uint8Array(file.subarray(at - offset, at + length));
    const job = {source, offset, tier, layout};
    jobs.set(rva, job);
    // Keep our own copy even if a compiler transfers the snapshot.
    job.ticket = compile({kind:"pulmuCompile", key, rva, offset, bytes:source.slice(), ...(tier && {tier}),
      ...(layout && {layout}), reason:rva === entry ? "entry" : "startup"}, result => {
      job.result = result;
      job.ticket = undefined;
      job.receive?.(result);
    });
  }
  if (entry) schedule(entry);
  compile({kind:"pulmuRead", key}, ({rvas,advanced,layouts}) => {
    if (!rvas?.length) return;
    const preferred = new Set(advanced);
    const order = new Map(layouts);
    let index = 0;
    function batch() {
      const deadline = performance.now() + 4;
      while (file && index < rvas.length) {
        const rva = rvas[index++];
        schedule(rva,preferred.has(rva) ? "tier2" : undefined,order.get(rva));
        if (index < rvas.length && performance.now() >= deadline) return setTimeout(batch, 0);
      }
    }
    batch();
  });
  return {
    mapped() { file = null; },
    close() {
      file = null;
      for (const job of jobs.values()) job.ticket?.cancel?.();
      jobs.clear();
    },
    compile(message, receive) {
      const job = message.key === key && jobs.get(message.rva);
      if (!job) return compile(message, receive);
      jobs.delete(message.rva);
      if (message.tier === "tier2" && (job.tier !== "tier2" ||
          job.layout?.length !== message.layout?.length || job.layout?.delta !== message.layout?.delta)) {
        job.ticket?.cancel?.();
        return compile(message,receive);
      }
      const startup = job.result ? "ready" : "pending";
      function finish(result) {
        const {span, prefix = 0, module} = result;
        const disk = job.offset - prefix, live = (message.offset ?? 0) - prefix;
        // A function can end sooner in the mapped image. A relocation or
        // even an image-key collision must never select stale instructions.
        if (module && span > prefix && prefix >= 0 && disk >= 0 && live >= 0 &&
            live + span <= message.bytes.length && disk + span <= job.source.length) {
          let i = 0;
          while (i < span && job.source[disk + i] === message.bytes[live + i]) ++i;
          if (i === span) return receive({...result, startup});
        }
        job.ticket = compile(message, receive);
        return job.ticket;
      }
      if (job.result) return finish(job.result);
      job.receive = finish;
      job.ticket?.raise?.();
      return {raise:() => job.ticket?.raise?.(), cancel:() => job.ticket?.cancel?.()};
    },
  };
}
