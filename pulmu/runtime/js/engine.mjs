// SPDX-License-Identifier: MIT
// Instantiate the prebuilt CPU once per address space, execution mode
// and ownership policy. The environment is also the import object for
// every compiled body. It never contains a second execution engine.
export function bindEngine(module, env, {
  frame = 0n, shared = false, soleThread = false, linked = !!env.version, heat, trace = false, clock, price = false, sample, paths = false, pricePaths = false, confirmPaths = false,
} = {}) {
  // Keep the full boolean trace API. Execution samples count bodies,
  // preserving the lease and leaving memory counters unavailable.
  const mode = trace === "execution" ? 2 : Number(!!trace);
  const engine = new WebAssembly.Instance(module, { env: {
    memory: env.memory, page: env.page,
    sharing: Number(shared), trace: mode, chaining: Number(!!linked),
    sole: Number(!!soleThread && shared === 2 && !!env.tagOffset),
    epochAddress: env.version ? env.epochAddress ?? 0n : 0n, tagOffset: env.tagOffset ?? 0,
    lowPages: shared === 2 && env.tagOffset ? env.lowPages ?? 0n : 0n,
    version: env.version ?? (() => 0n),
    codeCurrent: env.codeCurrent ?? (() => false),
    mappingEpoch: env.mappingEpoch && env.codeCurrent ? env.mappingEpoch : () => 0n,
    heat: heat ?? (() => -1), clock: clock ?? (() => 0), sample: sample ?? (() => 0),
  }}).exports;
  if (mode === 2 && engine.dispatchTraceMode?.value !== 2)
    throw Error("This Pulmu engine does not support execution-only tracing");
  engine.bindFrame(frame);
  engine.configure(!!trace, !!heat, -1);
  engine.timing(!!clock, !!price, !!sample, !!paths, !!pricePaths, !!confirmPaths);
  const { fp, fpMeta, assist, cpuProbe: probe, leaseTags } = engine;
  Object.assign(env, { fp, fpMeta, assist, probe, leaseTags });
  env.lowPages ??= 0n;
  for (let i = 0; i < 10; ++i) env["m" + i] = engine["m" + i];
  if (mode === 1) for (let i = 0; i < 26; ++i) {
    const key = "a" + String.fromCharCode(65 + i);
    env[key] = engine[key];
  }
  return engine;
}

export function keepPage(engine, code, base, epoch, wide, track = false) {
  const ptr = engine.reserveCode(code.length);
  // The reservation can grow the private memory. Acquire its view
  // afterwards and discard it before the next call into the engine.
  new Uint8Array(engine.state.buffer, ptr, code.length).set(code);
  engine.keepPage(base, epoch, wide, track);
}

// Only page-relative evidence goes to an asynchronous compiler. The
// ordered roots and hints belong to one immediately preceding request.
export function baselineProfile(engine, pc, base, bind) {
  const count = engine.baselineProfile(pc, Number(!!bind));
  if (count < 0) return;
  const hints = new Uint32Array(count);
  for (let i = 0; i < count; ++i) hints[i] = engine.baselineHint(i);
  const entries = Array.from({length:engine.rootCount()}, (_, i) =>
    Number(BigInt.asUintN(64, engine.rootPc(i)) - base));
  return { entries, hints };
}
