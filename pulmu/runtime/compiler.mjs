// SPDX-License-Identifier: MIT

// Each instance owns an immutable snapshot until load() replaces it.
// Guest state and the guest's Memory64 are separate from compiler memory.
export class Compiler {
  #vm;
  constructor(module) {
    this.#vm = new WebAssembly.Instance(module).exports;
  }

  load(bytes, base, longMode = true) {
    const vm = this.#vm;
    vm.begin(bytes.length, 0n, 0);
    for (let i = 0; i < bytes.length; ++i) vm.putCode(i, bytes[i]);
    vm.seal(base, Number(longMode));
  }

  // These Wasm-to-Wasm calls use the same arithmetic as the interpreter.
  get arithmetic() {
    const { fp, fpMeta, assist } = this.#vm;
    return { fp, fpMeta, assist };
  }

  probe(pc) { return this.#vm.probe(pc); }

  // The flat compiler has no imports. A live interpreter is connected
  // explicitly to the same mapping, page callback and lock as its JIT.
  connect(frame, maximum, env, shared, trace = false) {
    const vm = this.#vm;
    if (!vm.connect) return;
    const adapter = new WebAssembly.Module(this.#output(vm.adapter(maximum)));
    const { page, load, store, sync } = new WebAssembly.Instance(adapter, { env }).exports;
    vm.connect(frame, Number(shared), page, load, store, sync, Number(trace));
    return vm;
  }

  blocks() {
    const vm = this.#vm;
    return Array.from({ length: vm.blockCount() }, (_, i) => BigInt.asUintN(64, vm.blockPc(i)));
  }

  discover(entries, installed = []) {
    const vm = this.#vm;
    for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    const count = vm.discover();
    return { starts: this.blocks(), successors: Array.from({length: count},
      (_, i) => BigInt.asUintN(64, vm.successor(i))) };
  }

  compile(entries, maximum, { follow = true, tier = 1, shared = false, paged = false, relocate = false, deopt = false, installed } = {}) {
    const vm = this.#vm;
    if (installed) for (const pc of installed) vm.installed(pc);
    for (const pc of entries) vm.entry(pc);
    if (follow === "observed") vm.observeBranches?.();
    const size = vm.compile(Number(!!follow), maximum, tier, Number(shared), Number(paged), Number(relocate), Number(deopt));
    return size ? this.#output(size) : null;
  }

  #output(size) {
    const vm = this.#vm;
    const bytes = new Uint8Array(size);
    for (let i = 0; i < size; ++i) bytes[i] = vm.output(i);
    return bytes;
  }
}
