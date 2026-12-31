// SPDX-License-Identifier: MIT
import { adaptivePulmuCall, inlinePulmuCall, pulmuInlineHeat, pulmuCallChoice, pulmuCallPolicies, pulmuFunctionBits, pulmuPassRequest, pulmuPassResult, validPulmuCallResult } from "../../tier3/specialize/function-options.mjs";
import { Compiler, VERSIONED_LOCKS } from "./compiler.mjs";
import { baselineProfile, bindEngine, keepPage } from "./engine.mjs";
import { pulmuGraphResult } from "../../tier2/graph.mjs";
import { BaselineDemand } from "../../tier1/baseline/demand.mjs";
import { PassDemand } from "../../tier3/promotion/budget.mjs";
import { passSite, priorPass, passReceipt, recordPass } from "../../tier3/promotion/feedback.mjs";
import { observedCaller, observedIndirectCaller, sharedCallPrefix, sharedCallIndex, expandTransfers, extendBoundaries, internalCall, orderTransfers, TransferDemand } from "../../tier3/trace/demand.mjs";
import { PathCandidates, pathShape, pathSource, pricePath, replacePath } from "../../tier3/promotion/candidates.mjs";
import { FRAME_BYTES, PC, CODE_SELECTORS, DATA_BASES, STOP, FAULT, LOCK, LOCK_MASK } from "./flat.mjs";

export const READ = 1, WRITE = 2, EXECUTE = 4, EXECUTE_FAULT = 10;
const MASK = ~4095n;
const BUDGET_LIMIT = 1n << 64n;
const NEXT = 1n, TRUNCATED = 2n, CODE_CHANGED = 9n, PROMOTE = 22n;
export const DEOPT = 24n;
const GUARD = 25n, SPLIT = 26n, X87_GUARD = 27n;

// Build-time verification and live execution must agree on which exits
// leave an uncommitted suffix at PC, even when FAULT names its owner.
export function isPageRetry(stop) {
  return stop === DEOPT || stop === GUARD || stop === SPLIT || stop === X87_GUARD;
}

// On GUARD only, a specialization may report FACT + an entry budget bound.
const FACT = 0x10000n;
const unsigned = n => BigInt.asUintN(64, n);

// Only diagnostic cycles carry a per-arm descriptor. Keep the
// live counters on their body, including across label replacement.
function completionCounters(module,exports) {
  const counts={total:exports.q};
  if (!exports.r || !exports.s) return counts;
  const parts=WebAssembly.Module.customSections(module,"pulmu:arms");
  if (parts.length!==1 || !parts[0].byteLength || parts[0].byteLength>40 || parts[0].byteLength%2)
    return counts;
  const lengths=new DataView(parts[0]);
  const arms=Array.from({length:lengths.byteLength/2},(_,i)=>
    [lengths.getUint16(i*2,true),exports[String.fromCharCode(65+i)]]);
  if (arms.every(([steps,counter])=>steps && counter instanceof WebAssembly.Global)) {
    const reasons=["control","split","mapping","overlap","conversion","magnitude",
      "path","budget","generation","epoch"].map((name,i)=>[name,exports[i]]);
    counts.paths={started:exports.r,ready:exports.s,arms};
    if (reasons.every(([,g])=>g instanceof WebAssembly.Global)) counts.paths.reasons=reasons;
  }
  return counts;
}

// A body can have many entry points. Attribute its cost once and
// use the first entry that actually retired an instruction. Latencies
// on different workers overlap, so these are samples, not wall time.
function recordBaselineUse(usage, body) {
  const job = body.job;
  if (!job) return;
  const bins = usage.baselines ??= {};
  const row = bins[job.group] ??= {functions:0, executed:0, bytes:0, unusedBytes:0, compileMs:0,
    unusedCompileMs:0, firstMs:0, waitMs:0, withinFrame:0, cached:0};
  ++row.functions;
  row.bytes += body.bytes;
  row.compileMs += job.compileMs;
  if (job.cached) ++row.cached;
  if (job.first === undefined) {
    row.unusedBytes += body.bytes;
    row.unusedCompileMs += job.compileMs;
  } else {
    ++row.executed;
    const elapsed = Math.max(0, job.first - job.queued);
    row.firstMs += elapsed;
    row.waitMs += Math.max(0, job.first - job.installed);
    if (elapsed <= 1000 / 60) ++row.withinFrame;
  }
}

// Read full Tier 1 counts at a promotion boundary. Page advice uses
// offsets. A private region uses the original order of the request,
// even if a later promotion chooses a different anchor.
function forEachTransfer({module, read}, version, accept) {
  const sections = WebAssembly.Module.customSections(module, "pulmu:advice");
  if (sections.length !== 1) return;
  const data = new DataView(sections[0]);
  if (data.byteLength < 5 || data.byteLength > 513 || data.byteLength % 4 !== 1 || data.getUint8(0) !== version) return;
  for (let i = 1; i < data.byteLength; i += 4) {
    const word = data.getUint32(i, true), size = word >>> 12 & 255;
    if (!size) continue;
    const index = (i-1)/4, raw = unsigned(read(index));
    const visits = Number(raw & 0xffffffffn), high = Number(raw >> 32n);
    if (i+4 < data.byteLength && data.getUint32(i+4,true) === 0) {
      // The residual vote margin is a lower bound even with several
      // different callers. Keep a strong candidate, never a tie.
      const target = visits >= 4 && high <= visits && high*4 >= visits*3
        ? unsigned(read(index+1)) : undefined;
      accept(word, size, visits, 0, index, target, true);
      i += 4;
    } else if (!high || (high >= visits && high <= 2 * visits)) {
      accept(word, size, visits, high, index);
    }
  }
}

// A trace can seed a later application build. Reuse the optimizing
// compiler's completed-block counters, once per body and source page.
// A private region needs its original entry order. With no such order,
// forEachTransfer rejects a version 2 table instead of guessing PCs.
function attachBlockCounts(rows, readers, returns, hints) {
  if (!readers.size) return;
  const counts = new Map();
  for (const row of rows) {
    const {bodyId, pc} = row;
    if (row.tier !== 1 || !row.retired || bodyId === undefined) continue;
    const base = pc & MASK;
    const reader = readers.get(bodyId);
    if (reader) {
      readers.delete(bodyId);
      const pages = new Map(), {observer, order} = reader;
      forEachTransfer(observer, order ? 2 : 1, (word, size, visits, branch, _index, target) => {
        const key = word & 4095, at = order ? order[key] : base + BigInt(key);
        if (at === undefined || !visits) return;
        if (target !== undefined) returns?.set(at, target);
        const page = at & MASK;
        let blocks = pages.get(page);
        if (!blocks) pages.set(page, blocks = []);
        const block = [Number(at - page), size, visits, branch ? branch - visits : -1];
        if (hints) block.push(word >>> 20);
        blocks.push(block);
      });
      if (pages.size) counts.set(bodyId, {pages,first:row});
    }
    const pages = counts.get(bodyId)?.pages;
    if (pages?.has(base)) {
      row.blockCounts = pages.get(base);
      pages.delete(base);
    }
  }
  if (!hints) return;
  // A region can execute blocks on a page with no retired public
  // binding of this body. Preserve them once for the promotion trace.
  // Keep the page-relative counters used for offline profiles intact.
  for (const {pages,first} of counts.values()) {
    for (const [page,blocks] of pages) {
      for (const [offset,...rest] of blocks)
        (first.unlinkedBlocks ??= []).push([String(page+BigInt(offset)),...rest]);
    }
  }
}

// Private RET evidence refers only to selected labels. Normalize the
// pair to the job origin before sending anything to another worker.
export function returnLinks(selected) {
  const roots = new Set(selected.map(row => row.pc)), links = [];
  for (const {pc,target} of selected) if (roots.has(target)) links.push(pc,target);
  return links;
}

// The upper counter is zero for plain transfers, visits + taken
// for a conditional. Private paths can scale relative visit weights
// and branch samples together, retaining the original direction ratio.
// Shared page observations and AOT retain the ordinary absolute count.
export function packTransfer(pc, size, visits, branch, scale = 1) {
  if (!visits) return 0n;
  const count = Math.min(16383, Math.max(1, Math.round(visits / scale)));
  const samples = branch ? count : 0;
  const taken = samples ? Math.round((branch-visits)*samples/visits) : 0;
  return BigInt(pc+count*4096+size*2**26) | BigInt(taken)<<35n | BigInt(samples)<<49n;
}

// A path subscription cannot nominate a loop that never transfers
// between entries. Use the same live Tier 1 counter, rechecking the
// precise public label at both nomination and installation.
function singleLoop(observer, offset, sampled) {
  let row;
  forEachTransfer(observer, 1, (word,size,visits,branch) => {
    if ((word&4095)!==offset || size<4 || size>192 || (word&0x30000000)!==0x30000000 ||
        ((word>>>20)&15)<3 || (sampled && (!visits || branch<=visits))) return;
    if (!sampled) { row=true; return; }
    row={size,visits,taken:branch-visits,
      weights:BigUint64Array.of(packTransfer(0,size,visits,branch)),
      advice:Uint32Array.of(word&~4095)};
  });
  return row;
}

// Use observations from the current page owner only. A taken return
// target cannot establish a CFG edge or a memory/precision assumption.
function inlineHeatFor(target,entry) {
  if(entry.tier!==1 || !entry.observer)return;
  const origin=target&MASK,votes=new Map();
  const regional=!!entry.edges;
  forEachTransfer(entry.observer,regional?2:1,(word,size,visits)=>{
    const key=word&4095;
    const pc=regional?entry.blocks[key]:origin+BigInt(key);
    if(pc===undefined || (pc&MASK)!==origin || !visits)return;
    const offset=Number(pc-origin);
    if((votes.get(offset)?.visits??0)<visits)votes.set(offset,{size,visits});
  });
  return pulmuInlineHeat(votes,Number(target-origin));
}

function observedTransfers(observer, order, version=order ? 2 : 1) {
  const rows = [], advice = order && [];
  forEachTransfer(observer, version, (word, size, visits, branch) => {
    const key = word & 4095, pc = order ? order[key] : key;
    if (pc === undefined || pc < 0 || (!visits && !order)) return;
    if (order) advice.push((word & ~4095) | pc);
    rows.push(packTransfer(pc, size, visits, branch));
  });
  if (!rows.length) return;
  const weights = BigUint64Array.from(rows);
  return order ? {advice:Uint32Array.from(advice), weights} : weights;
}

// A later join can combine independently promoted modules. Recover
// only the counters belonging to each still installed baseline. A page
// offset is meaningful within that reader, never across instances.
function joinedTransfers(roots, regions, readers) {
  const byReader = new Map();
  for (let i = 0; i < roots.length; ++i) {
    const pc = roots[i];
    const run = regions.get(pc & MASK).entries.get(pc)?.baselines?.get(pc);
    const observer = run && readers.get(run);
    if (!observer) continue;
    let order = byReader.get(observer);
    if (!order) byReader.set(observer, order = Object.create(null));
    order[Number(pc & 4095n)] = i;
  }
  const advice = [], weights = [];
  for (const [observer, order] of byReader) {
    const row = observedTransfers(observer, order, 1);
    if (!row) continue;
    advice.push(...row.advice);
    weights.push(...row.weights);
  }
  if (advice.length) return {advice:Uint32Array.from(advice), weights:BigUint64Array.from(weights)};
}

// The optional layout records common frame I/O, Wasm locals and the signed
// offsets of indexed entry labels in their final emitted order.
function entryLayout(module) {
  const sections = WebAssembly.Module.customSections(module, "pulmu:layout");
  if (sections.length !== 1) return;
  const data = new DataView(sections[0]);
  if (data.byteLength < 4 || data.byteLength % 4) return;
  const labels = data.byteLength > 4 ? new Map() : undefined;
  for (let i = 4; i < data.byteLength; i += 4) {
    const offset = data.getInt32(i, true);
    if (labels.has(offset)) return;
    labels.set(offset, labels.size + 1);
  }
  return { labels, frameInputs: data.getUint8(0), frameOutputs: data.getUint8(1), wasmLocals: data.getUint16(2,true) };
}

// PE32 origins can rotate the sorted PC order on relocation. Convert
// the guest delta to the same signed 32-bit key as the layout. Never
// truncate an AMD64 displacement.
function entryLabel(layout, pc, origin, longMode) {
  if (!layout?.labels) return 0;
  const delta = Number(pc - origin);
  return layout.labels.get(longMode ? delta : delta | 0) ?? 0;
}

function baselineBinding(entry, base) {
  return entry.origin !== undefined && entry.origin !== base
    ? {run:entry.run, origin:entry.origin, arg:0n} : entry.run;
}

function coversRegion(entries, starts) {
  return starts?.length === entries.length && entries.every(at => starts.includes(at));
}

// Standalone page service. An embedder with its own page tables may
// supply the same page, epoch and memory interface instead.
export class PageSpace {
  #vm;
  #mapped = new Map();
  #reserved = new Set();
  constructor(module, memory) {
    this.memory = memory;
    this.#vm = new WebAssembly.Instance(module).exports;
    this.page = this.#vm.page;
    this.codeVersion = this.#vm.epoch;
    // The normal page service has one epoch source. Keep a custom
    // provider (including an override in a subclass) authoritative.
    if (this.epoch === PageSpace.prototype.epoch) this.epoch = this.codeVersion;
  }

