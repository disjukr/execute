// SPDX-License-Identifier: MIT
// The database is local to the trusted Execute origin. The digest catches
// stale or damaged entries, including metadata and changes to the actual
// instructions. It is not authentication against other scripts on that
// origin. Cache position-independent functions and image-relative traces.
function pulmuRecordTier({tier = "tier1",variant}) {
  return tier === "trace" && variant ? "trace:"+variant : tier;
}

async function pulmuDigest(record, source) {
  const {build, image, rva, tier, span, prefix, foldedLoops, unrolledLoops, wasm} = record;
  const header = new TextEncoder().encode(JSON.stringify([
    build, image, rva, tier, span, prefix, foldedLoops, unrolledLoops, record.opportunities, record.entryCharge,
    record.layout?.length, record.layout?.delta, record.returnRva, record.callEnd, record.images, record.forward,
  ]));
  const bytes = new Uint8Array(header.length + source.length + wasm.length);
  bytes.set(header);
  bytes.set(source, header.length);
  bytes.set(wasm, header.length + source.length);
  return new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
}

export async function packPulmu(build, image, rva, artifact) {
  try {
    const {wasm, tier, source, span, prefix, foldedLoops, unrolledLoops} = artifact;
    const record = {build, image, rva, tier:pulmuRecordTier(artifact), span, prefix, foldedLoops, unrolledLoops, wasm,
      opportunities:artifact.opportunities ?? 0, entryCharge:artifact.entryCharge ?? 0, layout:artifact.layout, callEnd:artifact.callEnd ?? 0,
      ...(artifact.returnRva !== undefined && {returnRva:artifact.returnRva}),
      ...(tier === "trace" && {images:artifact.images ?? [],forward:!!artifact.forward})};
    record.digest = await pulmuDigest(record, source);
    return record;
  } catch {
    // Storage and Web Crypto are optional. Keep the launch hints.
  }
}

export async function restorePulmu(build, request, record) {
  const {key, rva, tier = "tier1", bytes, offset = 0, layout, end, images = [], forward} = request;
  if (!record || record.build !== build || record.image !== key || record.rva !== rva || record.tier !== pulmuRecordTier(request)) return;
  if (layout?.length !== record.layout?.length || layout?.delta !== record.layout?.delta) return;
  const {wasm, span, prefix, digest, foldedLoops, unrolledLoops, opportunities, entryCharge, callEnd} = record;
  const trace = tier === "trace";
  const page = trace || span - prefix > 4096 - (rva & 4095);
  if (trace && (prefix || offset || bytes.length !== span ||
      record.forward !== !!forward || !Array.isArray(record.images) || record.images.length !== images.length ||
      !images.every((image,i) => image === record.images[i]) ||
      record.returnRva !== (end === undefined ? undefined : Number(end)))) return;
  const at = offset - prefix;
  if (!(digest instanceof Uint8Array) || digest.length !== 32 || !(wasm instanceof Uint8Array) ||
      ![prefix, span, offset, foldedLoops, unrolledLoops, opportunities, entryCharge, callEnd].every(n => Number.isSafeInteger(n) && n >= 0) ||
      callEnd > span || span <= prefix || span > 4096 || at < 0 || at + span > bytes.length) return;
  try {
    const expected = await pulmuDigest(record, bytes.subarray(at, at + span));
    if (!expected.every((byte,i) => byte === digest[i])) return;
    const start = performance.now();
    const module = await WebAssembly.compile(wasm);
    const browserMs = performance.now() - start;
    const imports = WebAssembly.Module.imports(module), exports = WebAssembly.Module.exports(module);
    if (imports.length !== (trace ? 2+images.length : page ? 2 : 1) || imports[0].kind !== "memory" || imports[0].module !== "env" ||
        (page && (imports[1].kind !== "function" || imports[1].module !== "env" || imports[1].name !== "page")) ||
        (trace && !imports.slice(2).every((g,i) => g.kind === "global" && g.module === "env" && g.name === String(i+1))) ||
        imports[0].name !== "memory" || exports.length !== 1 ||
        exports[0].name !== "f" || exports[0].kind !== "function") return;
    return {module, tier, span, prefix, foldedLoops, unrolledLoops, opportunities, entryCharge, callEnd, layout,
      wasmBytes:wasm.length, cache:"disk", browserMs};
  } catch {
    // A corrupt or incompatible binary is a cache miss, not a failed job.
  }
}
