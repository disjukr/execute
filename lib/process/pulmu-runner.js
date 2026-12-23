// SPDX-License-Identifier: MIT
// Inlined alongside PagedCpu in the classic Worker build.
export function createProcessor(module, core, memory, maximum, location, options = {}) {
  const compiler = options.cpuCompiler ?? loadCompiler(module);
  function loadCompiler(module) {
    const [bytes] = WebAssembly.Module.customSections(module, "execute.pulmu");
    if (!bytes) throw Error("Pulmu compiler missing from process module");
    return new WebAssembly.Module(bytes);
  }
  const space = { memory, page: core.pulmuPage, epoch: core.pulmuEpoch, codeVersion: core.pulmuEpoch };
  const instances = new Map();
  return (frame, budget, compat) => {
    const key = !!compat;
    let machine = instances.get(key);
    if (!machine) {
      const lock = new BigUint64Array(memory.buffer, Number(frame), LOCK + 1)[LOCK];
      // Cold setup paths seldom recover the cost of synchronous Wasm
      // compilation. Count entries and promote at a committed boundary.
      machine = new PagedCpu(compiler, { space, frame, maximum, lock, longMode: !compat, tier: 1, warmup: 96, pages: options.jit?.pages });
      instances.set(key, machine);
    } else machine.bindFrame(frame);
    const retired = machine.run(budget);
    const reason = Number(machine.frame[STOP]);
    if (reason >= 1 && reason <= 6) {
      const pc = machine.frame[PC];
      const insn = [];
      for (let i = 0n; i < 15n; ++i) {
        const va = pc + i;
        const page = space.page(va, EXECUTE);
        if (page === -1n) break;
        const byte = new Uint8Array(memory.buffer, Number(page + (va & 4095n)), 1)[0];
        insn.push(byte.toString(16).padStart(2, "0"));
      }
      const label = ["", "outside", "truncated", "too long", "unsupported", "invalid", "unaligned"][reason];
      throw Error("Pulmu " + label + " instruction at " + location(pc) + " [" + insn.join(" ") + "]");
    }
    return retired;
  };
}
