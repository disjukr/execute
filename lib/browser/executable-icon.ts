// Reassemble an ICO from the PE's group icon and language-specific icon resources.
export function executableIcon(bytes: Uint8Array) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength),
    u16 = (p: number) => v.getUint16(p, true),
    u32 = (p: number) => v.getUint32(p, true);
  try {
    const nt = u32(60),
      opt = nt + 24;
    if (u32(nt) !== 0x4550) return;
    const dirs = opt + (u16(opt) === 0x20b ? 112 : 96),
      table = opt + u16(nt + 20);
    function offset(rva: number) {
      for (let i = 0; i < u16(nt + 6); i++) {
        const s = table + i * 40,
          delta = rva - u32(s + 12);
        if (delta >= 0 && delta < u32(s + 16)) return u32(s + 20) + delta;
      }
      throw RangeError();
    }
    const base = offset(u32(dirs + 16));
    function entry(dir: number, id?: number) {
      const count = u16(dir + 12) + u16(dir + 14);
      for (let i = 0; i < count; i++) {
        const e = dir + 16 + i * 8;
        if (id === undefined || u32(e) === id)
          return base + (u32(e + 4) & 0x7fffffff);
      }
      throw RangeError();
    }
    function resource(type: number, id?: number) {
      const e = entry(entry(entry(base, type), id)),
        pos = offset(u32(e));
      const length = u32(e + 4);
      if (length > bytes.byteLength - pos) throw RangeError();
      // Blob cannot wrap SharedArrayBuffer views. Copy only the requested
      // resource in that case, retaining the provider's view bounds.
      return bytes.buffer instanceof ArrayBuffer
        ? new Uint8Array(bytes.buffer, bytes.byteOffset + pos, length)
        : new Uint8Array(bytes.subarray(pos, pos + length));
    }
    const group = resource(14),
      g = new DataView(group.buffer, group.byteOffset, group.byteLength);
    const count = g.getUint16(4, true);
    if (!count || 6 + count * 14 > group.length) return;
    const header = new Uint8Array(6 + 16 * count),
      h = new DataView(header.buffer),
      images = [];
    header.set(group.subarray(0, 6));
    let pos = header.length;
    for (let i = 0; i < count; i++) {
      const from = 6 + i * 14,
        to = 6 + i * 16,
        img = resource(3, g.getUint16(from + 12, true));
      header.set(group.subarray(from, from + 8), to);
      h.setUint32(to + 8, img.length, true);
      h.setUint32(to + 12, pos, true);
      images.push(img);
      pos += img.length;
    }
    return new Blob([header, ...images], { type: "image/x-icon" });
  } catch (error) {
    if (!(error instanceof RangeError)) throw error;
  }
}
