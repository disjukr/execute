export function isI386(bytes) {
  if (bytes.length<64) return false;
  const pe=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const nt=pe.getUint32(60,true);
  return nt+26<=bytes.length && pe.getUint16(nt+4,true)===0x14c;
}

// A fast, relocation-independent profile key, never used to authenticate
// a translation. Include executable section samples for images whose
// linker zeroes both the timestamp and the PE checksum.
export function pulmuImageKey(bytes) {
  if (!bytes || bytes.length < 64) return null;
  const pe = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = p => pe.getUint16(p, true), u32 = p => pe.getUint32(p, true);
  const nt = u32(60), opt = nt + 24;
  if (u16(0) !== 0x5a4d || opt + 112 > bytes.length || u32(nt) !== 0x4550 ||
      u16(nt + 4) !== 0x8664 || u16(opt) !== 0x20b) return null;
  const table = opt + u16(nt + 20), end = table + 40*u16(nt + 6);
  if (end > bytes.length) return null;
  let hash = 2166136261;
  for (let p = table; p < end; p += 40) {
    if (!(u32(p + 36) & 0x20000000)) continue;
    const at = u32(p + 20), length = u32(p + 16);
    if (at + length > bytes.length) continue;
    for (let i = 0; i < Math.min(64,length); ++i) {
      hash = Math.imul(hash ^ bytes[at + i], 16777619);
      hash = Math.imul(hash ^ bytes[at + length - 1 - i], 16777619);
    }
  }
  return [u32(nt + 8), u32(opt + 56), u32(opt + 16), u32(opt + 64), hash >>> 0].join("-");
}
