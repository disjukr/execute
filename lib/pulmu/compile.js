// The compiler owns an arena. Copy the emitted module before the next
// prepare() invalidates its slices (and before posting a transferable).
export function compilePulmu(compiler, bytes, offset = 0) {
  if (!Number.isInteger(offset) || offset < 0 || offset >= bytes.length) return null;
  const input = compiler.prepare(bytes.length);
  if (!input) return null;
  new Uint8Array(compiler.memory.buffer, Number(input), bytes.length).set(bytes);
  const result = compiler.compile(offset);
  if (!result) return null;
  return {
    span: compiler.codeSize(),
    prefix: compiler.codePrefix(),
    foldedLoops: compiler.foldedLoops(),
    unrolledLoops: compiler.unrolledLoops(),
    wasm: new Uint8Array(compiler.memory.buffer, Number(result), compiler.resultSize()).slice(),
  };
}

export function compilePulmuTrace(compiler, bytes) {
  const input = compiler.prepare(bytes.length);
  if (!input) return null;
  new Uint8Array(compiler.memory.buffer, Number(input), bytes.length).set(bytes);
  const result = compiler.compileTrace();
  if (!result) return null;
  return new Uint8Array(compiler.memory.buffer, Number(result), compiler.resultSize()).slice();
}

// Image keys are only hints. Check the complete live span after the
// loader has applied relocations, then use the usual per-entry guards.
export async function precompiledPulmu(libraries, {bundled, key, rva, bytes, offset = 0}) {
  if (!bundled) return;
  const record = libraries[key]?.[rva];
  if (!record || offset < 0 || offset + record.source.length > bytes.length ||
      !record.source.every((byte,i) => bytes[offset+i] === byte)) return;
  try {
    record.module ??= WebAssembly.compile(Uint8Array.from(atob(record.wasm), c => c.charCodeAt(0)));
    return {module:await record.module, span:record.source.length, prefix:0, precompiled:true,
      foldedLoops:record.foldedLoops, unrolledLoops:record.unrolledLoops};
  } catch {
    // An unavailable cached module does not disable fresh compilation.
  }
}
