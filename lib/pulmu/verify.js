// SPDX-License-Identifier: GPL-2.0-or-later
// Build-only differential execution. No guest imports, host files or
// services are exposed to either implementation of the x86 instruction set.
const image = 0x140002000n, stack = 0x71003000n, teb = 0x73000000n;
const args = [1,2,8,9]; // Windows x64 RCX, RDX, R8, R9.
const KW_EV_FAULT = 2; // kw_emu.h

export function createPulmuVerifier(binary) {
  return createMachine(binary);
}

// Page mappings and access bits outlive a verification. Give an entry
// which made no progress its own machine so a data mapping cannot affect
// another function, another DLL, or the original cold-page tests.
export function verifyPulmuData(binary, {fn,source,body,dataPage}) {
  return createMachine(binary,dataPage)(fn,source,body.wasm);
}

function createMachine(binary,dataPage) {
  const oracle = new WebAssembly.Instance(binary).exports;
  const {memory} = oracle;
  const ptr = oracle.init(), cpu = oracle.cpu();
  const live = oracle.page(image,10), page = oracle.page(stack,6);
  // NtCurrentTeb() follows GS:[0x30]. Give the Win64 TEB its own
  // memory, including the second page containing LastStatusValue.
  const thread = [teb,teb+4096n].map(base => ({
    base, writable:true, bytes:Buffer.alloc(4096), output:Buffer.alloc(4096),
    live:Buffer.from(memory.buffer,Number(oracle.page(base,6)),4096),
  }));
  thread[0].bytes.writeBigUInt64LE(teb,0x30);
  thread[0].bytes.writeBigUInt64LE(0x74000000n,0x60); // ProcessEnvironmentBlock
  const code = Buffer.from(memory.buffer, Number(live), 4096);
  const data = Buffer.from(memory.buffer, Number(page), 4096);
  const state = Buffer.from(memory.buffer, Number(ptr), oracle.regsSize());
  const regs = new BigUint64Array(memory.buffer, Number(ptr), state.length/8);
  const initial = Buffer.from(state);
  const before = Buffer.alloc(state.length), input = Buffer.alloc(data.length);
  const actual = Buffer.alloc(state.length), output = Buffer.alloc(data.length);
  const mark = oracle.markEpoch(), stripes = oracle.stripes(), pair = oracle.pairLock();
  const execPages = new Map([[image,code]]);

  // Give each executable guest page its own backing. A split instruction
  // must check both mappings, even when both ranges share a caller.
  function place(va,source) {
    const parts = [];
    while (source.length) {
      const base = va & ~4095n;
      let block = execPages.get(base);
      if (!block) {
        block = Buffer.from(memory.buffer,Number(oracle.page(base,10)),4096);
        execPages.set(base,block);
      }
      const at = Number(va-base);
      const bytes = block.subarray(at,at+source.length);
      bytes.set(source.subarray(0,bytes.length));
      parts.push({va,bytes});
      source = source.subarray(bytes.length);
      va += BigInt(bytes.length);
    }
    return parts;
  }

  function setup(rip, signature, sample, pages = thread) {
    initial.copy(state);
    data.fill(sample === 1 || sample === 2 ? 0x41 : 0);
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
    // An interior PC may already have a frame and object pointers.
    // Keep small integers in RDX, R8 and R9 for scaled array indices.
    if (sample >= 3)
      for (const i of [0,1,3,5,6,7,12,13,14,15]) regs[i] = stack + BigInt(0x500 + i*0x60);
    // RAX can itself be the index into two callee-saved bases.
    if (sample === 4) {
      regs[0] = 0n;
      regs[6] = 16n;
    }
    regs[4] = stack + 0xc08n;
    data.writeBigUInt64LE(0x140000123n,0xc08);
    regs[16] = rip;
    regs[17] = [0x202n,0xad7n,0x246n,0x206n,0x202n][sample];
    regs[19] = stack;
    regs[20] = teb;
    thread[0].bytes.writeUInt32LE(0x12340000+sample,0x68);
    thread[1].bytes.writeUInt32LE(0xc0000001+sample,0x250);
    for (const {base,bytes,live,writable} of pages) {
      bytes.copy(live);
      oracle.flush(base);
      if (sample !== 1 && (!oracle.probe(base,0) || (writable && !oracle.probe(base,1))))
        throw Error("Missing Pulmu oracle data mapping");
    }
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
    code.fill(0xcc);
    const entry = place(rip,source);
    const targets = callee ? place(rip+BigInt(callee.fn.rva-fn.rva),callee.source) : [];
    const probes = [...entry.slice(1),...targets];
    let cold;
    if (probes.length) {
      env.page = (id,va,len) => {
        if (id !== cpu) throw Error("Wrong Pulmu CPU");
        const part = probes.find(p => p.va === va && BigInt(p.bytes.length) === len);
        if (!part) throw Error("Unexpected Pulmu executable range");
        return cold === part ? 0n : BigInt(part.bytes.byteOffset);
      };
    }
    const {f} = new WebAssembly.Instance(new WebAssembly.Module(wasm), {env}).exports;
    const signature = fn.abi[0]?.parameters;
    const run = budget => Number(f(ptr,cpu,bytes,BigInt(budget),mark,stripes,pair));
    const fail = reason => {
      throw Error("Pulmu differential failure at RVA " + fn.rva + " " + fn.names.join("/") + " (" + reason + ")");
    };
    let extra;
    if (dataPage) {
      // Ask kwemu for the precise address instead of decoding an x86
      // addressing mode a second time. Only retry a real first-op fault.
      setup(rip,signature,0);
      if (oracle.interpret(1) || oracle.event() !== KW_EV_FAULT) return 0;
      const fault = oracle.fault(), base = fault & ~4095n;
      const rva = fault-rip+BigInt(fn.rva);
      if (base === stack || thread.some(p => p.base === base) || execPages.has(base) || rva < 0n || rva > 0xffffffffn) return 0;
      const section = dataPage(Number(rva));
      if (!section) return 0;
      const live = Buffer.from(memory.buffer,Number(oracle.page(base,section.writable ? 6 : 2)),4096);
      extra = {...section,base,live,output:Buffer.alloc(4096)};
    }
    const pages = extra ? [...thread,extra] : thread;
    const unchanged = () => state.equals(before) && data.equals(input) && pages.every(p => p.live.equals(p.bytes));
    let max = 0;
    if (observed) {
      observed.returned = 0;
      observed.steps = [];
      observed.returns = [];
    }
    const budgets = fn.interior ? [512,64,257,512,257] : [512,64,257];
    for (const [sample,budget] of budgets.entries()) {
      setup(rip,signature,sample,pages);
      if (!sample) {
        for (const part of probes) {
          cold = part;
          if (run(budget) !== 0 || !unchanged()) fail("cold code page");
          cold = undefined;
        }
        for (const {bytes} of [entry[0],...probes]) {
          bytes[bytes.length-1] ^= 1;
          if (run(budget) !== -1 || !unchanged()) fail("stale source");
          bytes[bytes.length-1] ^= 1;
        }
      }
      const retired = run(budget);
      if (retired < 0 || retired > budget) fail("budget");
      max = Math.max(max, retired);
      state.copy(actual);
      data.copy(output);
      for (const page of pages) {
        page.live.copy(page.output);
        page.bytes.copy(page.live);
      }
      before.copy(state);
      input.copy(data);
      if (retired && oracle.interpret(retired) !== retired) fail("instruction count");
      for (const page of pages)
        if (!page.live.equals(page.output)) fail("sample " + sample + (page === extra ? ", image data" : ", TEB data"));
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
