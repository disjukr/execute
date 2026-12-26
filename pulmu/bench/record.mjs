// SPDX-License-Identifier: MIT
import {PC, STOP, LOCK} from "../runtime/js/flat.mjs";
import {PagedCpu} from "../runtime/js/paged.mjs";

// The private test worker inlines this function next to PagedCpu. The prefix
// executes once, on the live frame. Mark pages before their first access,
// including writes, so that a later read cannot overwrite their input bytes.
// Keep the production page service in charge of permissions and side effects.
export function recordSlice(module, config, budget, limit = 8192) {
  const {space, frame = 0n} = config;
  const memory = space.memory;
  const mappings = new Map(), pages = new Map();
  const mask = ~4095n;
  const tags = space.tagOffset && new BigUint64Array(memory.buffer,
    Number(frame)+space.tagOffset,128);
  const low = !config.longMode && space.lowPages?.();
  const direct = low && new Uint32Array(memory.buffer,Number(low),1<<20);
  // Observe eligibility from the process after its normal page walk.
  // Store rights and direct-index membership only, never host addresses.
  function privateAccess(base, physical, access) {
    if (!tags || (access !== 1 && access !== 2)) return 0;
    const slot = Number(((base >> 12n) ^ (base >> 18n)) & 63n);
    const tag = tags[slot];
    if ((tag & mask) !== base || tags[slot+64] !== physical || !(Number(tag & 3n) & access)) return 0;
    const rights = Number(tag & 3n);
    if (rights === 3 && direct && base < 0x100000000n && physical &&
        direct[Number(base >> 12n)] === Number(physical >> 12n)) return 7;
    return rights;
  }
  const inputs = [], written = [];
  let stable = true, count = 0, inputBytes = 0;
  const encode = bytes => bytes.toBase64();
  // Compare to the state *after* this CPU's last store. Only apply an
  // external write at the next instruction that can see it (or at exit).
  // Changes concurrent with a store can still fail exact replay.
  function observe(backing, words, at) {
    const {shadow, index} = backing;
    for (let i=0; i<1024; ++i) {
      if (words[i] === shadow[i]) continue;
      const first = i++;
      while (i<1024 && words[i] !== shadow[i]) ++i;
      const offset = first * 4, length = i * 4 - offset;
      inputBytes += length;
      if (backing.exec || inputs.length >= 1024 || inputBytes > 65536) {
        stable = false;
        return;
      }
      const bytes = new Uint8Array(shadow.buffer, offset, length);
      const old = encode(bytes);
      shadow.set(words.subarray(first,i),first);
      backing.external = true;
      inputs.push([at,index,offset,old,encode(bytes)]);
    }
  }
  function snapshot(offset) {
    return new Uint8Array(memory.buffer, Number(offset), 4096).slice();
  }
  function page(va, access) {
    const translation = space.page(va, access);
    if (translation === -1n) return translation;
    const physical = translation & mask, base = BigInt.asUintN(64, va) & mask;
    // A write notification on an executable alias is not a stable window.
    if (physical !== translation) stable = false;
    let backing = pages.get(physical);
    if (!backing) {
      const start = snapshot(physical);
      backing = { index:pages.size, start, shadow:new Uint32Array(start.slice().buffer),
        words:new Uint32Array(memory.buffer,Number(physical),1024), seen:count, written:0 };
      pages.set(physical,backing);
    }
    if (access & 4) {
      if (backing.external) stable = false;
      backing.exec = true;
    }
    if (backing.seen !== count) {
      observe(backing,backing.words,count-1);
      backing.seen = count;
    }
    if ((access & 2) && backing.written !== count) {
      written.push(backing);
      backing.written = count;
    }
    let mapping = mappings.get(base);
    if (!mapping) {
      mapping = { physical, index:backing.index, rights:0 };
      mappings.set(base, mapping);
    }
    if (mapping.physical !== physical) stable = false;
    mapping.rights |= access;
    if (access & 3) {
      const bits = privateAccess(base,physical,access);
      mapping.cache = (mapping.cache ?? bits) & bits;
    }
    return translation;
  }
  // No process TLB or direct low-page table here. Every first touch must
  // pass through page(), even for stack accesses and crossed operands.
  const {session = {}} = config;
  // One worker can hit thousands of slice entries. Reuse the private Wasm
  // heap, but discard all code, translations and the previous observer.
  let cpu = session.cpu;
  session.page = page;
  if (cpu && session.space === space && session.mode === config.longMode &&
      cpu.frame[LOCK] === config.lock && cpu.frame[LOCK + 1] === config.lockMask) {
    cpu.invalidate();
    cpu.bindFrame(frame);
  } else {
    session.mode = config.longMode;
    session.space = space;
    session.cpu = cpu = new PagedCpu(module, {
      ...config, frame, tier:0,
      space:{ memory, page:(va,access) => session.page(va,access), epoch:() => space.epoch() },
    });
  }
  const state = cpu.frame;
  // The last two words point at the current host's synchronization arena.
  // The replay supplies its own arena and never persists host addresses.
  const frameBytes = () => new Uint8Array(state.buffer, state.byteOffset, LOCK * 8).slice();
  const before = frameBytes();
  const pcs = new BigUint64Array(Number(budget < BigInt(limit) ? budget : BigInt(limit)));
  const epoch = space.epoch();
  let retired = 0n;
  while (count < pcs.length) {
    pcs[count++] = state[PC];
    const n = cpu.run(1n);
    retired += n;
    for (const {shadow,words} of written) shadow.set(words);
    written.length = 0;
    if (n !== 1n || state[STOP] || !stable || pages.size >= 48 || mappings.size >= 96) break;
  }
  session.page = undefined;
  const stop = Number(state[STOP]);
  // Always return the charge. Even an unstable prefix has already run.
  if (!stable || count === 0 || space.epoch() !== epoch ||
      retired !== BigInt(count) && !(stop && retired === BigInt(count - 1))) {
    return {retired, stop};
  }
  const blocks = [];
  for (const [physical, backing] of pages) {
    const {start} = backing;
    const end = snapshot(physical);
    observe(backing,new Uint32Array(end.buffer),count);
    if (!stable) return {retired,stop};
    const changed = start.some((b, i) => b !== end[i]);
    blocks.push({before:encode(start), ...(changed && {after:encode(end)})});
  }
  const slice = {
    before:encode(before), after:encode(frameBytes()), stop, retired:Number(retired),
    pcs:encode(new Uint8Array(pcs.buffer, 0, count * 8)),
    pages:blocks, ...(inputs.length && {inputs}),
    mappings:Array.from(mappings, ([va, {index, rights, cache}]) => {
      const immutable = !!((rights & 4) && space.mappingEpoch?.() && space.codeCurrent?.(va,epoch));
      return [va.toString(16), index, rights, cache ?? 0, immutable];
    }),
  };
  return {retired, stop, slice};
}