  reserve(offset, length) {
    for (let page = offset & MASK; page < offset + length; page += 4096n) {
      for (const mapped of this.#mapped.values())
        if (page === mapped) throw new RangeError("CPU storage is guest-visible");
      this.#reserved.add(page);
    }
  }

  map(va, host, rights) {
    if (va < 0n || va !== unsigned(va) || host < 0n || host + 4096n > BigInt(this.memory.buffer.byteLength) ||
        (rights && this.#reserved.has(host)) || !Number.isInteger(rights) || rights < 0 || rights > 7 ||
        !this.#vm.map(va, host, rights)) throw new RangeError("Invalid guest mapping");
    if (rights) this.#mapped.set(va, host);
    else this.#mapped.delete(va);
  }

  unmap(va) { this.map(va, 0n, 0); }
  epoch() { return this.#vm.epoch(); }

  // Host writes bypass the CPU, so get a writable mapping before changing
  // the backing storage. This also invalidates code through aliases.
  write(va, data) {
    const pieces = [];
    for (let i = 0; i < data.length;) {
      const a = va + BigInt(i), p = this.page(a, WRITE);
      if (a !== unsigned(a) || p === -1n) throw new RangeError("Unwritable page");
      const off = Number(a & 4095n), len = Math.min(4096 - off, data.length - i);
      pieces.push([Number(p & MASK) + off, data.subarray(i, i + len)]);
      i += len;
    }
    const bytes = new Uint8Array(this.memory.buffer);
    for (const [offset, chunk] of pieces) bytes.set(chunk, offset);
  }
}

function denseArtifact(artifact) {
  return artifact.tier === 4 && artifact.starts.length >= 16;
}

// Dense DLL pages usually have a single module for hundreds of
// independent entries. Keep a 512-byte bitmap instead of retaining a
// BigInt key and a Map bucket for every one. More modules and private
// replacements may overlap that page without acquiring any other PC.
class PageEntries {
  #base;
  #sparse;
  #bits;
  #dense;
  #count = 0;
  constructor(base) { this.#base = base; }

  get size() { return (this.#sparse?.size ?? 0) + this.#count; }

  get(pc) {
    if (this.#bits) {
      const i = Number(pc & 4095n);
      if (this.#bits[i >>> 5] & (1 << (i & 31))) return this.#dense;
    }
    return this.#sparse?.get(pc);
  }

  has(pc) { return this.get(pc) !== undefined; }

  delete(pc) {
    if (this.#bits) {
      const i = Number(pc & 4095n), bit = 1 << (i & 31);
      if (this.#bits[i >>> 5] & bit) {
        this.#bits[i >>> 5] &= ~bit;
        if (!--this.#count) this.#bits = this.#dense = undefined;
        return;
      }
    }
    this.#sparse?.delete(pc);
  }

  set(pc, value, dense) {
    if (dense && (!this.#bits || this.#dense === value)) {
      const i = Number(pc & 4095n), bit = 1 << (i & 31);
      this.#bits ??= new Uint32Array(128);
      this.#dense = value;
      if (!(this.#bits[i >>> 5] & bit)) {
        this.#sparse?.delete(pc);
        this.#bits[i >>> 5] |= bit;
        ++this.#count;
      }
    } else {
      if (this.#bits) this.delete(pc);
      (this.#sparse ??= new Map()).set(pc, value);
    }
  }

  *keys() {
    if (this.#sparse) yield* this.#sparse.keys();
    if (!this.#bits) return;
    for (let i = 0; i < this.#bits.length; ++i) {
      for (let word = this.#bits[i]; word; word &= word-1) {
        const bit = 31-Math.clz32(word & -word);
        yield this.#base + BigInt(32*i + bit);
      }
    }
  }
}

// Mark the installation that proposed work, not whichever translation
// happens to be active when the worker replies.
function promotionEvent(sample, key) {
  if (!sample) return;
  const counts = sample.promotion ??= {};
  counts[key] = (counts[key] ?? 0) + 1;
}

// Each region starts with one executable page plus the prefix needed for
// a final instruction of up to 15 bytes. Loading never makes the tail an
// independent entry. No extra execute permission is needed for a RET at
// the end of the first page.
export class PagedCpu {
  #module;
  #translator;
  #regions = new Map();
  #pending = new Map();
  #samples;
  #promotionRows;
  #bodies;
  #active;
  #decoded = false;
  #options;
  #env;
  #space;
  #mappingEpoch;
  #mapping = 0n;
  #frame;
  #lock;
  #lockMask;
  #word;
  #maximum;
  #longMode;
  #engine;
  #warmup;
  #compiled = 0;
  #warmGroups;
  #templates = new Map();
  #linked;
  #runSlice;
  #baseline;
  #offload;
  #demand;
  #sweep;
  #cost;
  #misses = 0n;
  #shortBudget = 0n;
  #repairs = 0n;
  #retries;
  #timed = false;
  #loopBodies = false;
  #autoPasses = false;
  #measured = false;
  #graphWork;
  #graphsPending = 0;
  #graphStats;
  #trials = 0;
  #reverted = 0;
  #prefixRestored = 0;
  #passStats;
  #joinedReaders;
  #joinsRequested = 0;
  #joinsInstalled = 0;
  #joinCompileMs = 0;
  #pathDemand;
  #passDemand;
  #candidates;
  #paths;
  #redundant = 0;
  #linkFailures = 0;
  #unusable;
  constructor(module, { space, frame = 0n, maximum, lock = null, lockMask = 0n, versionedLocks = false, longMode = true, ...options }) {
    const { memory, epochAddress = 0n } = space;
    const end = frame + BigInt(FRAME_BYTES), limit = BigInt(memory.buffer.byteLength);
    const word = this.#word = versionedLocks ? 8n : 4n;
    if (epochAddress < 0n || epochAddress % 8n || epochAddress + 8n > limit ||
        (epochAddress && epochAddress < end && frame < epochAddress + 8n) ||
        frame < 0n || frame % 8n || end > limit ||
        lockMask < 0n || lockMask % 64n || (lock === null && (lockMask || versionedLocks)) ||
        (lock !== null && (lock < 0n || lock % word || lock + lockMask + word > limit ||
          (lock < end && frame < lock + lockMask + word) ||
          (epochAddress && epochAddress < lock + lockMask + word && lock < epochAddress + 8n))))
      throw new RangeError("Invalid paged CPU storage");
    if (epochAddress) space.reserve?.(epochAddress, 8n);
    space.reserve?.(frame, BigInt(FRAME_BYTES));
    if (lock !== null) space.reserve?.(lock, lockMask + word);
    this.#module = module;
    this.#space = space;
    this.#env = { memory, page: space.page, version: space.codeVersion, epochAddress,
      codeCurrent: space.codeCurrent, mappingEpoch: space.mappingEpoch, tagOffset: space.tagOffset,
      lowPages: longMode ? 0n : space.lowPages?.() ?? 0n };
    const shared = versionedLocks ? VERSIONED_LOCKS : lock !== null;
    this.#options = { ...options, shared, paged: true, relocate: true };
    // Hold admission and restoration fixed when measuring forced
    // call/return conventions against the worker-selected signature.
    this.#options.priceCalls = adaptivePulmuCall(options.directCalls) || options.priceCalls === true;
    // Tier 0 never installs code, including offers from other CPUs.
    if (options.tier === 0) this.#options.pages = undefined;
    this.#maximum = maximum;
    this.#frame = frame;
    this.#lock = lock;
    this.#lockMask = lockMask;
    this.#longMode = longMode;
    this.frame = new BigUint64Array(memory.buffer, Number(frame), FRAME_BYTES / 8);
    this.frame[LOCK] = lock ?? 0n;
    this.frame[LOCK_MASK] = lockMask;
    this.#warmup = options.tier === 0 ? 0 :
      typeof options.warmup === "function" ? options.warmup(0) : options.warmup ?? 0;
    this.#linked = !!space.codeVersion && options.linked !== false;
    this.#warmGroups = this.#linked && (options.tier === 0 ||
      (this.#warmup > 0 && (options.tier ?? 1) <= 3 && options.follow === "observed"));
    if (options.trace) {
      this.#samples = [];
      const retry = () => ({exits:0, retired:0, retryMs:0});
      const repair = () => ({...retry(), eligible:0, recompiled:0, compileMs:0});
      const guard = {...repair(), restored:0, facts:0, redirected:0, available:0, short:0, attempts:0, tier1Retired:0, stalled:0, again:0};
      this.#retries = {budget:retry(), guard, split:repair(), x87:repair()};
    }
    if (this.#warmup > 0 && (options.tier ?? 1) === 1) this.#baseline = options.baseline;
    this.#offload = this.#baseline?.offload && this.#warmGroups && options.deopt;
    const charge = this.#warmGroups && this.#options.pages?.sharedHeat && typeof options.warmup === "function";
    if (this.#offload && options.adaptiveBaseline && charge)
      this.#demand = new BaselineDemand(options.baselineStats, options.demandClock);
    this.#measured = !!(options.trace && options.sampleClock);
    const paths = !!(this.#offload && options.pages?.hotPaths);
    this.#autoPasses = !!(paths && options.pages.autoPasses && epochAddress &&
      shared===VERSIONED_LOCKS && !options.soleThread);
    if (options.tier2 && this.#offload && epochAddress && shared===VERSIONED_LOCKS && !options.soleThread) {
      const work = options.regionAfter ?? 131072;
      if (!Number.isSafeInteger(work) || work < 1) throw RangeError("Invalid Tier 2 work threshold");
      this.#graphWork = BigInt(work);
      this.#graphStats = {cfgNominated:0,cfgDeferred:0,cfgProtected:0,cfgTooWide:0,
        cfgRequested:0,cfgResponses:0,cfgInvalid:0,cfgStale:0,cfgInstalled:0,cfgUpgraded:0,
        cfgRestored:0,cfgBlocks:0,cfgSteps:0,cfgBytes:0,cfgWorkerMs:0,cfgQueueMs:0,cfgInstallMs:0};
    }
    if ((this.#autoPasses || this.#graphWork) && this.#measured) this.#promotionRows = new Map();
    this.#loopBodies = !!((this.#autoPasses || options.loopBodies) && paths && this.#warmGroups && this.#longMode &&
      shared===VERSIONED_LOCKS && !options.soleThread);
    this.#timed = !!(this.#linked && (paths || options.pages?.promotions) && options.promotionClock !== false);
    this.#engine = bindEngine(options.execution ?? Compiler.execution(module), this.#env, {
      frame, shared, soleThread: options.soleThread, trace: options.trace, linked: this.#linked,
      heat: charge ? this.#charge.bind(this) : undefined,
      clock: this.#timed ? options.promotionClock ?? (() => performance.now()) : undefined,
      sample: this.#measured ? options.sampleClock : undefined,
      paths, pricePaths: this.#autoPasses, price: this.#timed && options.promoteAfter === undefined,
    });
    if (this.#graphWork) this.#engine.useRegions(this.#graphWork);
    if (this.#linked && !options.trace) this.#runSlice = this.#engine.runSlice;
    if (space.decodeControl) this.#engine.useDecodeCache(space.decodeControl);
    if (this.#linked && shared === VERSIONED_LOCKS && space.tagOffset && !options.soleThread)
      space.bindCpuLease?.(this.#engine.useMappingLease, this.#engine.releaseMappingLease);
  }

  // A CPU running Tier 0, cached code and asynchronous page jobs needs
  // no private compiler until it discovers or repairs a local region.
  get #compiler() {
    return this.#translator ??= new Compiler(this.#module, {
      readProfile: this.#engine.readProfile, tagOffset: this.#env.tagOffset,
      epochAddress: this.#env.version ? this.#env.epochAddress : 0n,
    });
  }

  // The Windows scheduler leases CPU frames independently of worker
  // identity. Retain translations for this address space and mode, while
  // keeping all architectural state and faults in the current frame.
  bindFrame(frame) {
    if (frame === this.#frame) return;
    const end = frame + BigInt(FRAME_BYTES), memory = this.#env.memory;
    const epoch = this.#env.epochAddress;
    if (frame < 0n || frame % 8n || end > BigInt(memory.buffer.byteLength) ||
        (epoch && epoch < end && frame < epoch + 8n) ||
        (this.#lock !== null && this.#lock < end && frame < this.#lock + this.#lockMask + this.#word))
      throw new RangeError("Invalid paged CPU frame");
    this.#space.reserve?.(frame, BigInt(FRAME_BYTES));
    this.frame = new BigUint64Array(memory.buffer, Number(frame), FRAME_BYTES / 8);
    this.#frame = frame;
    this.frame[LOCK] = this.#lock ?? 0n;
    this.frame[LOCK_MASK] = this.#lockMask;
    this.#engine.bindFrame(frame);
  }

  // Count a function once even when a template, a merged module or
  // an old baseline restored after a guard failure has several roots.
  // Trace rows retain only this small token, never the function itself.
  #note(pc, tier, cache, run, size, layout) {
    if (!this.#samples) return;
    let body;
    if (cache !== "host") {
      this.#bodies ??= new WeakMap();
      body = this.#bodies.get(run);
      if (!body) {
        body = { id:this.#samples.length, links:0, bytes:Number.isSafeInteger(size) && size > 0 ? size : 0 };
        if (layout) {
          const {frameInputs, frameOutputs, wasmLocals} = layout;
          body.layout = {frameInputs, frameOutputs, wasmLocals};
        }
        this.#bodies.set(run, body);
      }
    }
    // Save only the routing key at install time. A later snapshot can
    // describe a replacement mapping or an already evicted translation.
    const pageKey = body && this.#regions.get(pc & MASK)?.channel?.key;
    const sample = {pc, tier, cache, body, linkIndex:body && body.links++, pageKey};
    if (this.#promotionRows) {
      const previous = this.#promotionRows.get(pc);
      if (tier === 1) {
        if (cache === "joined") promotionEvent(previous, "merged");
        this.#promotionRows.set(pc, sample);
      } else {
        if (tier === 3) promotionEvent(previous, "promoted");
        this.#promotionRows.delete(pc);
      }
    }
    this.#samples.push(sample);
    return sample;
  }

  profile(usage, returns) {
    const result = [];
    const all = usage && new Set(), used = usage && new Set();
    let entries=0, entered=0;
    for (let i = 0; i < (this.#samples?.length ?? 0); ++i) {
      const calls = unsigned(this.#engine.jitMetric(i, 0));
      const sample = this.#samples[i];
      if (usage && sample.body) {
        all.add(sample.body);
        ++entries;
        if (calls) {
          used.add(sample.body);
          ++entered;
        }
      }
      // A usage snapshot also accounts for private entries replaced
      // or evicted before a single instruction was dispatched to them.
      if (!calls && !(usage && (sample.pathTiming || sample.graphTiming || sample.callGroup))) continue;
      const count = this.#measured && Number(unsigned(this.#engine.jitMetric(i, 5)));
      const {body,crossings,...row}=sample;
      if (this.#promotionRows && sample.tier === 1 && this.#engine.pairMetric) {
        const edges = Number(this.#engine.pairMetric(i, 1));
        if (edges || count || sample.promotion) row.promotion = {
          eligible:Number(this.#engine.pairMetric(i, 0)), edges,
          self:Number(this.#engine.pairMetric(i, 2)), run:Number(this.#engine.pairMetric(i, 3)),
          pairs:Number(this.#engine.pairMetric(i, 4)), ...sample.promotion,
        };
      }
      if(crossings)row.callGroup={...sample.callGroup,
        direct:Number(crossings[0].value),resumed:Number(crossings[1].value)};
      const retired = unsigned(this.#engine.jitMetric(i, 1));
      if (body?.job && retired) {
        const ms = Number(unsigned(this.#engine.jitMetric(i, 8))) / 1e6;
        body.job.first = Math.min(body.job.first ?? ms, ms);
      }
      if (body?.completions) {
        const {total,paths}=body.completions;
        row.functionCommits = Number(total.value);
        if (paths) row.functionPaths = {
          started:Number(paths.started.value), ready:Number(paths.ready.value),
          arms:paths.arms.map(([steps,counter])=>[steps,Number(counter.value)]),
          ...(paths.reasons && {reasons:Object.fromEntries(
            paths.reasons.map(([name,counter])=>[name,Number(counter.value)]))}),
        };
      }
      if (row.graphTiming && retired)
        row.graphTiming = {...row.graphTiming, firstMs:Number(unsigned(this.#engine.jitMetric(i, 8))) / 1e6};
      if (row.pathTiming && retired)
        row.pathTiming = {...row.pathTiming, firstMs:Number(unsigned(this.#engine.jitMetric(i, 8))) / 1e6};
      result.push({ ...row, instance: i, calls, retired,
        ...(body && {bodyId:body.id,bodyBytes:body.bytes,links:body.links,...body.layout}),
        ...(count && { timing: {samples:count, ns:Number(unsigned(this.#engine.jitMetric(i, 6))),
          retired:Number(unsigned(this.#engine.jitMetric(i, 7)))} }),
        longest: unsigned(this.#engine.jitMetric(i, 2)), misses: unsigned(this.#engine.jitMetric(i, 3)),
        shortBudget: unsigned(this.#engine.jitMetric(i, 4)) });
    }
    if (usage && this.#samples) {
      const inputs=new Set(), active=new Set(), backups=new Set(), readers=new Map();
      for (const region of this.#regions.values()) {
        inputs.add(region.code);
        for (const code of region.dependencies?.values() ?? []) inputs.add(code);
        for (const pc of region.entries.keys()) {
          const entry=region.entries.get(pc);
          const current=this.#bodies?.get(entry.run);
          if (current && !active.has(current)) {
            active.add(current);
            if (entry.observer) readers.set(current.id, {observer:entry.observer, order:entry.edges && entry.blocks});
          }
          const before=entry.baselines?.get(pc);
          const fallback=before && this.#bodies?.get(before.run ?? before);
          if (fallback && !backups.has(fallback)) {
            backups.add(fallback);
            const observer=this.#joinedReaders?.get(before);
            if (observer && !readers.has(fallback.id)) readers.set(fallback.id, {observer});
          }
        }
      }
      attachBlockCounts(result, readers, returns, !!this.#promotionRows);
      for (const body of active) backups.delete(body);
      for (const body of all) recordBaselineUse(usage, body);
      const sum=(set,key)=>{
        let n=0;
        for (const item of set) n+=item[key];
        return n;
      };
      // Snapshot payload and Wasm binary bytes are measured separately.
      // These are not the browser's native code size or JS heap size.
      const sizes={entries, entered, functions:all.size, called:used.size,
        wasmBytes:sum(all,"bytes"), calledBytes:sum(used,"bytes"),
        unknownSizes:Array.from(all).filter(b=>!b.bytes).length,
        liveFunctions:active.size, liveBytes:sum(active,"bytes"),
        fallbackFunctions:backups.size, fallbackBytes:sum(backups,"bytes"),
        snapshots:inputs.size, snapshotBytes:sum(inputs,"length"),
        // Capacity of the CPU's private linear memory, including space
        // the allocator can reuse after a snapshot has been released.
        engineBytes:this.#engine.state.buffer.byteLength,
        decoded:this.#engine.resident(1), prepared:this.#engine.resident(4)};
      for (const [key,n] of Object.entries(sizes)) usage[key]=(usage[key]??0)+n;
    }
    return result;
  }

  counters() {
    const read = i => unsigned(this.#engine.jitCounter(i));
    const calls = read(0), baseline = read(1), tier2Retired = read(2), tier3Retired = read(3), tier4Retired = read(4);
    return { calls, retired: baseline + tier2Retired + tier3Retired + tier4Retired, tier2Retired, tier3Retired, tier4Retired,
      misses: this.#misses, shortBudget: this.#shortBudget, repairs: this.#repairs };
  }

  // Summable across CPUs with different sample counts. These are
  // observed intervals, including the cost of a clock read.
  timings() {
    if (!this.#measured) return;
    const read = i => Number(unsigned(this.#engine.sampleMetric(i)));
    const windows = Array.from({length:31}, (_, i) => ({samples:read(i*2),ns:read(i*2+1)}));
    for (let i = 0; i < 5; ++i) Object.assign(windows[i], {retired:read(62+i),calls:read(67+i)});
    return windows;
  }

  // Only an instrumented build records x87 events. Counts are per
  // worker and cumulative. Capture the first pair of raw operands for
  // each path so a trace can become a deterministic arithmetic test.
  x87() {
    if (!this.#samples) return;
    const n = this.#engine.x87Count();
    if (!n) return;
    const read = (i, field) => unsigned(this.#engine.x87Data(i, field));
    const form = key => ({tier:Number(key >> 11n & 7n), opcode:Number(key & 2047n) | 0xd800});
    const operations = [], pairs = [], guards = [];
    const reasons = [null, "control", "precision", "stack", "register", "binary32", "binary64", "integer", "range", "memory"];
    for (let i = 0; i < n; ++i) {
      const key = read(i, 0), count = Number(read(i, 1));
      if (key >> 63n) {
        pairs.push({from:form(key >> 14n), to:form(key), adjacent:!!(key >> 28n & 1n), count,
          fromSingle:!!(key >> 29n & 1n), toSingle:!!(key >> 30n & 1n)});
        continue;
      }
      if (key >> 62n) {
        guards.push({...form(key), cw:Number(key >> 14n & 0xf3fn), reason:reasons[Number(key >> 26n & 15n)], count});
        continue;
      }
      const path = Number(key >> 36n);
      const row = {...form(key), cw:Number(key >> 14n & 0xf3fn),
        status:path === 13 ? null : Number(key >> 26n & 0x27fn), count, path};
      if (path && path !== 13) {
        row.descriptor = Number(read(i, 2));
        row.operands = [3, 4, 5, 6].map(field => read(i, field).toString(16));
      }
      operations.push(row);
    }
    return {operations, pairs, guards, dropped:Number(read(-1, 0))};
  }

  // Register traffic is exact. Edges are sampled in the linked
  // dispatcher and intentionally exclude branches within one body.
  transfers() {
    if (!this.#samples) return;
    const read = i => Number(unsigned(this.#engine.jitCounter(i)));
    const result = {refills:read(58), revisits:read(5), revisited:read(6), samples:read(7),
      restores:read(8), saves:read(9), loaded:read(10), stored:read(11),
      skippedRetries:read(56), skippedRetired:read(57),
      prepared:read(12), pendingPrepared:read(13), batched:read(14), fullState:read(15),
      vectorState:read(16), replays:read(17), partialReplays:read(18), handlerAttempts:read(19),
      systemState:read(20), carriedSlots:read(47),
      leaseAttempts:Number(this.#engine.leaseAttempts.value), leaseRetired:Number(this.#engine.leaseRetired.value),
      leaseContended:Number(this.#engine.leaseContended.value),
      pollRestarts:Number(this.#engine.pollRestarts.value),
      trials:this.#trials, reverted:this.#reverted, prefixRestored:this.#prefixRestored,
      redundant:this.#redundant, linkFailures:this.#linkFailures,
      joinsRequested:this.#joinsRequested, joinsInstalled:this.#joinsInstalled, joinCompileMs:this.#joinCompileMs,
      ...this.#graphStats, ...this.#passStats, ...this.#paths};
    // The browser sums these flat counters across the CPU's modes.
    for (const [reason, row] of Object.entries(this.#retries)) {
      result[reason+"Exits"] = row.exits;
      result[reason+"Retired"] = row.retired;
      result[reason+"RetryMs"] = row.retryMs;
      if (reason !== "budget") {
        result[reason+"Eligible"] = row.eligible;
        result[reason+"Recompiled"] = row.recompiled;
        result[reason+"CompileMs"] = row.compileMs;
      }
    }
    result.guardRestored = this.#retries.guard.restored;
    const g = this.#retries.guard;
    Object.assign(result, {factExits:g.facts, factRedirected:g.redirected, factAvailable:g.available, factShort:g.short,
      factAttempts:g.attempts, factRetired:g.tier1Retired, factStalled:g.stalled, factAgain:g.again});
    const replayKeys=["completedLoops","loopTrips","maxTrips","sampleRuns","sampleSteps",
      "sampleJumps","sampleBranches","sampleCalls","sampleReturns","sampleIndirect","sampleIndirectCalls",
      "sampleLoads","sampleStores","sampleGrouped","sampleStackOps","sampleCopies","sampleAddresses",
      "sampleVector","sampleGraphs","sampleOther","sampleTestBranches","sampleMemBranches","sampleLeaves",
      "sampleStackFields","sampleAlu","selfWork"];
    replayKeys.forEach((key,i)=>{result[key]=read(21+i)});
    const warm=["warm1","warm4","warm16","warm64","warm256","warm512","warm1024","warm2048"];
    warm.forEach((key,i)=>{result[key]=read(48+i)});
    const direct=["directCalls","directRetired","directSteps","decodeBlocks","decodeSteps",
      "decodeDeopt","decodeCold","decodeRetained","decodeUncached","uncachedSteps"];
    direct.forEach((key,i)=>{result[key]=Number(this.#engine.directMetric(i))});
    if (this.#space.decodeControl) {
      const counters=["tapeLookups","tapeHits","tapePublished","tapeBusy","tapeEvictions","tapePredicted","tapeBytes"];
      counters.forEach((key,i)=>{result[key]=Number(this.#engine.decodeMetric(i))});
    }
    // The live adapter owns these globals. No shared guest memory or
    // callbacks are needed for the optional outlined-move profile.
    if (this.#env.aA) {
      const keys = ["load1","load2","load4","load8","store1","store2","store4","store8","load16","store16",
        "unaligned","split","tagHits","readWriteHits","pageFaults","codeWrites","samePage","sameStripe","readLocks"];
      if (this.#env.aT) keys.push("readOnlyHits");
      if (this.#env.aZ) keys.push("probeReadHits","probeWriteHits","probeBothHits",
        "probeReadMisses","probeWriteMisses","probeBothMisses");
      keys.forEach((key,i) => {result[key] = Number(this.#env["a"+String.fromCharCode(65+i)].value)});
    }
    return result;
  }

  drainEdges(visit) {
    if (!this.#samples) return;
    for (let i = this.#engine.edgeCount(); i; --i) {
      const retired = Number(unsigned(this.#engine.takeEdge())), tier = Number(this.#engine.takeEdge());
      const to = unsigned(this.#engine.takeEdge()), from = unsigned(this.#engine.takeEdge());
      visit(from, to, tier, retired);
    }
  }

  residency() {
    const read = kind => this.#engine.resident(kind);
    // Count prepared tape entries. Overlapping entries can share
    // one bound operand record in the snapshot.
    return { snapshots: this.#regions.size, images: read(0), steps: read(4), visits: read(2), entries: read(3) };
  }

  // Use the host clock only to reclaim inactive snapshots. A page must go
  // unused for a whole interval. No CPU state or hotness is evicted.
  trimCold() {
    this.#templates.clear();
    this.#translator?.clearTemplates();
    this.#engine.trimCold();
    this.#active = undefined;
  }

  // Called between CPU slices after a blocking wait. A retained link
  // uses its original epoch, even while the decoded graph is absent.
  park() {
    if (!this.#decoded) return 0;
    this.#decoded = false;
    this.#active = undefined;
    this.#templates.clear();
    this.#translator?.releaseInput();
    return this.#engine.park();
  }

  #close(region) {
    region.closed = true;
    region.upgrades = undefined;
    region.channel?.close();
    if (region.promotions) for (const job of region.promotions) job.cancel();
    if (region.waiting) {
      const jobs = new Set(region.waiting.values());
      region.waiting.clear();
      if (this.#options.baselineStats) this.#options.baselineStats.cancelled += jobs.size;
      for (const job of jobs) job.request?.cancel?.();
    }
  }

  invalidate() {
    for (const region of this.#regions.values()) this.#close(region);
    this.#regions.clear();
    this.#candidates = undefined;
    this.#templates.clear();
    this.#pending.clear();
    this.#active = undefined;
    this.#decoded = false;
    this.#translator?.releaseInput();
    this.#engine.clearPages();
  }

  #snapshot(pc, base, cached, checkOnly = false) {
    const { memory, page } = this.#env;
    const first = page(pc, EXECUTE);
    if (first === -1n) return;
    const next = base + 4096n;
    const last = next !== unsigned(next) ? -1n : page(next, EXECUTE);
    const length = last === -1n ? 4096 : 4096 + 14;
    const buffer = memory.buffer, offset = Number(first);
    const head = new Uint8Array(buffer, offset, 4096);
    const tail = last === -1n ? undefined : new Uint8Array(buffer, Number(last), 14);
    // A change to an unrelated mapping does not invalidate the generated
    // code. Recheck both fetch permissions and the complete byte snapshot,
    // including the prefix of the following page, on first use.
    if (cached && cached.length === length) {
      // The normal page table is word aligned. A custom page service
      // may place its page at any byte offset. Allocate an owned snapshot
      // only for a miss, never retain a view of mutable guest memory.
      let i = 0;
      if (!(offset & 3)) {
        const words = new Uint32Array(buffer, offset, 1024);
        const match = new Uint32Array(cached.buffer, cached.byteOffset, 1024);
        while (i < 1024 && match[i] === words[i]) ++i;
        i *= 4;
      } else {
        while (i < 4096 && cached[i] === head[i]) ++i;
      }
      if (i === 4096 && tail) {
        while (i < length && cached[i] === tail[i - 4096]) ++i;
      }
      if (i === length) return cached;
    }
    if (checkOnly) return;
    const code = new Uint8Array(length);
    code.set(head);
    if (tail) code.set(tail,4096);
    return code;
  }

  // Under the process read lease only a mapping change can invalidate
  // a successful proof of private read-only code (including the tail).
  // A raw snapshot, in contrast, is valid only at its exact code epoch.
  #certified(base, region, epoch) {
    if (region.checked === epoch) return true;
    if (!this.#space.codeCurrent) return false;
    if (this.#mappingEpoch !== epoch) {
      this.#mapping = this.#space.mappingEpoch?.() ?? 0n;
      this.#mappingEpoch = epoch;
    }
    if (this.#mapping && region.immutableAt === this.#mapping) return true;
    if (!this.#space.codeCurrent(base, region.epoch)) {
      region.immutableAt = 0n;
      return false;
    }
    region.immutableAt = this.#mapping;
    return true;
  }

  #validated(base, region, epoch) {
    region.epoch = epoch;
    const mapping = !region.dependencies && this.#mappingEpoch === epoch &&
      region.immutableAt === this.#mapping ? this.#mapping : 0n;
    this.#engine.validatePage(base, epoch, mapping);
  }

  // A private region may have inlined instructions from other pages.
  // Check the original snapshots directly. Dependencies can be cyclic
  // and a borrowed page must never validate another module's links.
  #current(region, epoch) {
    if (region.dependencies) for (const [base, code] of region.dependencies) {
      const other = this.#regions.get(base);
      if (other?.code !== code) return false;
      if (other.epoch !== epoch && other.checked !== epoch) {
        if (!this.#certified(base, other, epoch) && !this.#snapshot(base, base, code, true)) return false;
        other.checked = epoch;
      }
    }
    return true;
  }

  #fetch(pc, base, epoch, previous) {
    const code = previous && this.#certified(base, previous, epoch)
      ? previous.code : this.#snapshot(pc, base, previous?.code);
    if (previous && code === previous.code && this.#current(previous, epoch)) {
      this.#validated(base, previous, epoch);
      this.#upgrade(base, previous);
      return previous;
    }
    if (previous) {
      this.#close(previous);
      this.#candidates?.forget(base);
      this.#engine.dropPage(base);
    }
    if (!code) {
      this.#regions.delete(base);
      return;
    }
    const region = { code, epoch, entries: new PageEntries(base), offers: new PageEntries(base) };
    region.channel = this.#options.pages?.observe(code, this.#longMode, this.#maximum, artifact => {
      if (region.closed || this.#unusable?.has(artifact.module)) return;
      for (const offset of artifact.starts) {
        if (!Number.isInteger(offset) || offset < 0 || offset >= 4096) continue;
        const pc = base + BigInt(offset);
        const prior = region.entries.get(pc);
        if (!prior && !region.waiting?.has(pc) && !region.channel?.warmed?.(offset)) {
          if ((region.offers.get(pc)?.tier ?? 0) < artifact.tier) region.offers.set(pc, artifact, denseArtifact(artifact));
        } else if (this.#canClaim(prior, artifact)) {
          this.#queue(base, region, artifact);
          // Installation considers every start, including cold ones.
          break;
        }
      }
    }, this.#options.shared, base);
    this.#regions.set(base, region);
    return region;
  }

  #mayBind() {
    return (this.#options.tier ?? 1) === 1 && this.#warmGroups && this.#options.deopt;
  }

  #activate(base, region) {
    if (this.#active !== region) {
      const now = performance.now();
      if (this.#sweep === undefined || now >= this.#sweep) {
        if (this.#sweep !== undefined) this.trimCold();
        // Re-decoding active code after brief gaps costs more than
        // retaining it for another sweep. Code validation is independent
        // of the timer. park() drops decoded blocks when a worker waits.
        this.#sweep = now + 4000;
      }
    }
    // A Wasm chain can finish in a different Tier 0 page without a
    // host callback. Always check the engine's current selection.
    if (!this.#engine.selectPage(base))
      keepPage(this.#engine, region.code, base, region.epoch, this.#longMode, this.#mayBind());
    this.#decoded = true;
    this.#active = region;
  }

  #queue(base, region, artifact) {
    (region.upgrades ??= new Set()).add(artifact);
    if (!this.#pending.size) this.#engine.pendingLinks(1);
    this.#pending.set(base, region);
  }

  // Messages run outside a CPU slice. Rebind live links at the next
  // committed boundary, after validation of the current mapping.
  #upgrade(base, region) {
    const upgrades = region.upgrades;
    if (!upgrades) return;
    region.upgrades = undefined;
    // A shared module and the private completion can both arrive while
    // the guest is parked. Claim ready entries before spending time on
    // a redundant instance, regardless of message order.
    let shared = false;
    for (const artifact of upgrades) {
      if (artifact.finish) continue;
      // An earlier delivery in the same turn may already cover every
      // usable start. Do not create an instance merely to lose each PC.
      if (!artifact.starts.some(offset => Number.isInteger(offset) && offset >= 0 && offset < 4096 &&
          this.#canClaim(region.entries.get(base + BigInt(offset)), artifact))) {
        ++this.#redundant;
        continue;
      }
      if (this.#install(base, region, artifact, true)) shared = true;
    }
    for (const artifact of upgrades) artifact.finish?.();
    // Only unsubscribe this CPU. A sibling may still need the same job,
    // or an uncovered entry could still benefit from a partial result.
    if (shared && region.waiting?.size) {
      for (const job of new Set(region.waiting.values())) {
        if (job.done || !job.held.every(pc => region.entries.has(pc))) continue;
        job.done = true;
        for (const pc of job.held) region.waiting.delete(pc);
        if (this.#options.baselineStats) ++this.#options.baselineStats.superseded;
        job.request?.cancel?.();
      }
    }
  }

  // Optional host-supplied x64 blocks use the generated entry ABI and
  // must guard their own preconditions on every call. They are private
  // to this address space, never shared with the compiler or the cache.
  #hostBlock(pc, base, region) {
    if (!this.#longMode || this.#options.tier === 0 || !this.#space.lookupBlock) return;
    const run = this.#space.lookupBlock(pc, region.code, Number(pc - base));
    if (!run) return;
    return this.#linkBuiltin(pc, base, region, run, 4);
  }

  #linkBuiltin(pc, base, region, run, tier) {
    const entry = { run, tier, rank: Infinity };
    region.offers.delete(pc);
    region.entries.set(pc, entry, false);
    this.#engine.linkPage(base, region.epoch, run, false, false);
    this.#engine.markJit(base, pc, run, 0n, entry.tier, false, false, 0);
    this.#note(pc, entry.tier, "host", run);
    return entry;
  }

  #canClaim(previous, entry) {
    // A page-level upgrade from a sibling cannot cover this CPU's
    // private cross-page links. Keep them until the whole region is ready.
    return !(previous?.edges && entry.tier === 3) && (previous?.rank ?? 0) < (entry.rank ?? entry.tier);
  }

  #claim(start, base, region, entry, dense) {
    const previous = region.entries.get(start);
    if (!this.#canClaim(previous, entry) || this.#hostBlock(start, base, region)) return false;
    if (entry.tier === 3 && previous?.cfgSource) {
      (entry.baselines ??= new Map()).set(start,previous.baselines.get(start));
      ++this.#graphStats.cfgUpgraded;
    } else if (entry.tier === 3 && previous?.tier === 1) {
      // Page validation still covers the baseline's dependencies.
      // Templates need the original private arguments. A joined body
      // can be anchored on a different page even at the same offset.
      const baseline = previous.bound ? {
        run:previous.run, origin:this.#engine.boundValue(base,start,true),
        arg:this.#engine.boundValue(base,start,false),
      } : baselineBinding(previous, base);
      (entry.baselines ??= new Map()).set(start, baseline);
      // The retained entry keeps its own counters alive. Releasing
      // the last recovery binding also releases its reader.
      if (this.#offload && entry.blocks && previous.observer)
        (this.#joinedReaders ??= new WeakMap()).set(baseline, previous.observer);
    }
    if ((region.offers.get(start)?.tier ?? 0) <= entry.tier) region.offers.delete(start);
    region.failures?.delete(start);
    region.entries.set(start, entry, dense);
    // A newly observed label can resolve a pending call before
    // the first crossing has met the stable-edge threshold.
    if (entry.observer) this.#candidates?.observed(start);
    return true;
  }

  // Only external results can outlive their producer or the adapter
  // that supplied their imports. Never mask an error in local emission.
  #instantiate(module, optional, entry, profile = false) {
    if (optional && this.#unusable?.has(module)) return;
    try {
      const exports = new WebAssembly.Instance(module, { env: this.#env }).exports;
      const { f, j, p, v } = exports;
      if (this.#measured && exports.q && (entry.path || (this.#autoPasses && entry.tier===3) ||
          (profile && entry.tier===1 && typeof p==="function")))
        entry.completions = completionCounters(module,exports);
      // Both entries accept zero as an unhinted lookup. Only linked
      // calls can provide a label, after matching the installed PC.
      if(entry.callGroups && this.#measured) {
        entry.crossings=new Map();
        for(const [pc,{index}] of entry.callGroups) {
          const counters=[0,1].map(i=>exports[String.fromCharCode(65+2*index+i)]);
          if(!counters.every(n=>n instanceof WebAssembly.Global))
            throw new WebAssembly.LinkError("Missing call group counters");
          entry.crossings.set(pc,counters);
        }
      }
      const run = j ?? f;
      if (typeof run !== "function" || run.length !== 5) throw new WebAssembly.LinkError("Invalid Pulmu entry");
      if (run === v) entry.polls = true;
      if (profile && typeof p === "function" && p.length === 1) entry.observer = {module,read:p};
      return run;
    } catch (error) {
      if (!optional || !(error instanceof WebAssembly.LinkError)) throw error;
      (this.#unusable ??= new WeakSet()).add(module);
      ++this.#linkFailures;
    }
  }

  #promotionBudget(ms, count) {
    const predicted = BaselineDemand.estimate(ms, count);
    return BigInt(this.#options.promoteAfter ?? Math.max(1, Math.ceil(predicted * 8e6)));
  }

  #install(base, region, artifact, optional = false) {
    const begin = this.#options.onInstall && performance.now();
    const entry = { tier: artifact.tier, rank: artifact.rank ?? artifact.tier };
    if (artifact.splitRepair) entry.splitRepair = true;
    const run = this.#instantiate(artifact.module, optional, entry,
      artifact.tier === 1 && (this.#graphWork || this.#options.pages?.hotPaths || region.channel?.promote));
    if (!run) {
      for (const offset of artifact.starts) {
        if (!Number.isInteger(offset) || offset < 0 || offset >= 4096) continue;
        const pc = base + BigInt(offset);
        if (region.offers.get(pc) === artifact) region.offers.delete(pc);
      }
      return false;
    }
    entry.run = run;
    const dense = denseArtifact(artifact);
    const packed = this.#engine.linkPage(base, region.epoch, run, dense, !!region.dependencies);
    const layout = !packed ? entryLayout(artifact.module) : undefined;
    if (entry.observer) {
      entry.observer.inputs = layout?.frameInputs ?? 0;
      entry.observer.outputs = layout?.frameOutputs ?? 0;
    }
    // A fast baseline leaves a small margin for a second translation.
    // Estimate an eighth of a nanosecond saved per retired instruction.
    // Count actual compiler work, independently of delivery latency.
    if (this.#loopBodies && entry.observer && artifact.starts.length===1 &&
        !artifact.rank && artifact.deopt && !artifact.pcs &&
        singleLoop(entry.observer, artifact.starts[0], false)) entry.loopBody = true;
    const threshold = this.#linked && (entry.loopBody || region.channel?.promote) && artifact.tier === 1 && !artifact.rank
      ? this.#promotionBudget(artifact.compileMs ?? 1, artifact.pcs?.length ?? artifact.starts.length)
      : 0n;
    if (threshold && this.#warmGroups && artifact.indirect?.length)
      entry.indirect = new Map([[base, artifact.indirect]]);
    // Published modules carry page-relative starts. Local ones can also
    // include private code borrowed from other pages.
    if (this.#warmGroups && artifact.tier <= 3 && !artifact.rank && artifact.deopt) {
      entry.blocks = artifact.pcs ?? Array.from(artifact.starts, offset => base + BigInt(offset));
      if ((threshold || entry.observer) && artifact.pcs) {
        if (artifact.edges) entry.edges = artifact.edges;
        else this.#regionEdges(entry);
      }
    }
    for (const offset of artifact.starts) {
      if (!Number.isInteger(offset) || offset < 0 || offset >= 4096) continue;
      const start = base + BigInt(offset);
      if (!this.#claim(start, base, region, entry, dense)) continue;
      this.#engine.markJit(base, start, run, threshold, entry.tier, packed, !!entry.blocks,
        layout?.labels?.get(offset) ?? 0, !!entry.polls);
      const sample = this.#note(start, entry.tier, artifact.cache, run, artifact.wasmBytes, layout);
      if (sample?.body && entry.completions) sample.body.completions = entry.completions;
    }
    this.#options.onInstall?.({ base, tier: artifact.tier, starts: artifact.starts, ms: performance.now() - begin });
    return true;
  }

  // A private batch owns no shared page key. Only the compiling
  // worker has the verified origins and arguments for each entry.
  #bindTemplates(base, region, templates, beginCompile) {
    // A shared upgrade compiles the requested PC from the page bytes.
    // The private bindings are never submitted to another worker.
    const count = templates.reduce((n, template) => n + template.pcs.length, 0);
    const threshold = region.channel?.promote
      ? this.#promotionBudget(Math.max(0.125, performance.now() - beginCompile), count) : 0n;
    for (const { key, pcs, bytes, origins, args } of templates) {
      const begin = this.#options.onInstall && performance.now();
      let run = this.#templates.get(key);
      if (bytes) {
        run = new WebAssembly.Instance(new WebAssembly.Module(bytes), { env: this.#env }).exports.f;
        this.#templates.set(key, run);
      }
      if (!run) throw Error("Missing Pulmu template");
      const entry = { run, tier: 1, rank: 1, bound: true };
      this.#engine.linkPage(base, region.epoch, run, false, !!region.dependencies);
      for (const [i, pc] of pcs.entries()) {
        if ((pc & MASK) !== base) throw Error("Template crossed a page boundary");
        if (!this.#claim(pc, base, region, entry, false)) continue;
        this.#engine.markBound(base, pc, run, origins[i], args[i], threshold);
        this.#note(pc, 1, "template", run, bytes?.length);
      }
      this.#options.onInstall?.({ base, tier: 1, starts: pcs.map(pc => Number(pc - base)), ms: performance.now() - begin });
    }
    this.#recordCost(performance.now() - beginCompile, count);
  }

  // Keep each pending PC in Tier 0 until an execution boundary. Retain
  // the actual visit cell so prepared loops and warm links see the change.
  #defer(base, region, starts, message, finish, speculative = false) {
    const waiting = region.waiting ??= new Map();
    const held = [], job = { held };
    for (const offset of starts) {
      const pc = base + BigInt(offset);
      if (waiting.has(pc) || region.entries.has(pc)) continue;
      held.push(pc);
      waiting.set(pc, job);
      this.#engine.deferJit(base, pc, true);
    }
    if (!held.length) throw Error("Missing deferred entry");
    const stats = this.#options.baselineStats;
    const start = stats && performance.now();
    const offloaded = !!(message.hints || message.windows);
    const queued = offloaded && stats && this.#measured ? this.#options.sampleClock() : undefined;
    const group = queued === undefined ? undefined : speculative ? "lookahead" :
      this.#baseline.depth?.() ? "pending" : "single";
    const demand = offloaded && this.#demand;
    if (demand) {
      message.queueTime = true;
      const forecast = demand.forecast(region, starts);
      if (forecast) message.forecast = forecast;
    }
    if (stats) ++stats[offloaded ? "worker" : "module"];
    const receive = result => {
      if (job.done || this.#regions.get(base) !== region || waiting.get(held[0]) !== job) return;
      job.done = true;
      const received = stats && performance.now();
      if (stats) {
        ++stats.received;
        if (result?.cache === "memory" || result?.cache === "joined")
          stats[result.cache] = (stats[result.cache] ?? 0) + 1;
        stats.deliveryMs += received - start;
        stats.compileMs += result?.elapsed ?? 0;
      }
      this.#queue(base, region, { finish: () => {
        if (stats) stats.linkDelayMs += performance.now() - received;
        if (!result?.module || (message.hints && !result.starts?.includes(starts[0])) ||
            (message.windows && !coversRegion(message.entries, result.starts))) {
          if (stats) ++stats.failed;
          if (offloaded && !speculative) this.#offload = false;
        } else if (held.some(pc => !region.entries.has(pc))) {
          const install = demand && demand.now();
          const cursor = queued !== undefined && this.#samples.length;
          if (finish(result) === false) {
            // The worker's ABI was incompatible. Retry on this CPU
            // after releasing the PCs, without re-requesting that job.
            this.#offload = false;
            this.#baseline = undefined;
            if (stats) ++stats.failed;
          } else {
            if (demand) demand.complete(result, demand.now() - install);
            if (stats) ++stats.installed;
            if (queued !== undefined) {
              // One new body per successful worker result. Later joins
              // and restorations of this baseline keep its first use.
              const body = this.#samples[cursor]?.body;
              if (body?.id === cursor) {
                const cached = !!result.cache;
                body.job = {queued, group, cached, installed:this.#options.sampleClock(),
                  compileMs:cached ? 0 : result.compileMs ?? result.elapsed ?? 0};
              }
            }
          }
        } else if (stats) ++stats.superseded;
        // A worker can fail, or a higher tier may already own a PC.
        // Leave all unclaimed entries runnable, even after a park.
        for (const pc of held) {
          waiting.delete(pc);
          if (!region.entries.has(pc)) this.#engine.deferJit(base, pc, false);
        }
      }});
    };
    try {
      job.request = this.#baseline(message, receive);
      if (stats && job.request?.sourceBytes !== undefined) {
        stats.sourceBytes = (stats.sourceBytes ?? 0) + job.request.sourceBytes;
        stats.referenceBytes = (stats.referenceBytes ?? 0) + job.request.referenceBytes;
      }
    }
    catch { receive(); }
  }

  #accept(pc, base, region, artifact, optional = false) {
    if (!this.#install(base, region, artifact, optional)) return false;
    if (artifact.tier === 1) this.#recordCost(artifact.compileMs, artifact.pcs?.length ?? artifact.starts.length);
    // Private bindings and cross-page dependencies cannot be described
    // by one shared page key.
    if (!artifact.pcs && !this.#options.soleThread) {
      if (artifact.tier === 1 && region.channel?.promote) {
        artifact.root = Number(pc - base);
        artifact.work = region.work?.get(pc) ?? this.#warmup;
        region.work?.delete(pc);
      }
      region.channel?.publish(artifact);
    }
    return true;
  }

  // Keep an observed side exit with its producer or start one independent
  // job for a nearby warm page. Never fetch or change mappings here.
  #anticipate(base, region, profile) {
    if (!this.#demand || this.#warmup < 192 ||
        !this.#demand.available(this.#baseline.depth?.() ?? 0)) return;
    const stats = this.#options.baselineStats;
    const limit = Math.min(8, profile.entries.length);
    for (let i = 0; i < limit; ++i) {
      const offset = profile.entries[i];
      const target = unsigned(this.#engine.warmSuccessor(base, offset)), page = target & MASK;
      if (target === base + BigInt(offset)) continue;
      const peer = this.#regions.get(page);
      if (!peer || peer.epoch !== region.epoch || peer.waiting?.has(target) ||
          peer.entries.has(target) || peer.offers.has(target)) continue;
      if (page === base) {
        const next = Number(target - base);
        if (profile.entries.includes(next)) continue;
        profile.entries.push(next);
        if (stats) ++stats.earlyEntries;
        return;
      }
      const candidate = baselineProfile(this.#engine, target, page, this.#mayBind());
      if (candidate) return {target, page, peer, candidate};
    }
  }

  #deferPage(pc, base, region, profile, shared, planMs = 0, speculative = false) {
    const next = !speculative && !planMs && this.#anticipate(base, region, profile);
    const installed = Array.from(region.entries.keys(), start => Number(start - base))
      .filter(offset => !profile.entries.includes(offset));
    // The client's postMessage transfers the hints buffer. Keep only
    // local indirect predictions for upgrades after the CPU is parked.
    const indirect = region.channel?.promote
      ? profile.hints.filter(hint => hint & ((1 << 24) | (1 << 26))) : undefined;
    const input = this.#baseline.pageRefs && !this.#options.soleThread && region.channel?.reference
      ? {channels:[region.channel]} : {bytes:region.code};
    // Snapshot before deferJit replaces local counts with a sentinel.
    // Keep the frequencies independent of entry and edge identities.
    // Distinct histories can still subscribe to the same verified job.
    let weights, sites;
    const rows = [], exits = [];
    for (const offset of new Set([...profile.entries,...profile.hints])) {
      if (offset >= 4096 || rows.length >= 128) continue;
      const weight = this.#engine.blockWeight(base, offset);
      if (!weight) continue;
      rows.push(weight);
      if (region.channel?.promote && weight >> 49n) {
        const site = this.#engine.indirectSite(base, offset);
        if (site >= 0) exits.push((offset << 12) | site);
      }
    }
    if (rows.length) weights = BigUint64Array.from(rows);
    if (exits.length) sites = Uint32Array.from(exits);
    let forecast;
    if (weights && this.#cost>0) {
      // Give the next comparable window of execution a conservative
      // credit of 16 ns per prepared operation. Include slow paths in
      // the same units used by charge(). The scheduler only orders
      // queued work with this hint, never dropping an eligible job.
      let work=0;
      for (const word of weights) {
        const visits=Number((word>>12n)&16383n), size=Number((word>>26n)&255n);
        work+=visits*(size+Number((word>>34n)&1n)*8);
      }
      forecast={costMs:this.#cost,savedMs:work*16e-6};
    }
    const request = { ...profile, ...input, weights, forecast, maximum:this.#maximum, longMode:this.#longMode, shared, installed };
    this.#baselineAdvice(request, region.channel?.promote);
    this.#defer(base, region, profile.entries, request, ({module, starts, elapsed = 0, compileMs = elapsed, wasmBytes, cache}) => {
      if (!this.#accept(pc, base, region, { module, starts, wasmBytes, deopt:true, tier:1, compileMs:planMs + compileMs,
        weights:region.channel?.promote ? weights : undefined, sites, indirect, cache }, true)) return false;
      this.#options.onCompile?.({ pc, base, size:wasmBytes, entries:region.entries.size });
    }, speculative);
    if (!speculative) this.#requested(pc, base, region);
    if (next && this.#offload) {
      if (this.#options.baselineStats) ++this.#options.baselineStats.earlyPages;
      this.#deferPage(next.target, next.page, next.peer, next.candidate, shared, 0, true);
    }
    return true;
  }

  #compile(pc, base, region) {
    const offer = region.offers.get(pc);
    if (offer && this.#install(base, region, offer, true)) return true;
    this.#activate(base, region);
    const reason = BigInt(this.#engine.probeCode(pc));
    if (reason === TRUNCATED && region.code.length === 4096)
      return this.#fetchFault(base + 4096n);
    if (reason) {
      this.frame[STOP] = reason;
      return false;
    }
    // A one-byte breakpoint needs neither a compilation request nor
    // a private module. Keep the normal epoch, mapping and link checks.
    if (region.code[Number(pc-base)] === 0xcc && (this.#longMode || pc !== 0xffffffffn)) {
      this.#linkBuiltin(pc, base, region, this.#engine.int3, 1);
      return true;
    }
    const begin = performance.now();
    const deopt = !!this.#options.deopt;
    const shared = this.#options.soleThread ? false : this.#options.shared;
    const bindTemplates = this.#mayBind();
    const profile = this.#offload && baselineProfile(this.#engine, pc, base, bindTemplates);
    if (profile) return this.#deferPage(pc, base, region, profile, shared);
    if (this.#options.follow !== "observed") this.#compiler.load(region.code, base, this.#longMode);
    const bytes = this.#compiler.compile([pc], this.#maximum, {
      ...this.#options, deopt, installed: region.entries.keys(), across: this.#linked,
      bindTemplates, shared, planRegion:!!this.#offload,
    });
    if (bytes.templates) {
      this.#bindTemplates(base, region, bytes.templates, begin);
    } else {
      const starts = [];
      let local = true;
      const pcs = this.#compiler.blocks();
      for (const start of pcs) {
        const page = start & MASK;
        if (page === base) {
          starts.push(Number(start - base));
        } else {
          // Only entries on the origin page have the right relocation
          // base. No other worker can reuse this module by one page key.
          const other = this.#regions.get(page);
          if (other?.epoch !== region.epoch) throw Error("Unvalidated Pulmu code page");
          if (!region.dependencies?.has(page)) this.#engine.borrow(base, page);
          (region.dependencies ??= new Map()).set(page, other.code);
          local = false;
        }
      }
      if (bytes.planned) {
        if (local) {
          // Discovery declined every cross-page edge. This body is now
          // eligible for the ordinary single-page cache and worker IR.
          const count = this.#engine.localEdges(base);
          const hints = new Uint32Array(1 + count);
          hints[0] = starts[0];
          for (let i = 0; i < count; ++i) hints[i+1] = this.#engine.baselineHint(i);
          return this.#deferPage(pc, base, region, {entries:starts, hints}, shared, performance.now() - begin);
        }
        // Live discovery has already selected every entry. Capture the
        // predictions before parking can release the active images.
        const plan = {blocks:pcs};
        this.#regionEdges(plan);
        const chunks = new Map([[base, region]]);
        for (const start of pcs) {
          const page = start & MASK;
          if (!chunks.has(page)) chunks.set(page, this.#regions.get(page));
        }
        const message = this.#regionJob(base, chunks, pcs, plan.edges, "tier1");
        // Do not decode through a fallthrough into an existing entry.
        if (region.entries.size) message.installed = Array.from(region.entries.keys(), start => Number(start - base))
          .filter(offset => !starts.includes(offset));
        const planMs = performance.now() - begin;
        this.#defer(base, region, starts, message, ({module, elapsed = 0, compileMs = elapsed, wasmBytes, cache}) => {
          if (!this.#accept(pc, base, region, {module, pcs, starts, wasmBytes, edges:plan.edges, deopt, tier:1, cache,
            compileMs:planMs + compileMs}, true)) return false;
          this.#options.onCompile?.({pc, base, size:wasmBytes, entries:region.entries.size});
        });
        this.#requested(pc, base, region);
        return true;
      }
      const size = bytes.length;
      const finish = ({module, compileMs}, optional = false) => {
        const artifact = { module, starts, wasmBytes:size, deopt, tier: this.#options.tier ?? 1, compileMs };
        if (!local) artifact.pcs = pcs;
        return this.#accept(pc, base, region, artifact, optional);
      };
      if (this.#baseline) {
        if (!starts.includes(Number(pc - base))) throw Error("Missing baseline root");
        const emitMs = performance.now() - begin;
        this.#defer(base, region, starts, {wasm:bytes}, ({module, elapsed = 0}) =>
          finish({module, compileMs:emitMs + elapsed}, true));
        this.#requested(pc, base, region, size);
        return true;
      }
      finish({module:new WebAssembly.Module(bytes), compileMs:performance.now()-begin});
    }
    if (!region.entries.has(pc)) throw Error("Missing paged entry");
    this.#requested(pc, base, region, bytes.length);
    return true;
  }

  #charge(address, visits, work, threshold, extra = 0) {
    const pc = unsigned(address), base = pc & MASK;
    const region = this.#regions.get(base), channel = region?.channel;
    if (region?.offers.has(pc)) return visits;
    const total = channel?.charge?.(Number(pc - base), visits) ?? visits;
    if (channel?.promote) (region.work ??= new Map()).set(pc, total * work);
    // Only an idle compiler gets credit for the observed path. The
    // shared count and the promotion profile above stay per block.
    const demand = this.#offload && region && this.#demand;
    const pending = demand ? this.#baseline.depth?.() ?? 0 : 0;
    if (demand && !pending && extra > 0) work += extra;
    // Keep the first cheap loops on the normal ramp. Once the working
    // set expands, let costly interpreted blocks earn a request sooner.
    const fallback = Math.min(threshold, Math.max(512, Math.ceil(threshold * 12 / work)));
    const goal = demand
      ? demand.goal(region, Number(pc - base), visits, total, work, fallback, threshold, pending)
      : fallback;
    if (total >= goal) return visits;
    // Exponential backoff limits crossings on a long-running local loop.
    return visits + Math.min(goal - total, visits, 1024);
  }

  #requested(pc, base, region, size) {
    // Only fresh baseline requests advance the warmup
    // policy. Shared modules, DLL pack hits and repairs cost differently.
    if ((this.#options.tier ?? 1) === 1 && typeof this.#options.warmup === "function")
      this.#warmup = this.#options.warmup(++this.#compiled);
    if (size !== undefined) this.#options.onCompile?.({ pc, base, size, entries: region.entries.size });
  }

  // A label can still execute inside the old graph after its public
  // binding has changed. Losing such a label at installation can turn
  // a loop into several one-instruction dispatches. Keep the old graph
  // intact unless every selected entry can move together.
  #ownsPath(roots, one, two) {
    for (const pc of roots) {
      const owner = this.#regions.get(pc & MASK)?.entries.get(pc);
      if (owner !== one && owner !== two) return false;
    }
    return true;
  }

  // After a stable inter-module transfer, use completed baseline
  // counters to select the frequently executed portion of the two
  // graphs. Keep skipped labels as discovery boundaries. All other
  // code, including the cold arms, stays on its current binding.
  #hotPath(a, b, one, two) {
    if (!this.#offload || this.#options.pages?.promotions === false ||
        one.tier !== 1 || !one.observer || !two.observer ||
        one.requested || two.requested || !this.#regions.get(a & MASK)?.channel?.promote ||
        !this.#regions.get(b & MASK)?.channel?.promote) return;
    const {rows, starts} = this.#transferRows(a, b, one, two);
    const first = rows.get(a), second = rows.get(b);
    if (!first || !second) return;
    const demand = this.#pathDemand ??= new TransferDemand();
    const proposal = demand.forecast(first, second, [...rows.values()]);
    if (!proposal) return;
    const {selected, forecast} = proposal;
    const roots = selected.map(row => row.pc);
    if (!this.#ownsPath(roots, one, two)) return;
    for (const pc of roots) starts.delete(pc);
    return {roots, starts, ...this.#packPath(selected, roots), forecast};
  }

  #transferRows(a, b, one, two, extra, required) {
    const rows = new Map(), starts = new Set();
    const collect = (entry, start) => {
      const members = new Set(entry.blocks);
      const initial = entry === one || entry === two;
      if (initial) for (const pc of members) starts.add(pc);
      const regional = !!entry.edges;
      forEachTransfer(entry.observer, regional ? 2 : 1, (word, size, visits, branch, index, target, ret) => {
        const key = word & 4095;
        const pc = regional ? entry.blocks[key] : (start & MASK) + BigInt(key);
        if (pc === undefined || !members.has(pc) ||
            (one !== two && (pc === a || pc === b) && pc !== start)) return;
        // An owner can be replaced before it has recorded its first
        // trip. Never add counts across generations. The current
        // counter is still the only clock for charging worker delay.
        const live = visits, earlier = entry.earlier?.get(pc);
        if (earlier?.size === size && earlier.visits > visits)
          ({visits,branch,target} = earlier);
        if (!visits) return;
        // A borrowed continuation and the page that owns the public
        // label may both report this PC. Never add the two counts.
        const prior = rows.get(pc);
        if (!initial && starts.has(pc)) return;
        if (prior && prior.visits >= visits) return;
        rows.set(pc, {pc, word, size, visits, live, branch, index, target, ret, peer:entry.handoffs?.get(pc), owner:entry});
      });
    };
    collect(one, a);
    if (one !== two) collect(two, b);
    const first = rows.get(a), second = rows.get(b);
    if (extra && first?.visits >= 4096 && second?.visits >= 4096) {
      const borrow = pc => {
        if (rows.has(pc)) return false;
        const binding = this.#regions.get(pc & MASK)?.entries.get(pc);
        // Two live baselines nominate the path. Other owners may
        // already have installed a private entry. Their retained
        // counters can guide discovery, never increase the forecast.
        const source = binding?.tier === 1 ? binding : binding?.cfgSource ?? binding?.proposal?.source ?? binding?.retry;
        if (!source?.observer || !source.blocks || binding.joining ||
            source === one || source === two || extra.has(binding)) return false;
        extra.set(binding, pc);
        collect(source, pc);
        return true;
      };
      // A decoded destination must still have its own Tier 1 binding
      // and evidence of use. Give it priority over unrelated returns.
      expandTransfers(rows, first, second, borrow, required, pc => {
        const owner = this.#regions.get(pc & MASK)?.entries.get(pc);
        const source = pathSource(owner);
        if (source?.observer && !owner.joining && source.rejectedPeer === undefined)
          return source.handoffs?.get(pc);
      });
    }
    return {rows, starts};
  }

  #packPath(selected, roots, trim, factor = 1) {
    const order = new Map(roots.map((pc, i) => [pc, i]));
    const advice = Uint32Array.from(selected, row => (row.word & ~4095) | order.get(row.pc));
    // One scale preserves relative frequency and either direction of
    // a branch even when an inner loop has very large counts.
    const length = row => trim && row.owner === trim ? factor : 1;
    const scale = Math.max(1, ...selected.map(row => row.visits / length(row) / 16383));
    const weights = BigUint64Array.from(selected, row =>
      packTransfer(order.get(row.pc), row.size, row.visits, row.branch, scale * length(row)));
    return {advice, weights};
  }

  // Only real crossings can sponsor a group. An internal CALL needs
  // the observed dispatch root as its public entry. The worker checks
  // its original code and every selected boundary independently.
  #caller(a,b,one,two,batch) {
    if (!one?.observer || one.tier!==1 || !two || one.run===two.run ||
        one.joining || one.rejectedPeer!==undefined || one.callJobs?.has(a) ||
        !one.blocks || two.joining || (two.tier!==1 &&
          two.proposal?.selection?.applied!=="function")) return;
    const priced=this.#options.priceCalls;
    const begin=priced && performance.now();
    const page=this.#regions.get(a&MASK);
    const rows=[];
    forEachTransfer(one.observer,one.edges?2:1,(word,size,visits,branch,index,_,ret)=>{
      const k=word&4095;
      const pc=one.edges ? one.blocks[k] : (a&MASK)+BigInt(k);
      if (pc!==undefined) rows.push({pc,size,visits,branch,ret,index,writes:!!(word&0x10000000)});
    });
    let offer=observedCaller(page.code,a,b,rows,this.#longMode);
    if (!offer && this.#options.indirectCalls && this.#options.directCalls==="adaptive" &&
        two.tier===1 && two.observer) {
      const returns=[];
      forEachTransfer(two.observer,two.edges?2:1,(_word,_size,count,_arm,_i,pc,ret)=>{
        if (ret && pc!==undefined) returns.push({pc,count});
      });
      offer=observedIndirectCaller(a,b,rows,returns,page.code);
    }
    if (!offer) return;
    promotionEvent(this.#promotionRows?.get(a), "caller");
    if (priced) {
      const root=rows.find(r=>r.pc===a);
      const continuation=rows.find(r=>r.pc===offer.site)?.visits;
      let matching=offer.matched ?? 0;
      if (!offer.indirect && two.observer)
        forEachTransfer(two.observer,two.edges?2:1,(_word,_size,count,_arm,_i,target,ret)=>{
          if (ret && target===offer.site) matching+=count;
        });
      const demand=this.#passDemand ??= new PassDemand();
      const interval=this.#timed ? this.#engine.transferTime(a,b) : 0;
      const bid=demand.call({entries:root.visits,visits:offer.visits,continuation,matching,
        blocks:(offer.prefix?.length ?? 0)+2+(two.blocks?.length ?? 1),
        depth:this.#baseline.depth?.() ?? 0,interval});
      if (!bid) {
        promotionEvent(this.#promotionRows?.get(a), "callPrice");
        if (this.#samples) ++this.#selectionStats().passCallsSkipped;
        return;
      }
      offer.bid=bid;
      offer.counter=root.index;
      offer.steps=root.size;
      offer.analysisMs=performance.now()-begin;
    }
    offer.source=one;
    let calls=batch.get(b);
    if (!calls) batch.set(b,calls=new Map());
    calls.set(a,offer);
  }

  // A pending nomination owns no links. Once it finishes, only a
  // currently installed sibling can supply the original Wasm function.
  // The page registry stores PC names, never a retained instance.
  #shareCaller(target,owner,body,row) {
    const {pc,source}=row,base=pc&MASK,origin=target&MASK;
    const page=this.#regions.get(base);
    const plan=page.callSites?.get(row.site);
    if (!plan || plan.target!==target || plan.peer!==owner.callIdentity) return false;
    const index=sharedCallIndex(plan,row);
    if (index<0) return false;
    const claim={...row,index};
    if (plan.pending) {
      plan.pending.set(pc,claim);
      (source.callJobs??=new Set()).add(pc);
      return true;
    }
    const sibling=plan.roots.map(at=>page.entries.get(at)).find(e=>e?.callSite===plan);
    if (!sibling || sibling.run===body.run) return false;
    const chunks=new Map([[origin,owner],[base,page]]);
    if (!this.#currentChunks(chunks) || page.entries.get(pc)!==source ||
        owner.entries.get(target)!==body) return false;
    const start=performance.now();
    if (!this.#installJoin(pc,target,source,body,chunks,[pc],undefined,plan.bytes,
        origin,[],true,undefined,undefined,new Map([[pc,claim]]),plan,sibling)) return false;
    (source.callJobs??=new Set()).add(pc);
    if (this.#samples) {
      const stats=this.#selectionStats();
      ++stats.passCallsLinked;
      ++stats.passCallsReused;
      stats.passCallsLinkMs+=performance.now()-start;
    }
    return true;
  }

  // Pending aliases share the sender, the worker and possibly the
  // same visits. Only one surviving dispatch root sponsors the link.
  #priceCalls(live,result,stats) {
    let best,benefit=0,analysisMs=0;
    const start=performance.now();
    for (const [pc,row] of live) {
      const {source,counter,bid}=row;
      analysisMs+=row.analysisMs;
      const spent=Number(source.observer.read(counter)&0xffffffffn)-bid.entries;
      const saved=bid.extra*(bid.horizon-spent)*1e-6;
      if (spent<0 || !(saved>bid.linkMs)) {
        live.delete(pc);
        continue;
      }
      row.spent=spent;
      if (saved>benefit) {
        best=row;
        benefit=saved;
      }
    }
    const quote=best && this.#passDemand.callDelivery(best.bid,result,best.spent,
      analysisMs+(performance.now()-start));
    if (!quote) {
      if (stats) ++stats.passCallsLate;
      return false;
    }
    if (this.#measured) best.sponsor=quote;
    return true;
  }

  // Build one immutable graph per destination and batch. The callee
  // and the post-call PCs retain their existing independent bindings.
  // Only a still-live caller is replaced. Each already paid for a real
  // crossing, so no interior return or stale label can sponsor a job.
  #connect(target,calls) {
    const origin=target&MASK, owner=this.#regions.get(origin);
    const current=pc=>this.#regions.get(pc&MASK)?.entries.get(pc);
    const body=current(target);
    if (!body || body.joining || (body.tier!==1 &&
        body.proposal?.selection?.applied!=="function")) return;
    let ranked=[...calls.values()].filter(({pc,source})=>
      source===current(pc) && !source.joining && source.run!==body.run)
      .sort((a,b)=>b.visits-a.visits);
    if (ranked[0]?.bid) ranked.sort((a,b)=>b.bid.forecast.savedMs-a.bid.forecast.savedMs);
    const share=this.#options.shareCallers;
    if (share) ranked=ranked.filter(row=>row.indirect || !this.#shareCaller(target,owner,body,row));
    if (!ranked.length) return;
    // Never mix guarded and static sites in one executable receipt.
    if (ranked[0].indirect) ranked=ranked.slice(0,1);
    else if (this.#options.indirectCalls) ranked=ranked.filter(row=>!row.indirect);
    // One adaptive body per destination and code generation. A label
    // covered by that body may still join it above. Later unrelated
    // sites keep their existing links instead of cloning the callee.
    let family;
    if (ranked[0].bid) {
      const active=owner.callTargets?.get(target);
      if (active && (active.pending || active.roots.some(pc=>current(pc)?.family===active))) {
        if (this.#samples) ++this.#selectionStats().passCallsLimited;
        return;
      }
    }
    const plan=share && sharedCallPrefix(ranked,pc=>current(pc)?.tier===1);
    const claims=new Map(),chunks=new Map([[origin,owner]]);
    const sites=plan ? ranked.filter(row=>sharedCallIndex(plan,row)>=0) :
      ranked[0].prefix ? ranked.slice(0,1) : ranked.filter(r=>!r.prefix).slice(0,4);
    if (sites[0].bid) {
      family={pending:true,roots:plan?.roots ?? sites.map(row=>row.pc)};
      (owner.callTargets??=new Map()).set(target,family);
    }
    for(const [i,row] of sites.entries()) {
      const {pc,source}=row;
      promotionEvent(this.#promotionRows?.get(pc), "callJob");
      claims.set(pc,{...row,index:plan ? sharedCallIndex(plan,row) : i});
      (source.callJobs??=new Set()).add(pc);
      chunks.set(pc&MASK,this.#regions.get(pc&MASK));
    }
    const roots=plan ? [target,...plan.roots,...plan.rest] :
      [target,...sites.map(v=>v.pc),...(sites[0].prefix??[])];
    const request=this.#regionJob(origin,chunks,roots,[],"tier3");
    request.directCalls=this.#options.directCalls;
    if (sites[0].indirect) request.indirectCall=true;
    if(inlinePulmuCall(request.directCalls))request.inlineHeat=inlineHeatFor(target,body);
    if (sites[0].bid) request.forecast=sites[0].bid.forecast;
    if(plan || sites[0].prefix)request.callPrefix=true;
    if(plan) {
      request.callRoots=plan.roots.length;
      const sender=chunks.get(plan.site&MASK);
      plan.target=target;
      plan.peer=owner.callIdentity??=Symbol();
      plan.pending=claims;
      (sender.callSites??=new Map()).set(plan.site,plan);
    }
    request.countPasses=this.#measured;
    request.queueTime=true;
    const stats=this.#samples && this.#selectionStats();
    if(stats)++stats.passCallsRequested;
    const received=result=>{
      if(!stats || !result)return;
      ++stats.passCallsResponses;
      if(!result.cache)stats.passCallsWorkerMs+=result.compileMs ?? result.elapsed ?? 0;
      stats.passCallsQueueMs+=result.queueMs ?? 0;
    };
    const width=this.#longMode?64:32;
    const relative=pc=>BigInt.asIntN(width,pc-origin);
    this.#compileRegion(origin,chunks,request,result=>{
      received(result);
      const {module,starts,wasmBytes}=result;
      // Do not trust a reordered result or a module compiled under a
      // different policy. Recheck the return sites against real decode.
      if (plan ? starts[2]!==relative(plan.site) :
          sites.some(({pc,site},i)=>starts[1+2*i]!==relative(pc) ||
            starts[2+2*i]!==relative(site))) return;
      if (stats) ++stats.passCallsPrepared;
      const now=current(target);
      if (now!==body && now?.proposal?.selection?.applied!=="function") return;
      const live=new Map();
      for(const row of claims.values()) {
        const {pc,source}=row;
        if (source!==current(pc) || source.joining || source.rejectedPeer!==undefined ||
            source.run===now.run) continue;
        live.set(pc,row);
      }
      if(!live.size || (sites[0].bid && !this.#priceCalls(live,result,stats))) return;
      const start=performance.now();
      const head=live.values().next().value;
      if (plan)plan.bytes=wasmBytes;
      if (this.#installJoin(head.pc,target,head.source,body,chunks,[...live.keys()],
          module,wasmBytes,origin,[],true,undefined,undefined,live,plan)) {
        const linkMs=performance.now()-start;
        if (head.bid) this.#passDemand.installed(linkMs);
        if (!stats) return;
        stats.passCallsLinked+=live.size;
        if (plan)stats.passCallsReused+=live.size-1;
        stats.passCallsLinkMs+=linkMs;
        stats.passCallsBytes+=wasmBytes;
      }
    },rejected=>{
      if (plan) delete plan.pending;
      if (family) family.pending=false;
      received(rejected);
    });
  }

  #callTarget(site, direct = false) {
    const at = BigInt.asUintN(32, site - 5n);
    const bytes = this.#regions.get(at & MASK)?.code, offset = Number(at & 4095n);
    if (!bytes || offset + 5 > bytes.length || (direct && bytes[offset] !== 0xe8)) return;
    const delta = new DataView(bytes.buffer, bytes.byteOffset + offset + 1, 4).getInt32(0, true);
    return BigInt.asUintN(32, site + BigInt(delta));
  }

  // A callee can be expensive at its public entry even when some callers
  // already own inlined copies. Reuse the completed Tier 1 block counters
  // from discovery. An independent request never captures a peer page.
  #independent(head, rows) {
    const {pc,owner:source,live,index}=head;
    if (source.joining || source.functions?.has(pc) || source.rejectedPeer!==undefined ||
        live<4096 || !head.branch || !(head.word&0x10000000)) return;
    const base=pc&MASK, region=this.#regions.get(base);
    if (region?.entries.get(pc)!==source) return;
    const roots=[pc], chunks=new Map([[base,region]]);
    const site=passSite(pc,pc,chunks,roots,head);
    const demand=this.#passDemand ??= new PassDemand();
    const bid=demand.independent(head,rows,this.#baseline.depth?.() ?? 0,this.#prior(region,site));
    if (!bid) return;
    (source.functions ??= new Set()).add(pc);
    promotionEvent(this.#promotionRows?.get(pc), "functionJob");
    const message=this.#regionJob(base,chunks,roots,[],"tier3");
    message.passPlan=bid.passPlan;
    message.forecast=bid.forecast;
    this.#compileRegion(base,chunks,message,result=>{
      // A fused path may have installed first. Never displace it, or
      // a new baseline with a different clock, on this delayed reply.
      if (region.entries.get(pc)!==source || source.joining) {
        if (this.#passStats) ++this.#passStats.passFunctionSuperseded;
        return;
      }
      const begin=performance.now();
      const spent=Number(source.observer.read(index)&0xffffffffn)-live;
      const delivery=demand.delivery(bid,result,spent);
      if (!delivery || delivery.left*delivery.extra*1e-6<=delivery.setupMs+result.wasmBytes*1e-6) {
        if (this.#passStats) {
          ++this.#passStats.passLate;
          ++this.#passStats.passFunctionLate;
        }
        return;
      }
      // Describe only the public label. Interior PCs keep their Tier 1
      // owners. A future closed loop can still use their observations.
      const shape={head:pc,labels:new Set(roots),closed:false,spine:1,
        blocks:[{pc,steps:head.size,arm:0}]};
      const proposal={source,shape,a:pc,b:pc,ends:new Map(),gain:delivery.extra,
        bytes:result.wasmBytes,selection:result.selection};
      const layout=entryLayout(result.module);
      if (!layout) return;
      if (this.#measured) {
        layout.traceShape=shape;
        layout.quote={baseNs:0,gainNs:delivery.extra,expectedExtraNs:bid.extra,
          expectedLeft:bid.left,visits:live,...delivery};
      }
      if (this.#installJoin(pc,pc,source,source,chunks,roots,result.module,result.wasmBytes,
          base,[],true,layout,proposal)) {
        this.#installedPass(region.entries.get(pc),base,site,bid,result,delivery,performance.now()-begin);
        if (this.#passStats) ++this.#passStats.passFunctionLinked;
      }
    },rejected=>{
      if (rejected) demand.delivery(bid,rejected);
    });
  }

  // A private job can reuse both baselines' public boundaries. The
  // first stable transfer supplies a seed on either ISA. The optional
  // PE32 layout can also use the original unprofiled loop policy.
  #singleEntry(a, b, one, two, roots) {
    const pages = this.#options.pages;
    if (!pages?.callLoops || !this.#offload || this.#options.soleThread ||
        this.#options.shared !== VERSIONED_LOCKS || one.tier !== 1) return;
    const internal = one === two;
    const callLoop = !this.#longMode && (a & MASK) !== (b & MASK) && roots?.length <= 128 &&
      (internal ? this.#callTarget(b, true) === a : this.#callTarget(a) === b || this.#callTarget(b) === a);
    if (internal && (!callLoop || !pages.hotPaths || !one.observer)) return;
    const lookup = pc => this.#regions.get(pc & MASK)?.entries.get(pc);
    const trace = this.#promotionRows?.get(a);
    promotionEvent(trace, "considered");
    let path, extra, pairCount, counts, evidence, interior;
    const planning = pages.hotPaths && one.observer && two.observer;
    const beginAnalysis = planning && performance.now();
    const pool = planning && (this.#candidates ??= new PathCandidates());
    // A delayed worker can see another public owner. Read the live
    // transfer once for this nomination, then recheck both sources at
    // installation. Opposite directions can span the very same work.
    const interval = planning && !internal && this.#timed && this.#autoPasses
      ? Math.max(this.#engine.transferTime(a,b),this.#engine.transferTime(b,a)) : 0;
    if (planning) {
      // A measured transfer can complete a loop even while a shared
      // callee retains its own baseline. Never require a baseline join
      // to make its labels visible to an optimizing request.
      extra = new Map();
      const required = pool.required(a,b);
      const {rows, starts} = this.#transferRows(a, b, one, two, extra, required);
      evidence = rows;
      const first = rows.get(a), second = rows.get(b);
      if (internal) {
        // Recheck live evidence on every retry. Never treat the private
        // continuation as a second binding or a removed dispatch.
        interior = internalCall(rows, one, site => this.#callTarget(site, true), lookup, b);
        if (interior?.head !== a) return;
        counts = [first, second];
      } else if (first && second) {
        if (this.#autoPasses && !this.#longMode) {
          this.#independent(first,rows);
          this.#independent(second,rows);
        }
        if (!this.#longMode && (this.#autoPasses || (this.#options.internalCalls &&
            pulmuFunctionBits(this.#options.fpFunctions, false, true)))) {
          for (const owner of [one, two]) {
            if (owner.internalCall) continue;
            const offer = internalCall(rows, owner, site => this.#callTarget(site, true), lookup);
            if (!offer) continue;
            const {head, site} = offer;
            owner.internalCall = true;
            this.#singleEntry(head, site, owner, owner, [...new Set([head, site, ...owner.blocks])]);
          }
        }
        counts = [first, second];
        const demand = this.#pathDemand ??= new TransferDemand();
        path = demand.path(first, second, [...rows.values()],
          Math.min(one.observer.outputs, two.observer.inputs),interval,this.#autoPasses);
      }
      if (extra.size && (path || (callLoop && required?.size))) {
        let selected = path?.selected ?? [];
        if (callLoop) {
          // A decoded callee and its continuation may be colder
          // than the sampled path. Preserve the pair even when its
          // profile alone did not justify a speculative hot spine.
          const expanded = extendBoundaries(roots, selected, rows, required);
          roots = expanded.roots;
          pairCount = expanded.pairCount;
          selected = expanded.rows;
          if (path) path.selected = selected;
        } else pairCount = orderTransfers(selected, starts);
        // The frequency and page limits can discard an entire owner.
        // Its later replacement must not cancel an unrelated result.
        const used = new Set(selected.map(row => row.owner));
        for (const binding of extra.keys()) {
          const source = binding.tier === 1 ? binding : binding.cfgSource ?? binding.proposal?.source ?? binding.retry;
          if (!used.has(source)) extra.delete(binding);
        }
      } else extra = undefined;
    }
    if (!callLoop) {
      if (!path) return promotionEvent(trace, !planning ? "unobserved" : counts ? "fewVisits" : "noRows");
      roots = path.selected.map(row => row.pc);
    }
    const chunks = new Map();
    for (const pc of roots) {
      const base = pc & MASK;
      if (chunks.has(base)) continue;
      const region = this.#regions.get(base);
      if (!region || chunks.size === 8) return promotionEvent(trace, "pages");
      chunks.set(base, region);
    }
    const origin = a & MASK;
    const crosses = interior?.votes ?? (counts ? Math.min(counts[0].visits, counts[1].visits) : 0);
    let bid, site;
    if (this.#autoPasses) {
      site=passSite(a,b,chunks,roots,counts?.[0]);
      const prior=lookup(a)?.proposal ?? lookup(b)?.proposal;
      // A wider graph may remove additional boundaries. Charge its
      // actual overlaps only once, after decoding the resulting graph.
      const incumbent=prior && roots.every(pc=>prior.shape.labels.has(pc)) ? prior.gain : 0;
      bid=(this.#passDemand ??= new PassDemand()).choose({
        longMode:this.#longMode,callLoop,internal,path,visits:crosses,interval,
        roots,rows:evidence,depth:this.#baseline.depth?.() ?? 0,incumbent,
        callee:site=>this.#callTarget(site,true),prior:this.#prior(chunks.get(origin),site)});
      if (!bid) return promotionEvent(trace, "passPrice");
    }
    const returns = path ? returnLinks(path.selected) : [];
    const message = this.#regionJob(origin, chunks, roots, returns, "tier3");
    if (callLoop) message.callLoop = true;
    if (bid) {
      message.passPlan=bid.passPlan;
      message.forecast=bid.forecast;
    } else {
      const functions=this.#options.fpFunctions;
      if (!this.#longMode && functions && pulmuFunctionBits(functions,path,callLoop))
        message.fpFunctions=functions;
    }
    const pending = pool && pool.start(a, b, one, two, roots.length, crosses, evidence, roots);
    if (pool && !pending) return promotionEvent(trace, "pending");
    promotionEvent(trace, "pathJob");
    // A second worker can extend the same seed before this reply.
    // Price exactly the votes used to produce this request.
    const branches=bid ? new Map(pending.seed.branches) : undefined;
    if (pairCount) message.pairCount = pairCount;
    if (path) {
      // An installed entry freezes its old Tier 1 counter while the
      // other owner keeps counting. Compare equal observation windows
      // for direction selection only. Never increase visits or extend
      // the admission horizon.
      const [first, second] = counts;
      const trim = first.visits > second.visits && this.#regions.get(b & MASK).entries.get(b) !== two
        ? first : second.visits > first.visits && this.#regions.get(a & MASK).entries.get(a) !== one
        ? second : undefined;
      const profile = this.#packPath(path.selected, roots, trim?.owner, trim && trim.visits / crosses);
      Object.assign(message, profile, {hotPath:true, forecast:bid?.forecast ?? path.forecast});
    }
    if (this.#paths && message.forecast) {
      this.#paths.pathEstimatedMs += message.forecast.costMs;
      this.#paths.pathSavingsMs += message.forecast.savedMs;
    }
    const launched = planning && performance.now();
    // A private job no longer blocks a baseline join. The latter
    // can supply labels that were missing from the earlier request.
    if (!pending) one.joining = two.joining = true;
    ++this.#joinsRequested;
    if (this.#paths) {
      ++this.#paths.pathRequested;
      this.#paths.pathInputs += roots.length;
    }
    const current = pc => pending && !internal ? pathSource(lookup(pc)) : lookup(pc);
    // Only the public head must still be bound for an interior call.
    // Borrowed public labels are checked for both kinds of proposal.
    const live = () => {
      if (current(a) !== one || (!internal && current(b) !== two)) return false;
      if (extra) for (const [entry, pc] of extra) if (lookup(pc) !== entry) return false;
      return true;
    };
    this.#compileRegion(origin, chunks, message, result => {
      if (!live()) {
        promotionEvent(trace, "stale");
        return pool && pool.stale(pending);
      }
      // Only the head changes. All side exits and all pre-existing
      // interior entry points retain their exact baseline bindings.
      const head = BigInt.asUintN(this.#longMode ? 64 : 32, origin + result.starts[0]);
      const begin = (planning || this.#paths) && performance.now();
      let proposal, displaced;
      if (head !== a) promotionEvent(trace, "otherHead");
      const compileMs = result.compileMs ?? result.elapsed;
      const layout = planning || this.#measured ? entryLayout(result.module) : undefined;
      let spent = 0;
      if (counts) {
        // A retained baseline supplies historical votes. Only the
        // live endpoint can report work spent since this request.
        const used = (entry,row) => Number(entry.observer.read(row.index)&0xffffffffn)-row.live;
        const left = used(one,counts[0]), right = used(two,counts[1]);
        spent = internal ? Math.min(left,right) :
          lookup(a)!==one ? right : lookup(b)!==two ? left : Math.min(left,right);
      }
      const delivery=bid && this.#passDemand.delivery(bid,result,spent,launched-beginAnalysis);
      if (bid && !delivery) {
        promotionEvent(trace, "late");
        if (this.#passStats) ++this.#passStats.passLate;
        return;
      }
      if (pending) {
        const shape = pathShape(result.module, roots);
        if (!shape || shape.head !== head || !layout || spent < 0) return;
        const remaining = delivery?.left ?? Math.max(0,Math.min(262144,3*pending.seed.crossings)-spent);
        if (internal && (!remaining || !shape.closed || head !== a || !shape.labels.has(b))) return;
        // One region already owns both endpoints. Give the trial no
        // credit for removing a dispatch and no right to evict peers.
        const independent=result.selection?.applied==="function";
        // Same head, same proved function. Only the slow path differs.
        // A different estimate for a caller cannot justify replacing it.
        if (independent && lookup(head)?.proposal?.selection?.applied==="function") return;
        // The graph returns to the real caller. The path would only
        // reach its compiled continuation after a failed guard.
        const quote = independent ? {shape,ends:new Map(),gain:0,
          active:new Set([lookup(head)?.proposal].filter(Boolean)),a,b} :
          internal ? {ends:new Map(), gain:0} :
          pricePath(shape,lookup,layout,a,b,path?.hit,branches ?? pending.seed.branches,interval);
        const setup = delivery?.setupMs ?? (launched-beginAnalysis + (compileMs ?? path?.forecast.costMs ?? 0) +
          (path?.penalty ?? 0) + (this.#pathDemand?.linkCost() ?? 0.1));
        if (delivery) {
          // Only a proven additional pass earns incremental credit.
          quote.gain+=delivery.extra;
          quote.priced=true;
          if (internal && !(quote.gain*remaining*1e-6>setup+result.wasmBytes*1e-6)) return;
        }
        displaced = internal ? [] : replacePath(quote,remaining,setup,result.wasmBytes);
        if (!displaced) {
          promotionEvent(trace, "replacement");
          if (path) this.#pathDemand.settle(compileMs,0,performance.now()-launched,path.blocks);
          return;
        }
        const source = current(head);
        proposal = {source,shape,a,b,ends:quote.ends,gain:quote.gain,bytes:result.wasmBytes,
          replaced:displaced.length!==0 || source.rejectedPeer!==undefined};
      }
      // An overlapping promotion has just paid for each additional
      // crossing. A second admission based on the two endpoints alone
      // would ignore the work retained inside the promoted entry.
      if (!bid && path && !callLoop && !displaced?.length) {
        const before = one.observer.inputs + one.observer.outputs + two.observer.inputs + two.observer.outputs;
        if (!this.#pathDemand.install(path,before,layout,compileMs,spent)) {
          this.#pathDemand.settle(compileMs,0,performance.now()-launched,path.blocks);
          return;
        }
      }
      if (this.#measured && layout) {
        layout.traceShape = proposal?.shape ?? pathShape(result.module, roots);
        if (proposal && this.#autoPasses)
          layout.quote = {intervalNs:interval,gainNs:proposal.gain,crossings:crosses,
            baseNs:bid.base,expectedExtraNs:bid.extra,expectedLeft:bid.left,...delivery};
      }
      if (proposal && result.selection) proposal.selection=result.selection;
      if (!this.#installJoin(a, b, one, two, chunks, [head], result.module, result.wasmBytes, origin, [], true, layout, proposal)) return;
      if (bid) this.#installedPass(lookup(head),origin,site,bid,result,delivery,performance.now()-begin);
      if (proposal) pool.covered(proposal.ends,proposal.shape.labels);
      // Only after the new body is callable can an overlapping prefix
      // release its private binding. A failed link leaves it intact.
      if (displaced) for (const old of displaced) {
        const pc = old.shape.head, entry = lookup(pc);
        if (pc !== head && entry?.proposal === old)
          this.#restoreBaseline(pc & MASK,this.#regions.get(pc & MASK),pc,entry,true);
      }
      if (bid && !internal && pool.checkCoverage(proposal,lookup,this.#engine.publicCycle) && this.#passStats)
        ++this.#passStats.passWatched;
      ++this.#joinsInstalled;
      this.#joinCompileMs += result.elapsed ?? 0;
      if (path) {
        const now = performance.now();
        this.#pathDemand.settle(result.compileMs ?? result.elapsed, now-begin, now-launched, path.blocks);
      }
      if (this.#paths) {
        ++this.#paths.pathInstalled;
        ++this.#paths.pathOutputs;
        this.#paths.pathCompileMs += result.compileMs ?? result.elapsed ?? 0;
        this.#paths.pathInstallMs += performance.now() - begin;
      }
    }, rejected => {
      if (rejected) promotionEvent(trace, rejected.waitingForLabels ? "labels" :
        rejected.missing?.length ? "missing" : rejected.refusal ??
        (rejected.unsupported ? "unsupported" : "declined"));
      if (pending) {
        const width = this.#longMode ? 64 : 32;
        let missing;
        if (rejected?.missing?.length) {
          if (!live()) {
            pool.stale(pending);
          } else {
            missing = rejected.missing.map(delta => BigInt.asUintN(width,origin+delta));
          }
        }
        pool.finish(pending,missing,rejected?.waitingForLabels);
      } else one.joining = two.joining = false;
      if (bid && rejected) this.#passDemand.delivery(bid,rejected);
      if (path && rejected)
        this.#pathDemand.settle(rejected.elapsed, 0, performance.now()-launched, path.blocks);
    });
  }

  #observeHandoff(owner,from,to) {
    if (owner.handoffs?.get(from) === to) return;
    (owner.handoffs ??= new Map()).set(from,to);
    this.#candidates?.observed(from);
  }

  // A recurrent transfer can keep live values in one set of Wasm
  // locals and skip the dispatch lookup. Compile at a slice boundary.
  #join(a, b, ready) {
    const one = this.#regions.get(a & MASK)?.entries.get(a);
    const two = this.#regions.get(b & MASK)?.entries.get(b);
    // The same early exit can become dominant after installation.
    // Only reconnect an edge that the *same live Tier 1 body* already
    // covered. A borrowed label or a recompiled peer is not evidence.
    if (one?.choice && this.#engine.prefixExit(a&MASK,a,b)) {
      // A changed first arm can miss the CALL, or the CALL can
      // repeatedly target a different function. Restore just this PC.
      if (this.#restoreBaseline(a&MASK,this.#regions.get(a&MASK),a,one)) {
        ++this.#prefixRestored;
        this.#candidates?.observed(a);
      }
      return;
    }
    if (this.#autoPasses && one?.proposal && one.retry &&
        this.#engine.prefixExit(a & MASK, a, b)) {
      const {shape,source} = one.proposal;
      if (two === source && !shape.closed && !shape.labels.has(b) &&
          source.blocks.includes(b) && this.#restoreBaseline(a & MASK, this.#regions.get(a & MASK), a, one)) {
        ++this.#prefixRestored;
        this.#passResult(one,"prefix");
        this.#candidates?.observed(a);
      }
      return;
    }
    if (one?.proposal || two?.proposal || one?.cfgSource || two?.cfgSource) {
      const left = pathSource(one), right = pathSource(two);
      if (!left?.observer || !right?.observer || left===right || left.run===right.run ||
          left.rejectedPeer!==undefined || right.rejectedPeer!==undefined) return;
      // A sampled exit from an inlined block does not describe
      // the original baseline. Prefer two live sources in this
      // slice before borrowing an older observation for a new pair.
      if (one === left) this.#observeHandoff(left,a,b);
      return () => {
        if (left.joining || right.joining) (this.#candidates ??= new PathCandidates()).watch(a,b);
        else this.#singleEntry(a,b,left,right,[...new Set([a,b,...left.blocks,...right.blocks])]);
      };
    }
    const trace = this.#promotionRows?.get(a);
    if (!one?.blocks || !two || one === two)
      return promotionEvent(trace, one === two ? "sameBody" : "missingPeer");
    if (this.#autoPasses && this.#candidates?.reviewCoverage(a,b,
        pc=>this.#regions.get(pc & MASK)?.entries.get(pc),this.#engine.publicCycle) && this.#passStats)
      ++this.#passStats.passReviewed;
    if (one.tier === 1 && one.observer && this.#options.pages?.hotPaths &&
        ((two.tier === 1 && two.blocks) || two.retry))
      this.#observeHandoff(one,a,b);
    if (!two.blocks || one.tier !== two.tier) return promotionEvent(trace, "peerTier");
    const busy = one.joining || two.joining;
    if (busy && !(this.#offload && this.#options.pages?.hotPaths && this.#options.pages.callLoops &&
        one.tier === 1 && one.observer && two.observer && one.run !== two.run)) return;
    if (one.rejectedPeer !== undefined || two.rejectedPeer !== undefined) {
      // Never republish the same losing pair or merge a restored PC
      // into a new Tier 1 body to bypass its cooldown. A new crossing
      // still has to earn a fresh private compilation.
      if (busy || one.rejectedPeer === b || two.rejectedPeer === a || one.run === two.run)
        return promotionEvent(trace, "suppressed");
      return this.#singleEntry(a, b, one, two);
    }
    // Keep measured graphs available for Tier 3 path selection.
    let roots, path;
    const small = one.blocks.length <= 8 || two.blocks.length <= 8;
    // The dispatcher saw the same destination repeatedly. Retain
    // every entry point of both graphs. A PE32 loop can span several
    // pages even when neither side is a short continuation.
    const merge = !small && this.#offload && one.tier === 1 &&
      (this.#options.pages?.hotPaths || (!one.observer && !two.observer)) &&
      (!this.#longMode || ((a & MASK) === (b & MASK) &&
        one.blocks.every(pc => (pc & MASK) === (a & MASK)) &&
        two.blocks.every(pc => (pc & MASK) === (a & MASK))));
    if (small || merge)
      roots = [...new Set([a, b, ...one.blocks, ...two.blocks])];
    // Keep independent cross-page graphs available for path selection.
    // Joining two large bodies can exhaust the baseline's label budget
    // before either side has absorbed its small callees. The hottest
    // handoff would then become invisible to the edge sampler. Still
    // allow small extensions and same-page consolidation.
    const separate = merge && this.#options.pages?.hotPaths && (a & MASK) !== (b & MASK);
    if (!roots || roots.length > 40 || separate) {
      if (this.#samples && one.tier === 1) {
        this.#paths ??= {pathLarge:0, pathRequested:0, pathInstalled:0, pathInputs:0, pathOutputs:0,
          pathEstimatedMs:0, pathSavingsMs:0, pathCompileMs:0, pathInstallMs:0};
        ++this.#paths.pathLarge;
      }
      if (busy) {
        (this.#candidates ??= new PathCandidates()).watch(a,b);
        return;
      }
      path = this.#hotPath(a, b, one, two);
      if (!path) {
        if (!ready || !one.observer || !two.observer)
          return this.#singleEntry(a, b, one, two, roots);
        // Publish the other sampled handoffs from this slice before
        // spending a private compilation on an incomplete prefix.
        ready.push(() => {
          if (one.joining || two.joining) (this.#candidates ??= new PathCandidates()).watch(a,b);
          else this.#singleEntry(a,b,one,two,roots);
        });
        return;
      }
      roots = path.roots;
    }
    if (busy || (merge && !this.#ownsPath(roots, one, two))) return;
    const tier = path ? 3 : one.tier;
    const epoch = this.#space.epoch(), chunks = new Map();
    for (const pc of roots) {
      const base = pc & MASK;
      if (chunks.has(base)) continue;
      const region = this.#regions.get(base);
      if (!region) return;
      if (region.epoch !== epoch) {
        if (!this.#certified(base, region, epoch) || !this.#current(region, epoch)) return;
        this.#validated(base, region, epoch);
      }
      chunks.set(base, region);
    }
    if (this.#offload) {
      if (chunks.size > (merge ? 3 : 8)) return;
      const origin = a & MASK;
      const plan = {blocks:roots};
      this.#regionEdges(plan);
      const message = this.#regionJob(origin, chunks, roots, plan.edges, tier === 1 ? "tier1" : "tier3");
      if (path) {
        const {advice, weights, forecast, starts} = path;
        Object.assign(message, {advice, weights, forecast});
        const width = this.#longMode ? 64 : 32;
        message.installed = [...starts].filter(pc => chunks.has(pc & MASK))
          .map(pc => BigInt.asIntN(width, pc - origin));
        if (this.#paths) {
          ++this.#paths.pathRequested;
          this.#paths.pathInputs += starts.size + roots.length;
          this.#paths.pathOutputs += roots.length;
          this.#paths.pathEstimatedMs += forecast.costMs;
          this.#paths.pathSavingsMs += forecast.savedMs;
        }
      } else if (tier === 3 && this.#joinedReaders) {
        const info = joinedTransfers(roots, chunks, this.#joinedReaders);
        if (info) Object.assign(message, info);
      }
      // A merge is optional. Leave both installed bodies runnable,
      // including their remaining promotion budgets and measurements.
      one.joining = two.joining = true;
      ++this.#joinsRequested;
      if (tier === 1) promotionEvent(trace, "mergeJob");
      this.#compileRegion(origin, chunks, message, result => {
        if (chunks.get(origin).entries.get(a) !== one || chunks.get(b & MASK).entries.get(b) !== two) return;
        if ((path || merge) && !this.#ownsPath(roots, one, two)) return;
        if (tier === 1 && result.compileMs > 0) this.#recordCost(result.compileMs, roots.length);
        const begin = path && performance.now();
        if (!this.#installJoin(a, b, one, two, chunks, roots, result.module, result.wasmBytes, origin, plan.edges, !!path)) return;
        if (path) {
          const ms = performance.now() - begin;
          const elapsed = result.compileMs ?? result.elapsed;
          this.#pathDemand.complete(elapsed, ms, roots.length);
          if (this.#paths) {
            ++this.#paths.pathInstalled;
            this.#paths.pathCompileMs += elapsed ?? 0;
            this.#paths.pathInstallMs += ms;
          }
        }
        ++this.#joinsInstalled;
        this.#joinCompileMs += result.elapsed ?? 0;
      }, () => {
        one.joining = two.joining = false;
        // Also wake subscriptions when a worker declines the merge.
        // Draining runs only after all accepted owners are installed.
        if (tier === 1) this.#candidates?.joined(roots);
      });
      return;
    }
    for (const [base, region] of chunks) if (base !== (a & MASK)) this.#activate(base, region);
    this.#activate(a & MASK, chunks.get(a & MASK));
    const begin = performance.now();
    // Every owner enters this private function with its own base, so
    // use absolute code addresses and never publish it in a page cache.
    const bytes = this.#compiler.compile(roots, this.#maximum, {
      ...this.#options, tier, relocate: false, regroup: true, shared: this.#options.soleThread ? false : this.#options.shared,
    });
    if (!bytes) return;
    const blocks = this.#compiler.blocks();
    if (!roots.every(pc => blocks.includes(pc)) || !blocks.every(pc => chunks.has(pc & MASK))) return;
    const mod = new WebAssembly.Module(bytes);
    if (tier === 1) this.#recordCost(performance.now() - begin, blocks.length);
    this.#installJoin(a, b, one, two, chunks, blocks, mod, bytes.length);
  }

  #installJoin(a, b, one, two, chunks, blocks, mod, size, origin, edges, path = false, layout, proposal, callers, plan, sibling) {
    const tier = path ? 3 : one.tier;
    const installed = this.#options.onInstall && performance.now();
    const entry = path ? {tier, rank:tier, path:true, baselines:new Map()} : {tier, rank:tier, blocks, origin};
    if (proposal) entry.proposal = proposal;
    if (plan)entry.callSite=plan;
    if (callers && this.#options.priceCalls) {
      entry.family=sibling?.family ?? chunks.get(b&MASK).callTargets.get(b);
      const policy=this.#options.directCalls;
      entry.choice=sibling?.choice ?? (adaptivePulmuCall(policy) ? pulmuCallChoice(mod) : {applied:policy});
      if (!entry.choice) return false;
    }
    if (sibling) {
      entry.polls=sibling.polls;
      entry.crossings=sibling.crossings;
    } else if (callers && this.#measured) {
      entry.callGroups=plan ? new Map(plan.roots.map((pc,index)=>[pc,{index}])) : callers;
    }
    const profile = tier === 1 && (this.#graphWork || this.#options.pages?.hotPaths ||
      (chunks.size > 1 && chunks.get(a & MASK).channel?.promote));
    const run = sibling?.run ?? this.#instantiate(mod, origin !== undefined, entry, profile);
    // Retain no live observation owners in the installed group.
    if(callers)delete entry.callGroups;
    if (!run) return false;
    entry.run = run;
    if (!sibling)layout ??= entryLayout(mod);
    if (entry.observer) {
      entry.observer.inputs = layout?.frameInputs ?? 0;
      entry.observer.outputs = layout?.frameOutputs ?? 0;
    }
    if (profile) {
      if (edges) entry.edges = edges;
      else this.#regionEdges(entry);
    }
    if (!path && (one.indirect || two.indirect)) {
      entry.indirect = new Map(one.indirect);
      for (const [base, edges] of two.indirect ?? []) {
        const prior = entry.indirect.get(base);
        entry.indirect.set(base, prior ? Uint32Array.from(new Set([...prior, ...edges])) : edges);
      }
    }
    // Preserve numeric votes only for a watched join. Never hold the
    // retiring Wasm instance or reassign feedback from borrowed PCs.
    const previous = tier === 1 && entry.observer && one.observer && two.observer &&
      this.#candidates?.watches(blocks) ? this.#transferRows(a,b,one,two).rows : undefined;
    const bound = new Map();
    for (const pc of blocks) {
      const base = pc & MASK, region = chunks.get(base);
      const old = proposal ? pathSource(region.entries.get(pc)) : region.entries.get(pc);
      // Another module may own a borrowed continuation or a repair.
      if (callers ? callers.get(pc)?.source!==old : old !== one && old !== two) continue;
      if (previous) {
        const row = previous.get(pc);
        if (row?.owner === old) {
          const {size,visits,branch,target,peer} = row;
          (entry.earlier ??= new Map()).set(pc,{size,visits,branch,target});
          if (peer !== undefined) (entry.handoffs ??= new Map()).set(pc,peer);
        }
      }
      if (!bound.has(base)) {
        for (const [other, snapshot] of chunks) if (other !== base) {
          this.#engine.borrow(base, other);
          (region.dependencies ??= new Map()).set(other, snapshot.code);
        }
        bound.set(base, []);
      }
      bound.get(base).push(Number(pc - base));
      // Preserve the owner and relocation of each recovery point.
      const label = entryLabel(layout, pc, origin ?? base, this.#longMode);
      if (path) {
        if (region.entries.get(pc)?.cfgSource) ++this.#graphStats.cfgUpgraded;
        entry.baselines.set(pc, baselineBinding(old, base));
        // At most one second chance per original entry. Keep no extra
        // code snapshot and never transfer feedback to another CPU.
        if (blocks.length === 1 && this.#options.pages?.hotPaths && !proposal?.replaced &&
            old.tier === 1 && old.observer && old.rejectedPeer === undefined) {
          entry.retry = {blocks:old.blocks, origin:old.origin, observer:old.observer,
            edges:old.edges, polls:old.polls, rejectedPeer:pc === a ? b : a};
        }
        region.failures?.delete(pc);
        if ((region.offers.get(pc)?.tier ?? 0) <= tier) region.offers.delete(pc);
        this.#engine.markRegion(base, pc, run, origin, label, !!entry.polls);
        // Watch only open one-entry paths with a real baseline to
        // restore. Closed loops count many trips per dispatch.
        if (this.#autoPasses && entry.retry && proposal && !proposal.shape.closed &&
            proposal.shape.spine > 1 && proposal.shape.head === pc && old.blocks.length > 1)
          this.#engine.watchPrefix(base, pc, proposal.shape.blocks[0].steps);
        if (entry.choice && callers.get(pc).steps) {
          const {steps,indirect,prefix}=callers.get(pc);
          if(indirect)this.#engine.watchGuard(base,pc,steps,b);
          else if(prefix)this.#engine.watchPrefix(base,pc,steps);
        }
      } else {
        const baseline = old.baselines?.get(pc);
        if (baseline) (entry.baselines ??= new Map()).set(pc, baseline);
        this.#engine.markJoined(base, pc, run, origin ?? base, label, !!entry.polls);
      }
      region.entries.set(pc, entry, false);
      const sample = this.#note(pc, tier, path ? "path" : "joined", run, size, layout);
      if (sample?.body && entry.completions) sample.body.completions = entry.completions;
      if (sample && callers) {
        const {visits,site,size,prefix,bid,spent,sponsor,index,indirect}=callers.get(pc);
        let choice=entry.choice;
        // Only the first physical caller gets a copy. Other sites
        // still invoke the shared leaf with its selected signature.
        if(choice?.inline && !plan && index>0) {
          choice={...choice};
          delete choice.inline;
        }
        sample.callGroup={policy:this.#options.directCalls,target:String(b),site:String(site),size,visits,
          ...(indirect && {indirect:true}),
          ...(callers.get(pc).sharedReturn && {sharedReturn:true}),
          ...(prefix && {via:String(prefix[0]),prefix:prefix.length}),
          ...(bid && {choice,entries:bid.entries,hit:bid.hit,resume:bid.resume,
            spent,expectedNs:bid.extra,...(sponsor && {sponsor})})};
        sample.crossings=entry.crossings?.get(pc);
      }
      if (sample && layout?.traceShape) {
        const {traceShape} = layout;
        // Distinguish different paths published at the same head. Keep
        // the clock on this CPU, including the first call that retires.
        sample.pathTiming = {installedMs:this.#options.sampleClock(), closed:traceShape.closed,
          ...(proposal?.selection && {selection:proposal.selection}),
          ...(layout.quote && {quote:layout.quote}),
          blocks:traceShape.blocks.map(b=>[String(b.pc), b.steps, b.next===undefined ? "" : String(b.next), b.arm])};
      }
    }
    if (this.#options.onInstall) {
      let ms = performance.now() - installed;
      for (const [base, starts] of bound) {
        this.#options.onInstall({ base, starts, tier, ms });
        ms = 0;
      }
    }
    if (!path && (a & MASK) === (b & MASK)) chunks.get(a & MASK).channel?.feedback?.({
      pc:Number(a & 4095n), peer:Number(b & 4095n),
    });
    if (!sibling)this.#options.onCompile?.({ pc: a, base: a & MASK, size, entries: blocks.length });
    return true;
  }

  #recordCost(ms, entries = 1) {
    const cost = BaselineDemand.estimate(ms, entries);
    this.#cost = this.#cost === undefined ? cost : this.#cost * 0.875 + cost * 0.125;
  }

  // A parked CPU releases decoded images. Keep just the predictions
  // internal to this particular body, while all images are still live.
  #regionEdges(entry) {
    if (!this.#offload) return;
    const blocks = new Set(entry.blocks), edges = entry.edges = [];
    for (const base of new Set(entry.blocks.map(pc => pc & MASK))) {
      const n = this.#engine.regionEdges(base);
      for (let i = 0; i < n; i += 2) {
        const to = unsigned(this.#engine.regionEdge(i + 1));
        if (blocks.has(to)) edges.push(unsigned(this.#engine.regionEdge(i)), to);
      }
    }
  }

  // A nomination belongs to one public binding. A stable pair or a
  // call group can win the same PC while this worker is still busy.
  #promoteGraph(pc) {
    const origin = pc & MASK, owner = this.#regions.get(origin);
    const source = owner?.entries.get(pc);
    if (source?.tier !== 1 || !source.blocks || source.bound || source.rank > 1) return;
    const stats = this.#graphStats;
    ++stats.cfgNominated;
    const row = this.#promotionRows?.get(pc);
    promotionEvent(row,"cfgNominated");
    if (source.joining || source.requested || this.#graphsPending >= 4 ||
        (this.#baseline.depth?.() ?? 0) >= 8) {
      ++stats.cfgDeferred;
      this.#engine.deferGraph(pc,this.#graphWork);
      return;
    }
    // Some multi-page baselines already have a proved complete-call
    // fast path. Replacing it with ordinary blocks would lose that work.
    if (source.observer && WebAssembly.Module.customSections(source.observer.module,"pulmu:t1fast").length) {
      ++stats.cfgProtected;
      return;
    }
    const chunks = new Map([[origin,owner]]);
    const roots = [...new Set([pc,...source.blocks])];
    if (roots.length > 128) {
      ++stats.cfgTooWide;
      return;
    }
    for (const start of roots) {
      const base = start & MASK;
      if (chunks.has(base)) continue;
      const other = this.#regions.get(base);
      if (!other || owner.dependencies?.get(base) !== other.code || chunks.size >= 8) {
        ++stats.cfgTooWide;
        return;
      }
      chunks.set(base,other);
    }
    const message = this.#regionJob(origin,chunks,roots,source.edges ?? [],"tier2");
    message.queueTime = true;
    const requestedMs = this.#measured && this.#options.sampleClock();
    ++stats.cfgRequested;
    ++this.#graphsPending;
    promotionEvent(row,"cfgRequested");
    this.#compileRegion(origin,chunks,message,result=>{
      if (owner.entries.get(pc) !== source) {
        ++stats.cfgStale;
        return;
      }
      const begin = performance.now();
      const entry = {tier:2,rank:2,cfgSource:source,
        baselines:new Map([[pc,baselineBinding(source,origin)]])};
      const run = this.#instantiate(result.module,true,entry);
      if (!run) {
        ++stats.cfgInvalid;
        return;
      }
      entry.run = run;
      const layout = entryLayout(result.module);
      owner.failures?.delete(pc);
      owner.entries.set(pc,entry,false);
      // The source remains the exact recovery binding and evidence
      // for Tier 3. Do not publish any of the interior labels.
      this.#engine.markJit(origin,pc,run,0n,2,false,!!this.#options.pages?.hotPaths,
        entryLabel(layout,pc,origin,this.#longMode),!!entry.polls);
      promotionEvent(row,"cfgInstalled");
      const sample = this.#note(pc,2,"cfg",run,result.wasmBytes,layout);
      const {blocks,steps} = result.graph;
      if (sample && this.#measured) sample.graphTiming = {
        requestedMs,installedMs:this.#options.sampleClock(),blocks,steps,
        compileMs:result.compileMs,queueMs:result.queueMs,
      };
      ++stats.cfgInstalled;
      stats.cfgBlocks += blocks;
      stats.cfgSteps += steps;
      stats.cfgBytes += result.wasmBytes ?? 0;
      const ms = performance.now()-begin;
      stats.cfgInstallMs += ms;
      this.#options.onInstall?.({base:origin,tier:2,starts:[Number(pc-origin)],ms});
    },()=>{ --this.#graphsPending; });
  }

  // One private subscription per joined body. Use the triggering page
  // as the relocation anchor and send only relative addresses. The
  // worker never gets a guest frame or a view of mutable guest memory.
  #promoteRegion(pc, owner, entry, forecast, loop) {
    if (entry.requested) return;
    entry.requested = true;
    const origin = pc & MASK, chunks = new Map([[origin, owner]]);
    const roots = [...new Set([pc, ...entry.blocks])];
    // Bound copying and IR expansion for very wide indirect fanout.
    if (roots.length > 128) return;
    for (const start of roots) {
      const base = start & MASK;
      if (chunks.has(base)) continue;
      const other = this.#regions.get(base);
      if (!other || owner.dependencies?.get(base) !== other.code || chunks.size >= 8) return;
      chunks.set(base, other);
    }
    const message = this.#regionJob(origin, chunks, roots, entry.edges ?? [], "tier3");
    const requestedMs = loop && this.#measured ? this.#options.sampleClock() : undefined;
    let bid, site;
    if (loop) {
      if (this.#autoPasses) {
        // An explicit nomination threshold is for focused comparisons.
        // The ordinary policy always prices the observed backedge.
        if (this.#options.promoteAfter===undefined) {
          site=passSite(pc,pc,chunks,roots,loop);
          bid=(this.#passDemand ??= new PassDemand()).choose({
            longMode:this.#longMode,loop,visits:loop.taken,roots,depth:this.#baseline.depth?.() ?? 0,
            prior:this.#prior(owner,site)});
          if (!bid) return;
          forecast=bid.forecast;
          message.passPlan=bid.passPlan;
        } else {
          message.passPlan=pulmuPassRequest({longMode:this.#longMode,loopBody:true,visits:loop.taken});
          if (!message.passPlan) return;
        }
        message.loopBody=true;
      } else message.loopBody = this.#options.loopBodies;
      message.advice = loop.advice;
      message.weights = loop.weights;
    } else if (entry.observer) {
      // Version 2 uses the baseline's original request order. Promotion
      // moves the hot PC to the front and may change the anchor page.
      const order = entry.blocks.map(start => roots.indexOf(start));
      const profile = observedTransfers(entry.observer, order);
      if (profile) Object.assign(message, profile);
    }
    if (forecast) message.forecast=forecast;
    this.#compileRegion(origin, chunks, message, result => {
      if (owner.entries.get(pc) !== entry) return;
      const begin = (bid || this.#options.onInstall) && performance.now();
      let delivery;
      if (bid) {
        const current=singleLoop(entry.observer,Number(pc-origin),true);
        if (!current || current.taken>current.visits) return;
        delivery=this.#passDemand.delivery(bid,result,current.taken-loop.taken);
        if (!delivery) {
          if (this.#passStats) ++this.#passStats.passLate;
          return;
        }
        if (!(delivery.left*delivery.extra*1e-6>delivery.setupMs+result.wasmBytes*1e-6)) return;
      }
      const optimized = {tier:3, rank:3, baselines:new Map()};
      const run = this.#instantiate(result.module, true, optimized);
      if (!run) return;
      optimized.run = run;
      const layout = entryLayout(result.module);
      const installed = new Map();
      for (const start of roots) {
        const base = start & MASK, region = chunks.get(base);
        if (region.entries.get(start) !== entry) continue;
        // An asynchronous join can have a different origin on
        // every page except its anchor. Restore that exact binding.
        optimized.baselines.set(start, baselineBinding(entry, base));
        region.failures?.delete(start);
        region.entries.set(start, optimized, false);
        this.#engine.markRegion(base, start, run, origin,
          entryLabel(layout, start, origin, this.#longMode), !!optimized.polls);
        const sample = this.#note(start, 3, loop?"loop":"region", run, result.wasmBytes, layout);
        if (sample && loop && this.#measured) {
          if (sample.body && optimized.completions) sample.body.completions=optimized.completions;
          sample.pathTiming = {requestedMs,installedMs:this.#options.sampleClock(),closed:true,
            ...(result.selection && {selection:result.selection}),
            ...(delivery && {quote:{expectedLeft:bid.left,expectedExtraNs:bid.extra,...delivery}}),
            visits:loop.visits,taken:loop.taken,costMs:forecast?.costMs,savedMs:forecast?.savedMs,
            compileMs:result.compileMs,queueMs:result.queueMs,blocks:[[String(pc),loop.size,String(pc),0]]};
        }
        if (this.#options.onInstall) {
          if (!installed.has(base)) installed.set(base, []);
          installed.get(base).push(Number(start - base));
        }
      }
      if (bid) this.#installedPass(optimized,origin,site,bid,result,delivery,performance.now()-begin);
      if (this.#options.onInstall) {
        let ms = performance.now() - begin;
        for (const [base, starts] of installed) {
          this.#options.onInstall({base, starts, tier:3, ms});
          ms = 0;
        }
      }
    }, rejected=>{
      if (bid && rejected) this.#passDemand.delivery(bid,rejected);
    });
  }

  #selectionStats() {
    return this.#passStats ??= {
      passRequested:0,passPreferred:0,passResponses:0,passWorkerMs:0,passQueueMs:0,
      passUnsupported:0,passLate:0,passLinked:0,passLinkMs:0,passLinkedWorkerMs:0,
      passFunctionRequested:0,passFunctionResponses:0,passFunctionPrepared:0,passFunctionLinked:0,
      passCallsRequested:0,passCallsResponses:0,passCallsPrepared:0,passCallsLinked:0,passCallsReused:0,
      passCallsWorkerMs:0,passCallsQueueMs:0,passCallsLinkMs:0,passCallsBytes:0,
      passCallsSkipped:0,passCallsLimited:0,passCallsLate:0,
      passFunctionLate:0,passFunctionSuperseded:0,passFunctionWorkerMs:0,passFunctionQueueMs:0,
      passPaid:0,passLosses:0,passReused:0,passReusedLosses:0,passWatched:0,passReviewed:0,
      passOtherEdge:0,passOtherPages:0,passOtherLabels:0,passOtherBias:0};
  }

  #prior(owner,site) {
    const row=priorPass(owner,site,this.#samples && this.#selectionStats());
    // A live vote has no file timestamp. Count exact profile matches
    // at admission, including the cases that generate no worker job.
    if (this.#samples && row?.at!==undefined) {
      const stats=this.#selectionStats();
      ++stats.passReused;
      if (row.reason!=="trial") ++stats.passReusedLosses;
    }
    return row;
  }

  #installedPass(entry,origin,site,bid,result,delivery,linkMs) {
    this.#passDemand.installed(linkMs);
    entry.receipt=passReceipt(origin,site,bid,result,delivery,linkMs);
    if (this.#passStats) {
      ++this.#passStats.passLinked;
      this.#passStats.passLinkMs+=linkMs;
      if (!result.cache) this.#passStats.passLinkedWorkerMs+=result.compileMs ?? result.elapsed ?? 0;
    }
  }

  #passResult(entry,reason,trial) {
    const receipt=entry.receipt;
    if (!receipt) return;
    const row=recordPass(this.#regions.get(receipt.origin),receipt,reason,trial);
    if (row && this.#passStats) {
      if (reason==="trial") {
        if (row.netMs>0) ++this.#passStats.passPaid;
      } else ++this.#passStats.passLosses;
    }
  }

  // A same-tier merge and a promotion both depend on every input
  // page. Leave the subscription live until installation so a queued
  // result can still be cancelled by invalidating any one of them.
  // Both a newly delivered module and another entry on a live module
  // must still refer to the exact code snapshots approved on this CPU.
  #currentChunks(chunks) {
    const epoch=this.#space.epoch();
    for (const [base,region] of chunks) {
      if (this.#regions.get(base)!==region) return false;
      if (region.epoch===epoch) continue;
      if (!this.#certified(base,region,epoch) && !this.#snapshot(base,base,region.code,true)) return false;
      if (!this.#current(region,epoch)) return false;
      this.#validated(base,region,epoch);
    }
    return true;
  }

  #compileRegion(origin, chunks, message, install, settled) {
    // The scheduler already timestamps queued jobs. Ask for the
    // duration only when it can inform the next private nomination.
    const stats=message.passPlan && this.#samples && this.#selectionStats();
    if (stats) {
      ++stats.passRequested;
      // Only the dedicated single-PC request competes with an open
      // path at the same head. A path can also emit a function body.
      if (message.passPlan.budget==="function") ++stats.passFunctionRequested;
      if (message.forecast?.paid) ++stats.passPreferred;
    }
    if (message.passPlan) {
      message.queueTime=true;
      if (this.#measured) message.countPasses=true;
    }
    let ticket, active = true, delivered = false;
    const owner = chunks.get(origin);
    function release(rejected) {
      active = false;
      for (const region of chunks.values()) region.promotions.delete(job);
      settled?.(rejected);
    }
    const job = { cancel() {
      if (!active) return;
      release();
      if (!delivered) ticket?.cancel?.();
    } };
    for (const region of chunks.values()) (region.promotions ??= new Set()).add(job);
    const receive = result => {
      if (!active || delivered) return;
      delivered = true;
      const starts = result?.starts;
      if (stats) {
        ++stats.passResponses;
        if (!result?.cache) stats.passWorkerMs+=result?.compileMs ?? result?.elapsed ?? 0;
        stats.passQueueMs+=result?.queueMs ?? 0;
        if (result?.unsupported) ++stats.passUnsupported;
        if (message.passPlan.budget==="function") {
          ++stats.passFunctionResponses;
          if (!result?.cache) stats.passFunctionWorkerMs+=result?.compileMs ?? result?.elapsed ?? 0;
          stats.passFunctionQueueMs+=result?.queueMs ?? 0;
        }
      }
      if (message.passPlan && result?.module) {
        const selection=pulmuPassResult(result.module,message.passPlan);
        if (!selection) { release({unsupported:true}); return; }
        result={...result,selection};
      }
      if (message.tier === "tier2") {
        const counters = this.#graphStats;
        ++counters.cfgResponses;
        if (!result?.cache) counters.cfgWorkerMs += result?.compileMs ?? result?.elapsed ?? 0;
        counters.cfgQueueMs += result?.queueMs ?? 0;
        const graph = pulmuGraphResult(message,result);
        if (!graph) {
          ++counters.cfgInvalid;
          release(result);
          return;
        }
        result = {...result,graph};
      } else if (!result?.module || (message.directCalls
        ? !validPulmuCallResult(message,result.module,starts)
        : message.callLoop || message.hotPath
        ? starts?.length !== 1 || (starts[0] !== message.entries[0] &&
          (!message.callLoop || starts[0] !== message.entries[1]))
        : !coversRegion(message.entries, starts))) {
        release(result);
        return;
      }
      if (stats && message.passPlan.budget==="function") ++stats.passFunctionPrepared;
      this.#queue(origin, owner, {finish:() => {
        if (!active) return;
        release();
        if (this.#currentChunks(chunks)) install(result);
        else if (message.tier === "tier2") ++this.#graphStats.cfgStale;
      }});
    };
    try { ticket = this.#baseline(message, receive); }
    catch { if (active && !delivered) release(); }
  }

  #baselineAdvice(request, promote) {
    if (this.#graphWork || this.#options.pages?.hotPaths) request.advice = "returns";
    else if (promote) request.advice = true;
    // REP STOSB can spend most of its time inside a single entry, without
    // producing the sampled edges required to request a Tier 3 path.
    if (this.#autoPasses && !this.#longMode) request.byteFills = true;
  }

  #regionJob(origin, chunks, roots, links, tier) {
    const relative = at => BigInt.asIntN(this.#longMode ? 64 : 32, at - origin);
    const entries = roots.map(relative), edges = links.map(relative);
    const windows = [];
    let size = 0;
    for (const [base, {code}] of chunks) {
      windows.push({delta:relative(base), length:code.length});
      size += code.length;
    }
    const request = {tier, entries, windows, edges, atomicEpoch:!!this.#env.epochAddress,
      maximum:this.#maximum, longMode:this.#longMode,
      shared:this.#options.soleThread ? false : this.#options.shared};
    if (tier === "tier1") {
      this.#baselineAdvice(request, chunks.size > 1 && chunks.get(origin).channel?.promote);
      if (this.#measured && !this.#longMode && chunks.size>1 && request.advice)
        request.countPasses=true;
    }
    if (this.#baseline.pageRefs && !this.#options.soleThread) {
      const channels = Array.from(chunks.values(), region => region.channel);
      if (channels.every(channel => channel?.reference)) return {...request, channels};
    }
    const bytes = new Uint8Array(size);
    let offset = 0;
    for (const {code} of chunks.values()) {
      bytes.set(code, offset);
      offset += code.length;
    }
    return {...request, bytes};
  }

  // Reactivate exactly one existing entry at a committed boundary.
  // Retaining the rank suppresses redelivery and promotion oscillation.
  #restoreBaseline(base, region, pc, entry, displaced = false) {
    const baseline = entry.baselines?.get(pc);
    if (!baseline) return false;
    entry.baselines.delete(pc);
    region.failures?.delete(pc);
    const bound = typeof baseline !== "function";
    const run = bound ? baseline.run : baseline;
    const retry = entry.retry;
    region.entries.set(pc, {run, tier:1, rank:entry.rank, bound, ...retry}, false);
    if (bound) this.#engine.markBound(base, pc, run, baseline.origin, baseline.arg, 0n);
    else this.#engine.markJit(base, pc, run, 0n, 1, false, false, 0, !!retry?.polls);
    if (retry) this.#engine.retryPair(base, pc, retry.rejectedPeer);
    this.#note(pc, 1, displaced ? "replaced" : "fallback", run);
    if (entry.cfgSource) ++this.#graphStats.cfgRestored;
    if (!displaced) ++this.#repairs;
    return true;
  }

  // Specialization is still valid along the module's direct edges. Only
  // replace the external link for the repeatedly mismatched PC. A repair
  // is local to this worker and has the old rank to prevent the same
  // shared module from replacing it on the next delivery.
  #recover(base, region, pc, elapsed, split, retry, expression, skipped) {
    const entry = region.entries.get(pc);
    // A deoptimizing Tier 4 update loop can take the same recurrent
    // split as Tier 3. The repair keeps the original installation rank.
    if (!entry || (!split && entry.tier < 2 && !entry.bound)) return;
    // A two-page body already checks both mappings. A later operand
    // fault in an x87 expression only needs precise instruction replay.
    if (entry.splitRepair && split && expression === undefined) return;
    if (retry) ++retry.eligible;
    const failures = expression === undefined
      ? (region.failures ??= new Map()) : (region.x87Failures ??= new Map());
    const failure = expression ?? pc;
    let record = failures.get(failure);
    if (!record) failures.set(failure,record={count:0,ms:0});
    record.count += 1 + skipped;
    record.ms += elapsed;
    if (entry.path) this.#pathDemand?.recover(elapsed);
    if (record.count < 2 || (record.count < this.#warmup &&
        (this.#cost === undefined || record.ms < this.#cost))) return record;
    // The original short baseline can also split. Only reuse it on
    // an assumption failure. A split requires full memory handlers.
    const numeric = expression !== undefined && (expression & MASK) === base;
    if (entry.receipt) this.#passResult(entry,split?"split":"guard",{recoveryMs:record.ms});
    if (entry.tier === 3 && !numeric) region.channel?.feedback?.({pc:Number(pc-base), reason:split?"split":"guard"});
    if (!split && this.#restoreBaseline(base, region, pc, entry)) {
      if (retry) ++retry.restored;
      return;
    }
    this.#activate(base, region);
    // Keep the group intact for a split memory access. An x87 guard
    // only invalidates the invoking entry. Leave unrelated starts in
    // the original module, including their tier and direct edges.
    const starts = split && expression === undefined
      ? [...region.entries.keys()].filter(key => region.entries.get(key) === entry)
      : [pc];
    const begin = performance.now();
    // A failed numeric guard says nothing about other expressions or
    // page crossings. Keep short accesses and exclude the precise resume
    // site, including the first operation after a committed store.
    let hints;
    const splitRepair = split && (!numeric || !!entry.splitRepair);
    if (numeric) {
      this.#engine.rejectX87(expression);
      const count = this.#engine.localEdges(base);
      hints = Array.from({length:count}, (_, i) => this.#engine.baselineHint(i))
        .filter(hint => (hint & (1 << 26)) !== 0);
    }
    this.#compiler.load(region.code, base, this.#longMode);
    const bytes = this.#compiler.compile(starts, this.#maximum, {
      ...this.#options, tier: 1, deopt: numeric && !splitRepair, splitRepair, follow: false, hints,
      shared: this.#options.soleThread ? false : this.#options.shared,
    });
    if (!bytes) return;
    const module = new WebAssembly.Module(bytes);
    const compileMs = performance.now() - begin;
    this.#recordCost(compileMs, starts.length);
    for (const start of starts) region.entries.delete(start);
    this.#install(base, region, { module, starts: starts.map(start => Number(start - base)), tier: 1,
      cache: "repair", compileMs, wasmBytes:bytes.length, splitRepair, deopt:numeric && !splitRepair,
      rank: split && entry.rank === 1 ? undefined : entry.rank });
    if (retry) {
      ++retry.recompiled;
      retry.compileMs += compileMs;
    }
    ++this.#repairs;
  }

  // Only a failed register fact can select a one-shot baseline. Neither
  // a short slice nor a shared segment, memory or x87 precondition is
  // a reason to try the same guard on another entry. Selection happens
  // after the chain released its lease and before any link is updated.
  #resumeBaseline(current, pc, epoch, budget, minimum, stats) {
    const entry = current.entries.get(pc), base = pc & MASK;
    const target = entry?.tier === 1 ? entry.bound ? {
      run:entry.run, origin:this.#engine.boundValue(base,pc,true),
      arg:this.#engine.boundValue(base,pc,false),
    } : baselineBinding(entry, base) : entry?.baselines?.get(pc);
    if (!target) return;
    if (stats) ++stats.available;
    // An unhinted lookup at a genuine public entry is sufficient.
    // The CPU owns one execution mode, adapter, frame ABI and snapshot
    // graph. Only the retained binding may supply a different origin.
    // Always use the conservative poll period when code is mutable.
    const slice = this.#env.epochAddress && budget > 64n ? 64n : budget;
    if (slice < minimum) {
      if (stats) ++stats.short;
      return;
    }
    const f = this.frame;
    // Flat-segment specialization is also used by the baseline.
    if (!this.#longMode && ((f[CODE_SELECTORS] >> 32n) || f[DATA_BASES] ||
        f[DATA_BASES+1] || f[DATA_BASES+2] || f[DATA_BASES+3])) return;
    if (current.closed || current.epoch !== epoch || !this.#current(current, epoch) ||
        current.entries.get(pc) !== entry || this.#space.epoch() !== epoch) return;
    const run = target.run ?? target;
    f[STOP] = f[FAULT] = 0n;
    const n = unsigned(run(this.#frame, target.origin ?? base, epoch, target.arg ?? 0n, slice));
    if (n > slice) throw Error("Baseline exceeded its retry budget");
    if (stats) {
      const body = this.#bodies.get(run);
      const index = this.#samples.findLastIndex(row => row.body === body && row.pc === pc && row.tier === 1);
      if (index < 0) throw Error("Missing baseline trace owner");
      this.#engine.accountBaseline(index, n, Number(f[STOP]));
      ++stats.attempts;
      stats.tier1Retired += Number(n);
      if (!n) ++stats.stalled;
      if (isPageRetry(f[STOP])) ++stats.again;
    }
    if (n === slice && slice < budget && !f[STOP]) f[STOP] = NEXT;
    // A refused entry may not lead immediately back to its owner.
    if (!n && (!f[STOP] || f[STOP] === NEXT)) f[STOP] = DEOPT;
    return n;
  }

  #fetchFault(pc) {
    this.frame[STOP] = BigInt(EXECUTE_FAULT);
    this.frame[FAULT] = pc;
    return false;
  }

  get warmChain() { return this.#linked ? this.#engine.runWarm : undefined; }

  run(budget, advanced, generation) {
    if (budget < 0n || budget >= BUDGET_LIMIT) throw new RangeError("Invalid instruction budget");
    // The native runner can supply a linked prefix. Direct callers
    // can use the same table and epoch check before looking up JS
    // page objects. Leave every partial slice to the normal handback.
    if (advanced === undefined && this.#runSlice && budget && !this.#candidates?.changed &&
        this.#space.epoch === this.#env.version) {
      const state = this.#runSlice(this.#frame, budget);
      if (state === 1) return budget;
      if (state === 2) {
        advanced = unsigned(this.#engine.slicePrefix());
        generation = this.#engine.sliceEpoch();
      }
    }
    return this.#resume(budget,advanced,generation);
  }

  #resume(budget, advanced, generation) {
    if (advanced !== undefined && (advanced < 0n || advanced > budget))
      throw new RangeError("Invalid linked instruction count");
    const installing = this.#pending.size > 0;
    if (installing) {
      const epoch = this.#space.epoch();
      for (const [base, region] of this.#pending) {
        if (this.#regions.get(base) !== region) continue;
        if (region.epoch !== epoch) {
          if (!this.#certified(base, region, epoch) || !this.#current(region, epoch)) continue;
          this.#validated(base, region, epoch);
        }
        this.#upgrade(base, region);
      }
      this.#pending.clear();
      this.#engine.pendingLinks(0);
    }
    const f = this.frame;
    // A native prefix may have used a smaller quantum to stop at a
    // loop header. Its budget stop is complete. Continue at the actual
    // PC under the current lease, including any newly installed code.
    // Other stop reasons still need the precise original exit handler.
    let handback = advanced !== undefined && f[STOP] !== 0n;
    if (!handback || (!budget && isPageRetry(f[STOP]))) f[STOP] = f[FAULT] = 0n;
    let retired = handback ? 0n : advanced ?? 0n;
    let blocked;
    slice: while (retired < budget) {
      const replaced = handback && installing;
      let epoch, n;
      if (handback) {
        // The host already tried the linked prefix. Process even a
        // zero-length guard failure exactly once, at its committed PC.
        handback = false;
        n = advanced;
        epoch = generation;
      } else {
        epoch = this.#space.epoch();
        const pc = f[PC], base = pc & MASK;
        let region = this.#regions.get(base);
        if (!region || epoch !== region.epoch) region = this.#fetch(pc, base, epoch, region);
        if (!region) {
          this.#fetchFault(pc);
          break;
        }
        let entry = region.entries.get(pc) ?? this.#hostBlock(pc, base, region);
        const offer = !entry && region.offers.get(pc);
        // First use of a large Wasm function may compile the whole page
        // synchronously. Let cold DLL calls warm up like local code. On
        // promotion #compile installs the ready module without recompiling.
        if (!entry && (this.#options.tier === 0 || (this.#warmup && (!offer || denseArtifact(offer))))) {
          this.#activate(base, region);
          n = unsigned(this.#engine.runPage(budget - retired, this.#warmup, this.#warmGroups));
          if (f[STOP] === PROMOTE) {
            retired += n;
            const target = f[PC];
            if (!region.entries.has(target) && !this.#compile(target, base, region)) break;
            continue;
          }
          if (f[STOP] === TRUNCATED && region.code.length === 4096) this.#fetchFault(base + 4096n);
        } else {
          if (!entry) {
            if (!this.#compile(pc, base, region)) break;
            entry = region.entries.get(pc);
            // An incompatible cold offer can fall through to an
            // asynchronous baseline. Resume Tier 0 while it compiles.
            if (!entry) continue;
          }
          if (blocked?.pending && blocked.epoch === epoch &&
              this.#regions.get(blocked.pc & MASK)?.entries.get(blocked.pc) === blocked.entry) {
            // Keep all intervening JIT entries, accounting and epoch checks.
            // Only the previously failing entry may revisit Tier 0 here.
            const before = blocked.retry && this.#engine.jitCounter(57);
            n = unsigned(this.#engine.retryChain(budget - retired, epoch, pc, blocked.pc, blocked.pending));
            const visits = this.#engine.retryVisits();
            blocked.pending = 0;
            blocked.visits += visits;
            if (blocked.retry) blocked.retry.retired += Number(this.#engine.jitCounter(57) - before);
            if (visits && blocked.record && f[STOP] !== CODE_CHANGED && this.#space.epoch() === epoch)
              blocked.record.count += visits;
          } else {
            n = unsigned(this.#engine.runChain(this.#frame, budget - retired, epoch, pc));
          }
        }
      }
      retired += n;
      let attempted = false;
      while (isPageRetry(f[STOP])) {
        // Epoch changes and an exhausted quantum take precedence over
        // lookup. The committed PC may no longer have a live region.
        const assumption = f[STOP] === GUARD && f[FAULT] > FACT && f[FAULT] <= FACT + 4096n;
        if (retired > budget) throw Error("Invalid Pulmu deoptimization");
        if (retired === budget || ((this.#env.epochAddress || assumption) && this.#space.epoch() !== epoch)) {
          f[STOP] = f[FAULT] = 0n;
          continue slice;
        }
        // The owner of a register assumption may be a different
        // entry from both the chain head and the committed resume PC.
        const fact = assumption && !attempted && typeof this.#engine.exitEntry === "function";
        const numeric = f[STOP] === X87_GUARD;
        const fallback = f[PC], split = numeric || f[STOP] === SPLIT, guard = f[STOP] !== DEOPT;
        const source = split ? f[FAULT] : fact ? unsigned(this.#engine.exitEntry()) : fallback;
        const at = fallback & MASK, current = this.#regions.get(at);
        if (!current) throw Error("Missing Pulmu deoptimization page");
        if (guard) ++this.#misses;
        else ++this.#shortBudget;
        const retry = this.#retries?.[numeric ? "x87" : split ? "split" : guard ? "guard" : "budget"];
        const begin = (guard || retry) && performance.now();
        let once;
        if (fact) {
          const owner = this.#regions.get(source & MASK);
          if (!replaced && owner?.epoch === epoch && [2,3].includes(owner.entries.get(source)?.tier)) {
            if (retry) {
              ++retry.facts;
              if (source !== fallback) ++retry.redirected;
            }
            if (this.#options.resumeTier1) {
              once = this.#resumeBaseline(current, fallback, epoch, budget-retired, f[FAULT]-FACT, retry);
            }
          }
          if (once === undefined && this.#space.epoch() !== epoch) {
            f[STOP] = f[FAULT] = 0n;
            continue slice;
          }
        }
        if (once === undefined) {
          if (assumption) f[FAULT] = 0n;
          this.#activate(at, current);
        }
        // A guard can follow successful blocks in the same chain.
        // Delay another attempt only if the failing entry itself
        // retired nothing. Never carry a delay past this CPU slice.
        const stalled = !attempted && once === undefined && guard && source === fallback && this.#linked &&
          (!n || this.#engine.emptyEntry(fallback)) && current.entries.get(fallback);
        const repeated = stalled && blocked?.entry === stalled && blocked.pc === fallback &&
          blocked.epoch === epoch && blocked.reason === f[STOP];
        const extra = repeated
          ? Math.min(255, blocked.extra + 1, Math.max(0, this.#warmup - blocked.visits - 1)) : 0;
        if (repeated) {
          ++blocked.visits;
          blocked.extra = extra;
        } else {
          blocked = stalled ? {entry:stalled, pc:fallback, reason:f[STOP], epoch,
            visits:1, extra:0, pending:0, retry, record:undefined} : undefined;
        }
        const resumed = once ?? unsigned(extra
          ? this.#engine.retryBlock(fallback,budget-retired,extra)
          : this.#engine.runPage(budget-retired, guard ? -2 : -1, false));
        const same = f[STOP] === NEXT && f[PC] === fallback;
        const skipped = extra && !same ? this.#engine.retryVisits() : extra;
        if (blocked) {
          blocked.visits += skipped;
          if (!same && f[STOP] === NEXT) blocked.pending = extra - skipped;
        }
        let elapsed;
        if (!attempted && !replaced && guard && resumed && f[STOP] !== CODE_CHANGED && this.#space.epoch() === epoch) {
          const base = source & MASK, owner = this.#regions.get(base);
          if (owner) {
            elapsed = performance.now() - begin;
            const record = this.#recover(base, owner, source, elapsed, split, retry,
              numeric ? fallback : undefined, skipped);
            if (blocked) blocked.record = record;
          }
        }
        if (retry) {
          ++retry.exits;
          retry.retired += Number(resumed);
          retry.retryMs += elapsed ?? (performance.now() - begin);
        }
        retired += resumed;
        n += resumed;
        if (once !== undefined) {
          // A second refusal, even after a store or a jump to another
          // PC, goes directly to Tier 0. Never sample or repair the
          // active Tier 3 as though it executed the baseline's work.
          attempted = true;
          continue;
        }
        if (f[STOP] === TRUNCATED && current.code.length === 4096) this.#fetchFault(at + 4096n);
        break;
      }
      if (f[STOP] === CODE_CHANGED) {
        if (this.#space.epoch() === epoch) this.invalidate();
        f[STOP] = 0n;
      } else if (f[STOP] === NEXT) {
        if (!n) {
          const pc = f[PC], region = this.#regions.get(pc & MASK);
          const tier = region?.entries.get(pc)?.tier ?? 0;
          throw Error("Paged translation did not enter its starting block at 0x" + pc.toString(16)
            + " (tier " + tier + ", epoch " + epoch + "/" + region?.epoch
            + ", budget " + (budget-retired) + ", prefix " + advanced + ")");
        }
      } else break;
    }
    // Apply timing decisions after the last instruction of the slice.
    // Reuse a callable original only when the same PC still owns the
    // measured version. Small timing differences are inconclusive.
    if (this.#timed) for (let i = this.#engine.trialCount(); i; --i) {
      const before = this.#engine.trialCost(1), after = this.#engine.trialCost(0);
      const work = this.#autoPasses ? Number(this.#engine.trialWork()) : 0;
      const pc = unsigned(this.#engine.takeTrial()), base = pc & MASK;
      const region = this.#regions.get(base), entry = region?.entries.get(pc);
      if (entry?.tier !== 3 || !entry.baselines?.has(pc)) continue;
      ++this.#trials;
      const reverted = after > before * 1.25 && this.#restoreBaseline(base, region, pc, entry);
      if (reverted) {
        ++this.#reverted;
        if (entry.path) this.#pathDemand?.recover();
      }
      const sample = this.#samples?.findLast(e => e.pc === pc && e.tier === 3);
      if (sample) {
        sample.trial = {before, after, reverted, ...(work && {work})};
        if (entry.choice && work) sample.trial.savedMs=(before-after)*work*1e-6;
      }
      if (work) this.#passResult(entry,reverted?"slower":"trial",{before,after,work});
      region.channel?.feedback?.({pc:Number(pc-base),before,after,reason:reverted?"slower":"trial"});
      this.#options.onTrial?.({pc, before, after, reverted});
    }
    if (this.#warmGroups) {
      const count = this.#engine.pairCount();
      // A hot two-way edge can nominate both directions in one slice.
      // Avoid a second request even if a worker rejects the first inline.
      const pairs = count > 1 ? new Map() : undefined;
      const ready = pairs && this.#options.pages?.hotPaths ? [] : undefined;
      const direct=count && this.#autoPasses && pulmuCallPolicies.includes(this.#options.directCalls)
        && this.#options.directCalls!=="dispatch" ? new Map() : undefined;
      let borrowed;
      for (let i = count; i; --i) {
        const to = unsigned(this.#engine.takePair());
        const from = unsigned(this.#engine.takePair());
        promotionEvent(this.#promotionRows?.get(to), "incoming");
        if (direct) this.#caller(from,to,this.#regions.get(from&MASK)?.entries.get(from),
          this.#regions.get(to&MASK)?.entries.get(to),direct);
        if (pairs?.get(to) === from) continue;
        pairs?.set(from, to);
        const later = this.#join(from, to, ready);
        if (later) (borrowed ??= []).push(later);
      }
      if (direct) for (const [target,calls] of direct) this.#connect(target,calls);
      if (ready) for (const submit of ready) submit();
      if (this.#candidates?.changed) this.#candidates.refresh(
        pc => this.#regions.get(pc & MASK)?.entries.get(pc),
        (a,b,one,two) => {
          if (!one.joining && !two.joining) this.#singleEntry(a,b,one,two,
            [...new Set([a,b,...one.blocks,...two.blocks])]);
        });
      if (borrowed) for (const submit of borrowed) submit();
    }
    if (this.#linked && this.#options.pages && (this.#loopBodies || this.#options.pages.promotions !== false)) {
      for (let i = this.#engine.hotCount(); i; --i) {
        const pc = unsigned(this.#engine.takeHot());
        const base = pc & MASK, region = this.#regions.get(base);
        const entry = region?.entries.get(pc);
        if (entry?.tier !== 1 || (!entry.loopBody && !region.channel?.promote)) continue;
        const costMs=this.#engine.promotionEstimate(pc,0);
        const forecast=costMs ? {costMs,savedMs:this.#engine.promotionEstimate(pc,1)} : undefined;
        if (entry.loopBody) {
          const loop = singleLoop(entry.observer, Number(pc-base), true);
          if (loop && entry.blocks?.length===1 && entry.blocks[0]===pc)
            this.#promoteRegion(pc, region, entry, forecast, loop);
          continue;
        }
        if (entry.edges) {
          this.#promoteRegion(pc, region, entry, forecast);
          continue;
        }
        let hints;
        if (entry.blocks) {
          // Preserve the observed graph without making every block an
          // independent root. Shared promotions describe one page only.
          const starts = entry.blocks.filter(at => (at & MASK) === base).map(at => Number(at - base));
          const n = this.#engine.localEdges(base);
          const edges = n ? Array.from({length:n}, (_, k) => this.#engine.baselineHint(k)) : entry.indirect?.get(base) ?? [];
          hints = Uint32Array.from([...starts, ...edges]);
        }
        // A preheader can spend its entire slice in a nested loop.
        // Preserve the observed continuation as an independent root,
        // even if discovery later drops an indirect edge to it.
        const resume = f[PC];
        const header = resume !== pc && (resume & MASK) === base &&
          region.entries.get(resume) === entry ? Number(resume-base) : undefined;
        const observed = entry.observer && observedTransfers(entry.observer);
        region.channel.promote(Number(pc - base), hints, forecast, header, observed);
      }
    }
    // Direct Tier 1 -> 3 nominations have first use of the worker pool.
    if (this.#graphWork) for (let i = this.#engine.graphCount(); i; --i) {
      const pc = this.#engine.takeGraph();
      if (pc !== -1n) this.#promoteGraph(unsigned(pc));
    }
    return retired;
  }
}
