import { peResources } from "./pe-resources.ts";

// Reassemble an ICO from the PE's group icon and language-specific icon resources.
export function executableIcon(bytes: Uint8Array, groupId?: number, size?: number) {
  const resource = peResources(bytes);
  if (!resource) return;
  const group = resource(14, groupId);
  if (!group) return;
  try {
    const g = new DataView(group.buffer, group.byteOffset, group.byteLength);
    const total = g.getUint16(4, true);
    if (!total || 6 + total * 14 > group.length) return;
    // A browser decoding a multi-image ICO may pick the largest frame. The
    // small versions of Windows shell icons have their own pixel alignment.
    let start = 6, count = total;
    if (size !== undefined) {
      let depth = -1;
      for (let i = 6; i < 6 + total * 14; i += 14) {
        if ((group[i] || 256) !== size || (group[i + 1] || 256) !== size) continue;
        const bits = g.getUint16(i + 6, true);
        if (bits > depth) { start = i; depth = bits; }
      }
      if (depth < 0) return;
      count = 1;
    }
    const header = new Uint8Array(6 + 16 * count),
      h = new DataView(header.buffer),
      images = [];
    header.set(group.subarray(0, 4));
    h.setUint16(4, count, true);
    let pos = header.length;
    for (let i = 0; i < count; i++) {
      const from = start + i * 14,
        to = 6 + i * 16,
        img = resource(3, g.getUint16(from + 12, true));
      if (!img) return;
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
