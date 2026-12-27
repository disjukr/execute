// SPDX-License-Identifier: MIT
import {ABI, PC, STOP, LOCK} from "../runtime/js/flat.mjs";
import {EXECUTE} from "../runtime/js/paged.mjs";
import {referenceModule} from "../reference/bridge/cpu.mjs";

const pageMask = ~4095n;
const eventStops = [11,12,13,14,15,16,20,28];
const controlKinds = ["plain","jump","branch","indirect","call","indirectCall","return",
  "system","copy","string","x87","load","store","vectorLoad","vectorStore","pointerLoad"];

function requireField(condition, label) {
  if (!condition) throw Error("Invalid CPU recording: " + label);
}

function bytes(value, size) {
  requireField(typeof value === "string" && value.length <= Math.ceil(size / 3) * 4, "byte length");
  const data = Buffer.from(value,"base64");
  requireField(data.toString("base64") === value && data.length <= size, "base64");
  return data;
}

function words(value, max) {
  const data = bytes(value,max * 8);
  requireField(data.length % 8 === 0, "word alignment");
  return BigUint64Array.from({length:data.length / 8}, (_,i) => data.readBigUInt64LE(i * 8));
}

function decodePart(value) {
  const before = words(value.before, LOCK), after = words(value.after, LOCK);
  const pcs = words(value.pcs, 65536);
  requireField(before.length === LOCK && after.length === LOCK && pcs.length &&
    before[PC] === pcs[0] && before[STOP] === 0n, "initial frame");
  requireField(Number.isInteger(value.stop) && value.stop >= 0 && value.stop <= 31 &&
    after[STOP] === BigInt(value.stop), "stop");
  requireField(value.retired === pcs.length ||
    (value.stop && value.retired === pcs.length - 1), "retirement");
  requireField(Array.isArray(value.pages) && value.pages.length <= 128 &&
    Array.isArray(value.mappings) && value.mappings.length <= 256, "page count");
  const pages = value.pages.map(page => {
    const initial = bytes(page.before,4096);
    const final = page.after === undefined ? initial : bytes(page.after,4096);
    requireField(initial.length === 4096 && final.length === 4096, "page size");
    return {initial, final};
  });
  const map = new Map(), used = new Set();
  for (const [va, index, rights, cache=0, immutable=false] of value.mappings) {
    requireField(typeof va === "string" && /^[0-9a-f]{1,16}$/.test(va), "page address");
    const base = BigInt("0x" + va);
    requireField((base & 4095n) === 0n && !map.has(base) &&
      Number.isInteger(index) && pages[index] && Number.isInteger(rights) &&
      rights >= 1 && rights <= 7, "mapping");
    requireField([0,1,2,3,7].includes(cache) && (cache !== 7 || base < 0x100000000n) &&
      (!cache || (cache & rights & 3)), "cached rights");
    requireField(typeof immutable === "boolean" && (!immutable || (rights & EXECUTE)), "code window");
    map.set(base,{index, rights, cache, immutable});
    used.add(index);
  }
  requireField(used.size === pages.length, "unmapped data");
  const changes = value.inputs ?? [];
  requireField(Array.isArray(changes) && changes.length <= 1024, "external events");
  const code = new Set();
  for (const {index,rights} of map.values()) if (rights & EXECUTE) code.add(index);
  for (const {index,cache} of map.values())
    requireField(!code.has(index) || !(cache & 2), "cached code write");
  const inputs = new Map();
  let last = 1, total = 0;
  for (const [at,index,offset,prior,updated] of changes) {
    requireField(Number.isInteger(at) && at >= last && at <= pcs.length &&
      Number.isInteger(index) && pages[index] && !code.has(index) &&
      Number.isInteger(offset) && offset >= 0 && offset < 4096, "external write");
    const old = bytes(prior,4096-offset), data = bytes(updated,4096-offset);
    total += data.length;
    requireField(data.length && old.length === data.length && total <= 65536, "external range");
    if (!inputs.has(at)) inputs.set(at,[]);
    inputs.get(at).push({index,offset,old,data});
    last = at;
  }
  return {before, after, pcs, pages, map, inputs, retired:value.retired, stop:value.stop};
}

