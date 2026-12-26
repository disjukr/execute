// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";

// All code and data below belong to a disposable Execute Wasm instance.
// The heap fixture returns 4 if RtlSizeHeap stops returning the actual size.
function sizeThunk(core) {
  const gate = core.heap_service_gate(2);
  const expected = Buffer.alloc(12);
  expected.writeUInt16LE(0xb848);
  expected.writeBigUInt64LE(gate, 2);
  expected.writeUInt16LE(0xe0ff, 10);
  // Follow the loaded AMD64 images directly, including relocated DLLs.
  const read = (va,size=8) => core.gather(va,0n,size);
  const peb = read(core.NtCurrentTeb()+0x60n);
  const head = read(peb+0x18n)+0x10n;
  const seen = new Set();
  for (let entry=read(head);entry!==head;entry=read(entry)) {
    assert(entry && !seen.has(entry));
    seen.add(entry);
    const base = read(entry+0x30n);
    const size = Number(read(entry+0x40n,4));
    for (let rva = 0; rva < size; rva += 4096) {
      const code = core.linearCode(base + BigInt(rva), 4096n);
      if (!code) continue;
      const page = Buffer.from(core.memory.buffer, Number(code), 4096);
      const at = page.indexOf(expected);
      if (at >= 0) return {base, gate, pc:base+BigInt(rva+at), stub:page.subarray(at, at+12)};
    }
  }
  assert.fail("Missing the embedded heap size thunk");
}

export async function checkBuiltinLeaves(run, module, exe) {
  async function execute(mode) {
    const empty = () => {};
    let core, before, probe, expectedPC, priorReturns;
    const execution = {attach(value) {core=value;}, beginMapping:empty, endMapping:empty,
      release:empty, acquire:empty, checkpoint:empty};
    const jit = {hasNotifications:() => false};
    // The first execution slice starts after imports and startup code.
    const timing = {
      bindCycles:empty, pause:empty, elapsed:() => performance.now(),
      resume() {
        if (before !== undefined) return;
        if (mode !== "cold") {
          // Reach a verified call before changing the mapping or its bytes.
          while (!core.builtinLeafCalls()) assert.equal(core.step(), 0);
        }
        before = core.builtinLeafCalls();
        priorReturns = core.pulmuLeafReturns();
        const address = core.pulmuDecodeControl();
        assert.ok(address && !(address & 7n));
        assert.equal(Atomics.load(new BigUint64Array(core.memory.buffer,Number(address),1),0),0n);
        const {base, gate, pc, stub} = sizeThunk(core);
        if (mode === "protect") {
          // Revoke execute access after a verified service has warmed the
          // translation. A stale hit would run the service before faulting.
          probe = core;
          expectedPC = gate & ~4095n;
          // Borrow space from the image name in this disposable instance.
          const packet = core.imageNameVA();
          const original = [0n,8n,16n].map(offset => core.gather(packet,offset,8));
          core.scatter(packet,0n,8,expectedPC);
          core.scatter(packet,8n,8,4096n);
          assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,2,packet+16n),0);
          original.forEach((value,i) => core.scatter(packet,BigInt(i*8),8,value));
        }
        if (mode === "live") {
          // A separate frame in this disposable instance lets us split
          // the thunk at every instruction, independent of scheduling.
          assert.equal(core.pulmuLeafTarget(pc),gate);
          const frame = core.memory.grow(1n) * 65536n;
          const words = new BigUint64Array(core.memory.buffer,Number(frame),128);
          for (const budget of [1n,2n,3n,4n]) {
            words.fill(42n);
            words[16] = pc;
            const expected = words.slice();
            expected[0] = gate;
            expected[16] = budget === 1n ? pc+10n : budget === 2n ? gate : gate+1n;
            expected[124] = budget < 3n ? 0n : 11n;
            assert.equal(core.pulmuLeaf(frame,pc & ~4095n,0n,0n,budget),budget < 3n ? budget : 3n);
            assert.deepEqual(words,expected);
          }
          before = core.builtinLeafCalls();
        }
        if (mode === "unload" || mode === "cold") core.unbindBuiltinLeaves(base);
        if (mode === "stub") stub[2] ^= 1; // target is now the RET
        if (mode === "gate" || mode === "return") {
          const at = core.linearCode(gate, 2n);
          assert.ok(at);
          const pair = new Uint8Array(core.memory.buffer, Number(at), 2);
          assert.deepEqual([...pair], [0xcc, 0xc3]);
          if (mode === "gate") {
            pair[0] = 0x90; // the service no longer fires
          } else {
            // A warm stack and gate translation alone cannot justify a RET.
            probe = core;
            expectedPC = gate+2n;
            pair[1] = 0xcc;
          }
        }
        if (mode !== "live") assert.equal(core.pulmuLeafTarget(pc),0n);
      },
    };
    if (mode === "protect") {
      await assert.rejects(async () => run(module, exe, empty, {execution, jit, timing}), {ntstatus:0xc0000005});
      assert.equal(probe.pc() & ~4095n,expectedPC);
      assert.equal(probe.builtinLeafCalls(),before);
      return;
    }
    if (mode === "return") {
      const status = await run(module, exe, empty, {execution, jit, timing});
      assert.equal(status >>> 0,0x80000003); // STATUS_BREAKPOINT
      assert.equal(probe.pc(),expectedPC);
      return;
    }
    const result = await run(module, exe, empty, {execution, jit, timing});
    const hits = core.builtinLeafCalls();
    const returns = core.pulmuLeafReturns();
    assert.notEqual(before, undefined);
    if (mode === "cold" || mode === "unload") assert.equal(hits, before);
    if (mode === "live") {
      assert.ok(hits > before);
      // The fixture performs four heap operations per iteration.
      assert.ok(returns > priorReturns && returns >= 4n*100000n);
    }
    assert.equal(result, mode === "stub" || mode === "gate" ? 4 : 42, mode);
    return core.threadInstructionCharge();
  }
  const charged = await execute("cold");
  assert.ok(charged > 0n);
  assert.equal(await execute("live"), charged);
  assert.equal(await execute("unload"), charged);
  await execute("stub");
  await execute("gate");
  await execute("protect");
  await execute("return");
}
