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
    const { fp, fpMeta } = this.#vm;
    return { fp, fpMeta };
  }

  probe(pc) { return this.#vm.probe(pc); }

  compile(entries, maximum, { follow = true, tier = 1, shared = false, paged = false } = {}) {
    const vm = this.#vm;
    for (const pc of entries) vm.entry(pc);
    const size = vm.compile(Number(follow), maximum, tier, Number(shared), Number(paged));
    if (!size) return null;
    const bytes = new Uint8Array(size);
    for (let i = 0; i < size; ++i) bytes[i] = vm.output(i);
    return bytes;
  }
}
