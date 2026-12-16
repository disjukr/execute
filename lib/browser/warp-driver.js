// Native DXGI can enumerate the software adapter before loading its UMD.
// Only the guest System32 pair participates, regardless of package identity.
export async function systemWarpVersion(system, key, image, readFile) {
  if (key === system + "d3d10warp.dll") return warpDriverVersion(image);
  if (key === system + "dxgi.dll") return warpDriverVersion(await readFile(system + "d3d10warp.dll"));
}

/** Read the fixed file version of an AMD64 PE DLL exposing the WARP adapter entry. */
export function warpDriverVersion(bytes) {
  if (!ArrayBuffer.isView(bytes) || bytes.BYTES_PER_ELEMENT !== 1 || bytes.length < 64) return;
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = offset => view.getUint16(offset, true);
  const u32 = offset => view.getUint32(offset, true);
  const fits = (offset, size, limit = bytes.length) => offset <= limit && size <= limit - offset;
  const pe = u32(0x3c);
  if (u16(0) !== 0x5a4d || pe < 64 || !fits(pe, 24) ||
      u32(pe) !== 0x4550 || u16(pe + 4) !== 0x8664 ||
      (u16(pe + 22) & 0x2002) !== 0x2002) return;
  const sectionCount = u16(pe + 6), optionalSize = u16(pe + 20);
  const optional = pe + 24, sectionTable = optional + optionalSize;
  if (!sectionCount || sectionCount > 96 || optionalSize < 136 ||
      !fits(optional, optionalSize) || !fits(sectionTable, sectionCount * 40) ||
      u16(optional) !== 0x20b || u32(optional + 108) < 3) return;
  const imageSize = u32(optional + 56), headersSize = u32(optional + 60);
  if (!imageSize || headersSize < sectionTable + sectionCount * 40 ||
      !fits(0, headersSize) || headersSize > imageSize) return;

  const sections = [];
  for (let i = 0; i < sectionCount; ++i) {
    const header = sectionTable + i * 40;
    const rva = u32(header + 12), rawSize = u32(header + 16), raw = u32(header + 20);
    const size = u32(header + 8) || rawSize, span = Math.max(size, rawSize);
    if (rva < headersSize || !fits(rva, span, imageSize) ||
        (rawSize && (raw < headersSize || !fits(raw, rawSize)))) return;
    if (sections.some(section =>
      (span && section.span && rva < section.rva + section.span && section.rva < rva + span) ||
      (rawSize && section.rawSize && raw < section.raw + section.rawSize && section.raw < raw + rawSize))) return;
    sections.push({rva, raw, rawSize, span, size: Math.min(size, rawSize), flags: u32(header + 36)});
  }

  function region(rva, size, executable = false) {
    for (const section of sections) {
      if (rva < section.rva || !fits(rva - section.rva, size, section.size)) continue;
      if (!executable || (section.flags & 0x20000000)) return section.raw + rva - section.rva;
      return;
    }
  }

  const exportRva = u32(optional + 112), exportSize = u32(optional + 116);
  const exports = exportSize >= 40 ? region(exportRva, exportSize) : undefined;
  if (exports === undefined) return;
  const functionCount = u32(exports + 20), nameCount = u32(exports + 24);
  if (!functionCount || !nameCount) return;
  const functions = region(u32(exports + 28), functionCount * 4);
  const names = region(u32(exports + 32), nameCount * 4);
  const ordinals = region(u32(exports + 36), nameCount * 2);
  if (functions === undefined || names === undefined || ordinals === undefined) return;

  const entry = "OpenAdapter10_2";
  let adapterRva;
  for (let i = 0; i < nameCount; ++i) {
    const name = region(u32(names + i * 4), entry.length + 1);
    if (name === undefined || bytes[name + entry.length] !== 0) continue;
    let j = 0;
    while (j < entry.length && bytes[name + j] === entry.charCodeAt(j)) ++j;
    if (j !== entry.length) continue;
    const ordinal = u16(ordinals + i * 2);
    if (ordinal >= functionCount) return;
    adapterRva = u32(functions + ordinal * 4);
    break;
  }
  if (!adapterRva || (adapterRva >= exportRva && adapterRva - exportRva < exportSize) ||
      region(adapterRva, 1, true) === undefined) return;

  const resourceRva = u32(optional + 128), resourceSize = u32(optional + 132);
  const resources = resourceSize >= 16 ? region(resourceRva, resourceSize) : undefined;
  if (resources === undefined) return;

  const visitedDirectories = new Set();
  const visitedData = new Set();

  function* children(relative) {
    if (visitedDirectories.has(relative) || !fits(relative, 16, resourceSize)) return;
    visitedDirectories.add(relative);
    const start = resources + relative;
    const count = u16(start + 12) + u16(start + 14);
    if (!fits(relative + 16, count * 8, resourceSize)) return;
    for (let i = 0; i < count; ++i) {
      const offset = start + 16 + i * 8;
      yield [u32(offset), u32(offset + 4)];
    }
  }

  function fixedVersion(relative) {
    if (visitedData.has(relative) || !fits(relative, 16, resourceSize)) return;
    visitedData.add(relative);
    const dataRva = u32(resources + relative), size = u32(resources + relative + 4);
    const offset = dataRva - resourceRva;
    if (offset < 0 || size < 6 || !fits(offset, size, resourceSize)) return;
    const start = resources + offset;
    const length = u16(start), valueSize = u16(start + 2);
    const key = "VS_VERSION_INFO";
    const valueOffset = Math.ceil((offset + 6 + (key.length + 1) * 2) / 4) * 4 - offset;
    if (length > size || valueSize !== 52 || u16(start + 4) !== 0 ||
        !fits(valueOffset, valueSize, length)) return;
    for (let i = 0; i < key.length; ++i)
      if (u16(start + 6 + i * 2) !== key.charCodeAt(i)) return;
    if (u16(start + 6 + key.length * 2) !== 0) return;
    const fixed = start + valueOffset;
    if (u32(fixed) !== 0xfeef04bd || u32(fixed + 4) !== 0x10000) return;
    return (BigInt(u32(fixed + 8)) << 32n) | BigInt(u32(fixed + 12));
  }

  for (const [type, names] of children(0)) {
    if (type !== 16 || !(names & 0x80000000)) continue;
    for (const [, languages] of children(names & 0x7fffffff)) {
      if (!(languages & 0x80000000)) continue;
      for (const [, data] of children(languages & 0x7fffffff)) {
        if (data & 0x80000000) continue;
        const version = fixedVersion(data);
        if (version !== undefined) return version;
      }
    }
  }
}
