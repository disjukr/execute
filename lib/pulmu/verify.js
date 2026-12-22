// SPDX-License-Identifier: GPL-2.0-or-later
// Build-only differential execution. No guest imports, host files or
// services are exposed to either implementation of the x86 instruction set.
const image = 0x140002000n, stack = 0x71003000n;
const args = [1,2,8,9]; // Windows x64 RCX, RDX, R8, R9.

export function createPulmuVerifier(binary) {
  const oracle = new WebAssembly.Instance(binary).exports;
  const {memory} = oracle;
  const ptr = oracle.init(), cpu = oracle.cpu();
  const live = oracle.page(image,10), page = oracle.page(stack,6);
  const code = Buffer.from(memory.buffer, Number(live), 4096);
  const data = Buffer.from(memory.buffer, Number(page), 4096);
  const state = Buffer.from(memory.buffer, Number(ptr), oracle.regsSize());
  const regs = new BigUint64Array(memory.buffer, Number(ptr), state.length/8);
  const initial = Buffer.from(state);
  const before = Buffer.alloc(state.length), input = Buffer.alloc(data.length);
  const actual = Buffer.alloc(state.length), output = Buffer.alloc(data.length);
  const mark = oracle.markEpoch(), stripes = oracle.stripes(), pair = oracle.pairLock();
  const execPages = new Map([[image,code]]);

  function setup(rip, signature, sample) {
    initial.copy(state);
    data.fill(sample === 0 ? 0 : 0x41);
    if (sample) {
      for (let i=0; i<16; ++i) regs[i] = sample === 1 ? 0n : 0xfedcba9876543210n + BigInt(i);
      for (let i=0; i<16*32; ++i) state[oracle.ymmOffset()+i] = i*37 + sample;
    }
    for (const [index, reg] of args.entries()) {
      const type = signature?.[index];
      const pointer = stack + BigInt(256*(1+index));
      regs[reg] = sample === 0 ? pointer : sample === 1 ? 0n :
        ["ptr","str","wstr"].includes(type) ? pointer : BigInt(17+index);
      data[256*(1+index)+18] = data[256*(1+index)+19] = 0;
    }
    regs[4] = stack + 0xc08n;
    data.writeBigUInt64LE(0x140000123n,0xc08);
    regs[16] = rip;
    regs[17] = [0x202n,0xad7n,0x246n][sample];
    regs[19] = regs[20] = stack; // FS, GS
    oracle.flush(stack);
    if (sample !== 1 && (!oracle.probe(stack,0) || !oracle.probe(stack,1)))
      throw Error("Missing Pulmu oracle stack");
    state.copy(before);
    data.copy(input);
  }

  return function verify(fn, source, wasm, callee, observed) {
    const offset = fn.rva & 4095;
    const rip = image + BigInt(offset), bytes = live + BigInt(offset);
    const env = {memory};
    let target, cold = false;
    if (callee) {
      const addr = rip + BigInt(callee.fn.rva-fn.rva), base = addr & ~4095n;
      if (!execPages.has(base)) {
        const at = oracle.page(base,10);
        execPages.set(base,Buffer.from(memory.buffer,Number(at),4096));
      }
      const start = Number(addr-base);
      target = execPages.get(base).subarray(start,start+callee.source.length);
      env.page = (id, va, len) => {
        if (id !== cpu) throw Error("Wrong Pulmu CPU");
        if (va === rip && len === BigInt(source.length)) return bytes;
        if (va === addr && len === BigInt(target.length)) return cold ? 0n : BigInt(target.byteOffset);
        throw Error("Unexpected Pulmu executable range");
      };
    }
    const {f} = new WebAssembly.Instance(new WebAssembly.Module(wasm), {env}).exports;
    const signature = fn.abi[0]?.parameters;
    const run = budget => Number(f(ptr,cpu,bytes,BigInt(budget),mark,stripes,pair));
    const fail = reason => {
      throw Error("Pulmu differential failure at RVA " + fn.rva + " " + fn.names.join("/") + " (" + reason + ")");
    };
    code.fill(0xcc);
    code.set(source,offset);
    if (callee) target.set(callee.source);
    let max = 0;
    if (observed) {
      observed.returned = 0;
      observed.steps = [];
      observed.returns = [];
    }
    for (const [sample,budget] of [512,64,257].entries()) {
      setup(rip,signature,sample);
      if (!sample) {
        code[offset + source.length - 1] ^= 1;
        if (run(budget) !== -1 || !state.equals(before) || !data.equals(input)) fail("stale source");
        code[offset + source.length - 1] ^= 1;
        if (callee) {
          cold = true;
          if (run(budget) !== 0 || !state.equals(before) || !data.equals(input)) fail("cold callee");
          cold = false;
          target[0] ^= 1;
          if (run(budget) !== -1 || !state.equals(before) || !data.equals(input)) fail("stale callee");
          target[0] ^= 1;
        }
      }
      const retired = run(budget);
      if (retired < 0 || retired > budget) fail("budget");
      max = Math.max(max, retired);
      state.copy(actual);
      data.copy(output);
      before.copy(state);
      input.copy(data);
      if (retired && oracle.interpret(retired) !== retired) fail("instruction count");
      if (!state.equals(actual) || !data.equals(output)) {
        const pos = actual.findIndex((value,i) => value !== state[i]);
        const where = pos < 0 ? "stack+" + output.findIndex((v,i) => v !== data[i]) : "registers+" + pos;
        fail("sample " + sample + ", " + where + " after " + retired + " instructions");
      }
      if (observed) {
        observed.steps.push(retired);
        const returned = callee && retired > fn.instructions && regs[16] === rip + BigInt(source.length);
        observed.returns.push(returned ? retired : 0);
        if (returned) observed.returned = Math.max(observed.returned,retired);
      }
    }
    return max;
  };
}
