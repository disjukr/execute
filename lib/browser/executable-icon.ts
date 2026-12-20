import { peResources } from "./pe-resources.ts";

// Reassemble an ICO from the PE's group icon and language-specific icon resources.
export function executableIcon(bytes: Uint8Array) {
  const resource = peResources(bytes);
  if (!resource) return;
  const group = resource(14);
  if (!group) return;
  try {
    const g = new DataView(group.buffer, group.byteOffset, group.byteLength);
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
