import assert from "node:assert/strict";

// All code and data below belong to a disposable Execute Wasm instance.
// The heap fixture returns 4 if RtlSizeHeap stops returning the actual size.
function sizeThunk(core, images) {
  const gate = core.heap_service_gate(2);
  const expected = Buffer.alloc(12);
  expected.writeUInt16LE(0xb848);
  expected.writeBigUInt64LE(gate, 2);
  expected.writeUInt16LE(0xe0ff, 10);
  for (const {base, size} of images) {
    for (let rva = 0; rva < size; rva += 4096) {
      const code = core.linearCode(base + BigInt(rva), 4096n);
      if (!code) continue;
      const page = Buffer.from(core.memory.buffer, Number(code), 4096);
      const at = page.indexOf(expected);
      if (at >= 0) return {base, gate, stub:page.subarray(at, at+12)};
    }
  }
  assert.fail("Missing the embedded heap size thunk");
}

export async function checkBuiltinLeaves(run, module, exe) {
  async function execute(mode) {
    // Run the shared CPU with a single worker and no dynamic modules.
    const empty = () => {};
    const execution = {attach:empty, beginMapping:empty, endMapping:empty, release:empty,
      acquire:empty, checkpoint:empty};
    const images = [];
    let hits, charged, before;
    const jit = {
      publish:empty, request:empty, retire:empty, hasNotifications:() => false,
      pulmu:{
        image(core, image) { if (!image.main) images.push(image); },
        forget:empty,
        report(core) {
          hits = core.builtinLeafCalls();
          charged = core.threadInstructionCharge();
        },
      },
      install(core) {
        if (before !== undefined) return;
        if (mode !== "cold") {
          // Reach a verified call before changing the mapping or its bytes.
          while (!core.builtinLeafCalls()) assert.equal(core.step(), 0);
        }
        before = core.builtinLeafCalls();
        const {base, gate, stub} = sizeThunk(core, images);
        if (mode === "unload" || mode === "cold") core.unbindBuiltinLeaves(base);
        if (mode === "stub") stub[2] ^= 1; // target is now the RET
        if (mode === "gate") {
          const at = core.linearCode(gate, 2n);
          assert.ok(at);
          const pair = new Uint8Array(core.memory.buffer, Number(at), 2);
          assert.deepEqual([...pair], [0xcc, 0xc3]);
          pair[0] = 0x90; // the service no longer fires
        }
      },
    };
    const result = await run(module, exe, empty, {execution, jit});
    assert.notEqual(before, undefined);
    if (mode === "cold" || mode === "unload") assert.equal(hits, before);
    if (mode === "live") assert.ok(hits > before);
    assert.equal(result, mode === "stub" || mode === "gate" ? 4 : 42, mode);
    return charged;
  }
  const charged = await execute("cold");
  assert.ok(charged > 0n);
  assert.equal(await execute("live"), charged);
  assert.equal(await execute("unload"), charged);
  await execute("stub");
  await execute("gate");
}
