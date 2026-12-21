import { strict as assert } from "node:assert";
import { resolve } from "node:path";
import { buttonFrame, edge } from "../../lib/browser/windows-theme.js";
import { readSurface, savePng, sheet } from "./pixels.mjs";

const work = resolve(import.meta.dirname, "../../build/shell-reference");
const reference = resolve(work, "v6");
const span = 2 * edge + 1;
const locate = (position, size) => position < edge ? position : Math.max(edge, position - size + span);
function paint(width, height, frame, background) {
  const pixels = new Uint32Array(width * height);
  for (let y = 0; y < height; ++y) {
    for (let x = 0; x < width; ++x) {
      const sample = frame[locate(y, height) * span + locate(x, width)];
      const alpha = sample >>> 24;
      let value = 0;
      for (const shift of [16, 8, 0]) {
        value |= (Math.round((sample >> shift & 255) * alpha / 255)
          + Math.round(background * (255 - alpha) / 255)) << shift;
      }
      pixels[y * width + x] = value;
    }
  }
  return {width, height, pixels};
}

const rows = [];
for (const dpi of [96, 120, 144, 168, 192]) {
  const w = 80 * dpi / 96, h = 24 * dpi / 96;
  const native = [], model = [];
  let maximum = 0, changed = 0;
  for (let state = 1; state <= 6; state++) {
    const frame = buttonFrame(state);
    for (const [bg, color] of [0, 255, 240].entries()) {
      const actual = paint(w, h, frame, color);
      const expected = readSurface(reference, ["theme", dpi, state, bg].join("-"), w, h);
      if (bg === 2) {
        native.push(expected);
        model.push(actual);
      }
      let count = 0;
      actual.pixels.forEach((value, i) => {
        const other = expected.pixels[i];
        if (value === other) return;
        count++;
        for (const shift of [16, 8, 0]) {
          maximum = Math.max(maximum, Math.abs((value >> shift & 255) - (other >> shift & 255)));
        }
      });
      changed = Math.max(changed, count);
    }
  }
  rows.push(native, model);
  console.log(dpi, { maximum, changed, total: w * h });
  assert.ok(maximum <= 2 && changed <= 28, "Recheck the active visual style and corner coverage");
}
savePng(resolve(work, "comparison.png"), sheet(rows));
