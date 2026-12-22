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
