import assert from "node:assert/strict";
import test from "node:test";
import { hasPackagedContent, isPackagedNotepad } from "./windows-host-notepad.mjs";

test("the installed Notepad package uses its own editor checks", () => {
  assert.equal(isPackagedNotepad("C:/Program Files/WindowsApps/Microsoft.WindowsNotepad_11.0_x64__test/Notepad/Notepad.exe"), true);
  assert.equal(isPackagedNotepad("C:\\Windows\\System32\\notepad.exe"), false);
});

test("packaged Notepad waits for content beyond bands, an empty dialog or a caret", () => {
  const width = 285;
  const pixels = new Uint8Array(width * 168);
  pixels.fill(248, width * 41);
  assert.equal(hasPackagedContent(pixels, width), false);
  for (let y = 0; y < 168; ++y) {
    const offset = y * width;
    pixels.fill(y < 130 ? 255 : 242, offset + 18, offset + width);
    if (y >= 65 && y < 80) pixels[offset + 38] = 0;
  }
  assert.equal(hasPackagedContent(pixels, width), false);
  for (let y = 12; y < 22; ++y)
    for (const x of [47, 53, 60, 63, 68]) pixels[y * width + x] = 24;
  assert.equal(hasPackagedContent(pixels, width), true);
});
