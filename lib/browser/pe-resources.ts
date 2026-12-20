// Locate an on-disk PE resource by type, ID and the first available language.
// Directory entries use offsets from the resource root. Payloads use RVAs.
export function peResources(bytes: Uint8Array) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = (p: number) => v.getUint16(p, true);
  const u32 = (p: number) => v.getUint32(p, true);
  if (bytes.length < 64 || u16(0) !== 0x5a4d) return;
  const nt = u32(60), opt = nt + 24;
  if (nt < 64 || opt + 2 > bytes.length || u32(nt) !== 0x4550) return;
  const count = u16(nt + 6), table = opt + u16(nt + 20);
  const magic = u16(opt);
  if ((magic !== 0x10b && magic !== 0x20b) || count > 96 || table + count * 40 > bytes.length) return;
  const dirs = opt + (magic === 0x20b ? 112 : 96);
  if (dirs + 24 > table || u32(dirs - 4) < 3) return;
  function offset(rva: number, size: number) {
    for (let i = 0; i < count; i++) {
      const s = table + 40 * i, delta = rva - u32(s + 12);
      const raw = u32(s + 20), length = u32(s + 16);
      if (delta >= 0 && delta + size <= length && raw >= table + count * 40 &&
          raw + length <= bytes.length) return raw + delta;
    }
  }
  const size = u32(dirs + 20);
  const base = offset(u32(dirs + 16), size);
  if (base === undefined || size < 16) return;
  const entry = (dir: number, directory: boolean, id?: number) => {
    if (dir + 16 > size) return;
    const address = base + dir;
    const n = u16(address + 12) + u16(address + 14);
    if (dir + 16 + n * 8 > size) return;
    for (let i = 0; i < n; ++i) {
      const e = address + 16 + i * 8;
      if (id !== undefined && u32(e) !== id) continue;
      const target = u32(e + 4);
      if (Boolean(target & 0x80000000) === directory) return target & 0x7fffffff;
    }
  };
  return (type: number, id?: number, maxLength = Infinity) => {
    const names = entry(0, true, type);
    if (names === undefined) return;
    const languages = entry(names, true, id);
    if (languages === undefined) return;
    const leaf = entry(languages, false);
    if (leaf === undefined || leaf + 16 > size) return;
    const length = u32(base + leaf + 4);
    if (!length || length > maxLength) return;
    const pos = offset(u32(base + leaf), length);
    if (pos === undefined) return;
    // Blob and TextDecoder require non-shared input. Keep the bounds of
    // the provider's view and copy only the resource on shared memory.
    return bytes.buffer instanceof ArrayBuffer
      ? new Uint8Array(bytes.buffer, bytes.byteOffset + pos, length)
      : new Uint8Array(bytes.subarray(pos, pos + length));
  };
}
