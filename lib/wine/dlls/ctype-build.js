import { createHash } from "node:crypto";

const sourceSha256 = "962e6c8f1ce4bcb447e6641317937a4e033ecef1ae91c94679ec9725888eb238";
const blockSha256 = "378c6f620493084608f7799938243fcccfdd09d2eff3ff7b27424b16c93b4771";
const sha256 = data => createHash("sha256").update(data).digest("hex");

// See Wine's load_sortdefault_nls and tools/make_unicode dump_sortkey_table.
// None of the sort-key, collation/case mapping, or sort-ID data is returned.
export function extractWineCtype(data) {
  if (data.length < 16 || sha256(data) !== sourceSha256)
    throw Error("Unexpected Wine sortdefault.nls checksum; review the pinned ctype data");
  const start = data.readUInt32LE(8), end = data.readUInt32LE(12);
  if (start < 16 || start % 8 || end % 8 || end > data.length || end - start < 4)
    throw Error("Invalid Wine ctype block offsets");
  const block = data.subarray(start, end);
  if (sha256(block) !== blockSha256) throw Error("Unexpected Wine ctype block checksum");

  const used = block.readUInt16LE(0), indexStart = block.readUInt16LE(2) + 2;
  if (indexStart < 10 || (indexStart - 4) % 6 || used < indexStart + 512 ||
      Math.ceil(used / 8) * 8 !== block.length)
    throw Error("Invalid Wine ctype values or index range");
  const values = block.subarray(4, indexStart);
  const index = block.subarray(indexStart, used);
  const entries = values.length / 6;
  if (entries > 256) throw Error("Wine ctype entries exceed index byte width");
  for (let high = 0; high < 256; ++high) {
    const row = index.readUInt16LE(high * 2);
    if (row < 512 || row % 2 || row + 32 > index.length)
      throw Error("Invalid Wine ctype row address");
    for (let middle = 0; middle < 16; ++middle) {
      const leaf = index.readUInt16LE(row + middle * 2);
      if (leaf < 512 || leaf + 16 > index.length)
        throw Error("Invalid Wine ctype leaf address");
      for (let low = 0; low < 16; ++low)
        if (index[leaf + low] >= entries) throw Error("Invalid Wine ctype entry index");
    }
  }
  return { values, index };
}

export function ctypeArrays({ values, index }) {
  const words = Array.from({length: values.length / 2}, (_, i) => values.readUInt16LE(i * 2));
  // WORD storage supports the upstream aligned WORD loads. Its byte reads
  // legitimately alias the same objects; the final high byte is alignment.
  const offsets = Array.from({length: Math.ceil(index.length / 2)},
      (_, i) => index[i * 2] | ((index[i * 2 + 1] ?? 0) << 8));
  function lines(values) {
    const output = [];
    for (let i = 0; i < values.length; i += 24) output.push(values.slice(i, i + 24).join(","));
    return output.join(",\n");
  }
  return [
    "/* Packed Wine ctype-only data; see dist/licenses/Wine-Ctype. */",
    "static const WORD wine_ctype_values[] = {",
    lines(words),
    "};",
    "static const WORD wine_ctype_index[] = {",
    lines(offsets),
    "};",
    "static const struct { const WORD *ctypes; const BYTE *ctype_idx; } sort =",
    "    {wine_ctype_values, (const BYTE *)wine_ctype_index};",
  ].join("\n");
}
