// SPDX-License-Identifier: MIT

// The sharing mode is part of the page cache key. 0 and 1 are private
// and word-locked pages. Versioned pages use an aligned i64 per stripe.
export const VERSIONED_LOCKS = 2;

// Each instance owns an immutable snapshot until load() replaces it.
// Guest state and the guest's Memory64 are separate from compiler memory.
export class Compiler {
  #vm;
  #next;
  #hooks;
  static #observer;
  static #heat;
  static #clock;
  static #engines = new WeakMap();
  static execution(module) {
    if (!this.#engines.has(module)) {
      const [bytes] = WebAssembly.Module.customSections(module, "pulmu.execution");
      this.#engines.set(module, bytes && new WebAssembly.Module(bytes));
    }
    return this.#engines.get(module);
  }
  constructor(module, execution, space, trace = false) {
    const hooks = this.#hooks = execution && {};
    this.#vm = execution ? new WebAssembly.Instance(execution, {env:{
      memory:space.memory, page:space.page, version:space.codeVersion ?? (()=>0n),
      epochAddress:space.codeVersion ? space.epochAddress ?? 0n : 0n,
      tagOffset:space.tagOffset ?? 0, trace:Number(!!trace),
      heat:(pc,visits,work,limit)=>hooks.heat(pc,visits,work,limit),
      clock:()=>hooks.clock(), sample:()=>hooks.sample(),
    }}).exports : new WebAssembly.Instance(module).exports;
  }

  load(bytes, base, longMode = true, inputHash) {
    const vm = this.#vm;
    vm.beginCode(bytes.length);
    // Keep the compiler independent of the guest's shared Memory64.
    // Transfer four words per call, including for unaligned PE slices.
    let i = 0;
    if (ArrayBuffer.isView(bytes) && bytes.BYTES_PER_ELEMENT === 1 && bytes.length >= 16) {
      const src = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
      for (; i + 16 <= bytes.length; i += 16)
        vm.putWords(i, src.getUint32(i, true), src.getUint32(i+4, true),
          src.getUint32(i+8, true), src.getUint32(i+12, true));
    }
    for (; i < bytes.length; ++i) vm.putCode(i, bytes[i]);
    if (inputHash !== undefined && vm.sealWorker) return vm.sealWorker(base, Number(longMode), inputHash);
    vm.seal(base, Number(longMode));
    return 0;
  }

  // These Wasm-to-Wasm calls use the same arithmetic as the interpreter.
  get arithmetic() {
    const { fp, fpMeta, assist } = this.#vm;
    return { fp, fpMeta, assist };
  }

  probe(pc) { return this.#vm.probe(pc); }

  // WasmGC accepts a typed function reference. Wrap the optional JS
  // observer once per worker, leaving ordinary compiler instances free
  // of timing imports. The two i32 arguments are a stage and a counter.
  measureNext() {
    const timings = {}, metrics = {timings};
    const stages = ["input","discover","prepare","layout","specialize","describe","emit","assemble"];
    const counts = ["nodes","checks","loops","branches","writes","instructions","live","guards","groups","hoisted",
      "pointerLoops","reads","loads","stores","helpers",
      "weightedBlocks","slowBlocks","weightedInstructions","sampledBranches","preferredPaths",
      "mixedBlocks","mixedStack","forwardedLoads","reusedLoads",
      "integerPaths","pathBlocks","pathGuards","pathLoops","inductions",
      "sampledIndirect","twoDestinations","directDispatch","guardedDispatch",
      "backwardDispatch","generalDispatch","frameInputs","frameOutputs","cachedBlocks","cachedGroups",
      "restoredRanges","x87Groups","x87Steps","wasmLocals","indexedLabels",
      "mixedPolicy","mixedCold","mixedShape","mixedBarrier","mixedAddress",
      "mixedExtent","mixedAccess","mixedOverlap","mixedEffect","cachedMixed",
      "sampledLoops","sampledTrips","sustainedLoops",
      "unrolledLoops","unrolledTrips","unrolledDeadWrites","nonCountedLoops",
      "shortLoops","largeLoops","effectLoops","changedCounters","restrictedLoops",
      "arrayLoops","alignedArrays","sampledArrays","skippedArrays","vectorReductions",
      "recordPaths","recordBlocks","recordCalls","deadStores","recordLoops",
      "advisedBlocks","avoidedMixed","avoidedArrays","failedGuards","avoidedPaths"];
    let last;
    if (this.#vm.measureCompile) {
      // (module (import "e" "t" (func (param i32 i32))) (export "t" (func 0)))
      Compiler.#observer ??= new WebAssembly.Module(Uint8Array.of(
        0,97,115,109,1,0,0,0, 1,6,1,96,2,127,127,0,
        2,7,1,1,101,1,116,0,0, 7,5,1,1,116,0,0));
      const { t } = new WebAssembly.Instance(Compiler.#observer, {e:{t(stage, count) {
        if (stage >= stages.length) {
          metrics[counts[stage - stages.length]] = count;
          return;
        }
        const now = performance.now();
        if (stage === 1) metrics.blocks = count;
        timings[stages[stage]] = now - last;
        last = now;
      }}}).exports;
      this.#vm.measureCompile(t);
    }
    last = performance.now();
    return end => {
      timings.output = end - last;
      return metrics;
    };
  }

  // Older adapters take the version callback directly. A missing
  // generation source disables linked execution on both adapters.
  get next() { return this.#next; }

  connectClock(clock, sampling = false) {
    const connect = sampling ? this.#vm.connectSampleClock : this.#vm.connectClock;
    if (!connect) return false;
    if (this.#vm.cpuClock) {
      this.#hooks[sampling ? "sample" : "clock"] = clock;
      connect(sampling ? this.#vm.cpuSample : this.#vm.cpuClock);
      return true;
    }
    // (module (import "e" "t" (func (result f64))) (export "t" (func 0)))
    Compiler.#clock ??= new WebAssembly.Module(Uint8Array.of(
      0,97,115,109,1,0,0,0, 1,5,1,96,0,1,124,
      2,7,1,1,101,1,116,0,0, 7,5,1,1,116,0,0));
    const {t} = new WebAssembly.Instance(Compiler.#clock,{e:{t:clock}}).exports;
    connect(t);
    return true;
  }

  // (i64 pc, i32 visits, i32 work, i32 threshold) -> next local visit.
  // A CPU without a shared page registry has no host callback here.
  connectHeat(charge) {
    if (!this.#vm.connectHeat) return;
    if (this.#vm.cpuHeat) {
      this.#hooks.heat = charge;
      this.#vm.connectHeat(this.#vm.cpuHeat);
      return;
    }
    Compiler.#heat ??= new WebAssembly.Module(Uint8Array.of(
      0,97,115,109,1,0,0,0, 1,9,1,96,4,126,127,127,127,1,127,
      2,7,1,1,101,1,116,0,0, 7,5,1,1,116,0,0));
    const {t} = new WebAssembly.Instance(Compiler.#heat,{e:{t:charge}}).exports;
    this.#vm.connectHeat(t);
  }

  // The flat compiler has no imports. A live interpreter is connected
  // explicitly to the same mapping, page callback and lock as its JIT.
  connect(frame, maximum, env, shared, trace = false, version, soleThread = false, direct = false) {
    const vm = this.#vm;
    if (!vm.connect) return;
    const epoch = version ? env.epochAddress ?? 0n : 0n;
    let adapter;
    if (vm.cpuPage) {
      vm.bindAdapter(epoch,env.tagOffset ?? 0);
      adapter = vm;
    } else {
      // Portable compiler builds and non-versioned embeddings can still
      // request the original self-contained, specialized memory adapter.
      const bytes = this.#output(vm.adapter(maximum, Number(shared === VERSIONED_LOCKS),
        epoch, env.tagOffset ?? 0, Number(trace), Number(soleThread)));
      adapter = new WebAssembly.Instance(new WebAssembly.Module(bytes), {
        env: { ...env, version: version ?? (() => 0n) },
      }).exports;
    }
    const {load,store,sync,restore,save,next,transfer,packed}=adapter;
    const page=adapter.cpuPage ?? adapter.page;
    const move=soleThread && adapter.soleMove || adapter.move;
    this.#next = version && (next ?? version);
    env.probe=adapter.cpuProbe ?? adapter.probe;
    for (let i=0;i<10;i++) if (adapter["m"+i]) env["m"+i]=adapter["m"+i];
    if (trace) for (let i=0;i<20;i++) {
      const name="a"+String.fromCharCode(65+i);
      if (adapter[name]) env[name]=adapter[name];
    }
    vm.connect(frame, Number(!!shared), page, load, store, sync, Number(trace), restore, save,
      Number(shared === VERSIONED_LOCKS), next);
    if (env.codeCurrent) vm.connectCode?.(env.codeCurrent);
    if (env.mappingEpoch && env.codeCurrent) vm.connectMapping?.(env.mappingEpoch);
    if (move) vm.connectMove(move);
    if (transfer && env.tagOffset) vm.connectTransfer(transfer, env.probe);
    if (packed) vm.connectPacked(packed);
    if (direct && vm.f && vm.connectTier0) vm.connectTier0(vm.f);
    return vm;
  }

  blocks() {
    const vm = this.#vm;
    return Array.from({ length: vm.blockCount() }, (_, i) => BigInt.asUintN(64, vm.blockPc(i)));
  }

  // The worker sees offsets into a copy of one immutable fetch window.
  // Never serialize a frame, a guest address or a live code pointer.
  baselineProfile(pc, base, bind) {
    const vm = this.#vm;
    const count = vm.baselineProfile?.(pc, Number(bind)) ?? -1;
    if (count < 0) return;
    const hints = new Uint32Array(count);
    for (let i = 0; i < count; ++i) hints[i] = vm.baselineHint(i);
    return { entries: this.blocks().map(pc => Number(pc - base)), hints };
  }

  discover(entries, installed = []) {
    const vm = this.#vm;
    for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    const count = vm.discover();
    return { starts: this.blocks(), successors: Array.from({length: count},
      (_, i) => BigInt.asUintN(64, vm.successor(i))) };
  }

  // Load the origin last. Its base is the relocation anchor for all
  // emitted code, including calls made through a different page.
  compileRegion(bytes, windows, edges, entries, maximum, { shared, longMode, atomicEpoch, tier = 2, installed }) {
    const vm = this.#vm;
    let end = bytes.length;
    try {
      for (let i = windows.length - 1; i >= 0; --i) {
        const { base, length } = windows[i];
        this.load(bytes.subarray(end - length, end), base, longMode);
        vm.regionPage(Number(!!atomicEpoch));
        end -= length;
      }
      for (let i = 0; i < edges.length; i += 2) vm.regionJump(edges[i], edges[i+1]);
      return this.compile(entries, maximum, { tier, shared, paged: true, relocate: true, deopt: true, installed });
    } finally {
      vm.clearRegion();
    }
  }

  compile(entries, maximum, { follow = true, tier = 1, shared = false, paged = false, relocate = false,
    deopt = false, privateMemory = false, installed, hints, weights, advice, across = false, regroup = false,
    bindTemplates = false, planRegion = false } = {}) {
    const vm = this.#vm;
    if (hints) for (const hint of hints) vm.applyBaselineHint(hint);
    if (weights && vm.applyWeight) for (const weight of weights) vm.applyWeight(weight);
    if (vm.applyAdvice) {
      if (tier === 1 && advice === true) vm.applyAdvice(0);
      else if (tier === 2 && advice instanceof Uint32Array && advice.length <= 128)
        for (const word of advice) vm.applyAdvice(word);
    }
    if (installed) for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    if (follow === "observed") vm.observeBranches?.(Number(across && paged && tier <= 2), Number(regroup));
    const size = vm.compile(Number(!!follow), maximum, tier, Number(shared), Number(paged), Number(relocate),
      Number(deopt), Number(privateMemory), Number(bindTemplates), Number(planRegion));
    if (planRegion && size === 0 && vm.blockCount()) return { planned:true };
    // Only a live Tier 1 caller can opt in to a batch of private
    // bindings. A zero-length body refers to an existing instance.
    if (size < 0) {
      const templates = [];
      let length = 0;
      for (let i = 0; i < -size; ++i) {
        const n = vm.templateCode(i);
        length += n;
        const pcs = Array.from({ length: vm.templateCount(i) }, (_, k) => BigInt.asUintN(64, vm.templatePc(i, k)));
        templates.push({ key: vm.templateId(i), pcs, bytes: n ? this.#output(n) : null });
      }
      return { templates, length };
    }
    return size ? this.#output(size) : null;
  }

  #output(size) {
    const vm = this.#vm;
    const bytes = new Uint8Array(size);
    const view = new DataView(bytes.buffer);
    let i = 0;
    for (; i + 4 <= size; i += 4) view.setUint32(i, vm.outputWord(i), true);
    for (; i < size; ++i) bytes[i] = vm.output(i);
    return bytes;
  }
}