export function decodeRecording(value) {
  requireField(value.version === 1 && value.abi === ABI && typeof value.wide === "boolean", "version or mode");
  if (value.retiredBefore !== undefined)
    requireField(typeof value.retiredBefore === "string" && /^(0|[1-9]\d*)$/.test(value.retiredBefore), "stage position");
  requireField(Array.isArray(value.parts) && value.parts.length >= 1 && value.parts.length <= 2, "part count");
  const parts = value.parts.map(decodePart);
  if (parts.length > 1) requireField(eventStops.includes(parts[0].stop), "missing host transition");
  return {wide:value.wide, parts};
}

// The second window records the real response. This includes service
// effects visible to the next CPU slice, even though no Windows code runs
// on the replay host. Each part is checked before applying the response.
export function boundary(parts) {
  if (parts.length === 1) return;
  const [from,to] = parts;
  const fields = [];
  for (let i = 0; i < LOCK; ++i) if (from.after[i] !== to.before[i]) fields.push(i);
  let newMappings = 0, changedPages = 0;
  for (const [base, {index}] of to.map) {
    const mapping = from.map.get(base);
    if (!mapping) ++newMappings;
    else if (!from.pages[mapping.index].final.equals(to.pages[index].initial)) ++changedPages;
  }
  return {reason:from.stop, fields, newMappings, changedPages};
}

export function fetchWindow(part, base) {
  function page(at) {
    const mapping = part.map.get(at);
    if (mapping?.rights & EXECUTE) return part.pages[mapping.index].initial;
  }
  const first = page(base), tail = page(base + 4096n);
  if (first && tail) return Buffer.concat([first,tail.subarray(0,14)]);
  return first;
}

// The PC log comes from live execution, not the compiler under test.
// Decode each distinct PC once. Preserve the order and direction of all
// transfers, including conditional fallthrough and indirect calls.
export function describePart(part, wide, restarts) {
  const decoder = new WebAssembly.Instance(referenceModule()).exports;
  const known = new Map(), roots = new Map(), events = [];
  const counts = {};
  let current;
  function describe(pc) {
    if (known.has(pc)) return known.get(pc);
    const base = pc & pageMask;
    if (base !== current) {
      const data = fetchWindow(part,base);
      if (!data) return 0;
      decoder.beginCode(data.length);
      let i = 0;
      for (; i + 16 <= data.length; i += 16)
        decoder.putWords(i, data.readUInt32LE(i), data.readUInt32LE(i+4),
          data.readUInt32LE(i+8), data.readUInt32LE(i+12));
      for (; i < data.length; ++i) decoder.putCode(i,data[i]);
      decoder.seal(base,Number(wide));
      current = base;
    }
    const info = decoder.instructionInfo(Number(pc-base));
    known.set(pc,info);
    return info;
  }
  let start = true;
  let previous = 0;
  for (let i = 0; i < part.pcs.length; ++i) {
    const pc = part.pcs[i], base = pc & pageMask;
    const next = part.pcs[i+1] ?? part.after[PC];
    const info = describe(pc), length = info & 15, kind = (info >>> 4) & 15;
    if (!length) {
      requireField(i >= part.retired && part.stop !== 0, "undecodable retired PC");
      break;
    }
    // Polls on mutable code can cut anywhere in a straight-line
    // block. A guard retry can also change the phase of the next poll.
    // Prepare those restart PCs without splitting immutable loops.
    if (start || part.inputs.has(i) || restarts?.has(i) || !part.map.get(base).immutable) {
      if (!roots.has(base)) roots.set(base,new Set());
      roots.get(base).add(pc);
    }
    const type = controlKinds[kind];
    counts[type] = (counts[type] ?? 0) + 1;
    const prior = (previous >>> 4) & 15;
    if ((previous >>> 8) === (info >>> 8) && (
          kind === 12 && (prior === 11 || prior === 15) || kind === 14 && prior === 13))
      counts.copyPairs = (counts.copyPairs ?? 0) + 1;
    previous = info;
    const transfer = kind >= 1 && kind <= 7;
    const sequential = BigInt.asUintN(wide ? 64 : 32,pc + BigInt(length)) === next;
    if (transfer || !sequential) events.push([i,type,pc.toString(16),next.toString(16)]);
    start = transfer || !sequential || (next & pageMask) !== base;
  }
  const changedBytes = part.pages.reduce((total,{initial,final}) => total +
    (initial === final ? 0 : initial.reduce((n,b,i) => n + Number(b !== final[i]),0)),0);
  return {roots, events, counts, distinct:known.size, changedBytes};
}
