import assert from "node:assert/strict";
import { test } from "node:test";
import { peResources } from "../browser/pe-resources.ts";
import { executableIcon } from "../browser/executable-icon.ts";

// Use a non-zero provider offset and place the root inside the raw section.
function image(pe32, shared = false) {
  const buffer = new (shared ? SharedArrayBuffer : ArrayBuffer)(0x600);
  const bytes = new Uint8Array(buffer, 0x60, 0x400);
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const word = (p, n) => v.setUint16(p, n, true);
  const dword = (p, n) => v.setUint32(p, n, true);
  const nt = 0x80, opt = nt + 24, dirs = opt + (pe32 ? 96 : 112), section = dirs + 128;
  word(0, 0x5a4d);
  dword(60, nt);
  dword(nt, 0x4550);
  word(nt + 6, 1);
  word(nt + 20, section - opt);
  word(opt, pe32 ? 0x10b : 0x20b);
  dword(dirs - 4, 16);
  dword(dirs + 16, 0x1020);
  dword(dirs + 20, 0x180);
  dword(section + 12, 0x1000);
  dword(section + 16, 0x200);
  dword(section + 20, 0x200);
  const base = 0x220;
  function dir(p, entries) {
    word(base + p + 14, entries.length);
    let i = base + p + 16;
    for (const [id, target] of entries) {
      dword(i, id);
      dword(i + 4, target);
      i += 8;
    }
  }
  dir(0, [[3, 0x80000028], [14, 0x80000060], [24, 0x80000098]]);
  for (const [start, id, length] of [[0x28, 7, 3], [0x60, 2, 20], [0x98, 1, 4]]) {
    dir(start, [[id, 0x80000000 + start + 24]]);
    dir(start + 24, [[1042, start + 48]]);
    const record = base + start + 48;
    dword(record, 0x1100 + start);
    dword(record + 4, length);
  }
  bytes.set([1, 2, 3], 0x328);
  word(0x362, 1);
  word(0x364, 1);
  word(0x372, 7);
  bytes.set([60, 97, 47, 62], 0x398);
  return { bytes, base, word, dword, dirs };
}

for (const pe32 of [true, false]) {
  test((pe32 ? "PE32" : "PE32+") + " resources respect view bounds, IDs and size limits", async () => {
    for (const shared of [false, true]) {
      const { bytes } = image(pe32, shared);
      const resource = peResources(bytes);
      assert.equal(resource(24, 3), undefined);
      assert.equal(resource(24, 1, 3), undefined);
      const manifest = resource(24, 1, 4);
      assert.ok(manifest.buffer instanceof ArrayBuffer);
      assert.equal(new TextDecoder().decode(manifest), "<a/>");
      const icon = executableIcon(bytes);
      assert.equal(icon.type, "image/x-icon");
      assert.equal(icon.size, 25);
      assert.deepEqual([...new Uint8Array(await icon.slice(22).arrayBuffer())], [1, 2, 3]);
    }
  });
}

test("a requested icon frame keeps its own dimensions, colour depth and payload", async () => {
  const {bytes, base, word, dword} = image(false);
  dword(base + 0x60 + 52, 6 + 3 * 14);
  word(0x364, 3);
  for (const [index, size, depth] of [[0, 24, 8], [1, 32, 32], [2, 24, 32]]) {
    const entry = 0x366 + 14 * index;
    bytes[entry] = bytes[entry + 1] = size;
    word(entry + 6, depth);
    word(entry + 12, 7);
  }
  assert.equal(executableIcon(bytes, 1, 24), undefined);
  assert.equal(executableIcon(bytes, 2, 20), undefined);
  const frame = new Uint8Array(await executableIcon(bytes, 2, 24).arrayBuffer());
  assert.deepEqual([...frame.slice(4, 8)], [1, 0, 24, 24]);
  assert.deepEqual([...frame.slice(12)], [32, 0, 3, 0, 0, 0, 22, 0, 0, 0, 1, 2, 3]);
  assert.equal(executableIcon(bytes).size, 6 + 3 * (16 + 3));
});

test("reject truncated tables, wrong entry kinds and resources outside the raw section", () => {
  const { bytes } = image(false);
  for (let n = 0; n < bytes.length; ++n)
    assert.equal(peResources(bytes.subarray(0, n))?.(24, 1), undefined);
  for (const mutate of [
    ({ dirs, dword }) => dword(dirs - 4, 2),
    ({ dirs, dword }) => dword(dirs + 20, 24),
    ({ base, word }) => word(base + 14, 0xffff),
    ({ base, dword }) => dword(base + 36, 0x98),
    ({ base, dword }) => dword(base + 36, 0xffffffff),
    ({ base, dword }) => dword(base + 0x98 + 48, 0x11ff),
    ({ base, dword }) => dword(base + 0x98 + 52, 0xffffffff),
  ]) {
    const input = image(false);
    mutate(input);
    assert.equal(peResources(input.bytes)?.(24, 1), undefined);
  }
});
