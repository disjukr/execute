import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { crc32, deflateSync } from "node:zlib";

// GDI gives us top-down BGRX. Compare opaque RGB only. Many drivers don't
// store alpha, so the capture also repeats drawing on black and on white.
export function readSurface(directory, name, width, height) {
  const bytes = readFileSync(join(directory, name + "-" + width + "x" + height + ".bgra"));
  if (bytes.length !== width * height * 4) throw new Error("Incomplete surface " + name);
  return { width, height, pixels: new Uint32Array(bytes.buffer, bytes.byteOffset, width * height)
    .map(value => value & 0xffffff) };
}

function chunk(name, data) {
  const buffer = Buffer.alloc(12 + data.length);
  buffer.writeUInt32BE(data.length);
  buffer.write(name, 4);
  data.copy(buffer, 8);
  buffer.writeUInt32BE(crc32(buffer.subarray(4, -4)), 8 + data.length);
  return buffer;
}

export function savePng(path, {width, height, pixels}) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width);
  header.writeUInt32BE(height, 4);
  header[8] = 8;
  header[9] = 2;
  const scanlines = Buffer.alloc(height * (1 + width * 3));
  for (let i = 0; i < pixels.length; i++) {
    const offset = i * 3 + Math.floor(i / width) + 1;
    scanlines.writeUIntBE(pixels[i] & 0xffffff, offset, 3);
  }
  writeFileSync(path, Buffer.concat([Buffer.from("89504e470d0a1a0a", "hex"), chunk("IHDR", header),
    chunk("IDAT", deflateSync(scanlines)), chunk("IEND", Buffer.alloc(0))]));
}

export function sheet(rows, gap = 6) {
  const width = Math.max(...rows.map(row => row.reduce((sum, s) => sum + s.width + gap, gap)));
  const height = rows.reduce((sum, row) => sum + Math.max(...row.map(s => s.height)) + gap, gap);
  const pixels = new Uint32Array(width * height).fill(0xf0f0f0);
  let y = gap;
  for (const row of rows) {
    let x = gap;
    for (const s of row) {
      for (let line = 0; line < s.height; line++) {
        pixels.set(s.pixels.subarray(line * s.width, (line + 1) * s.width), (y + line) * width + x);
      }
      x += gap + s.width;
    }
    y += gap + Math.max(...row.map(s => s.height));
  }
  return {width, height, pixels};
}
