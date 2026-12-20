import assert from "node:assert/strict";
import { guestApiSet } from "../browser/api-set-schema.js";
import { buildApiSetSchema } from "../wine/ntdll/api-set-build.js";

const schema = buildApiSetSchema([
  "apiset ext-ms-win-gdi-dc-create-l1-1-1 = gdi32full.dll other.exe:alternate.dll",
  "apiset ext-ms-win-gdi-draw-l1-1-0 = gdi32full.dll",
  "apiset ext-ms-win-gdi-gdiplus-l1-1-0 = gdiplus.dll",
  "apiset ext-ms-win-gdi-empty-l1-1-0 = ",
  "apiset ext-ms-win-usp10-l1-1-0 = gdi32full.dll other.exe:alternate.dll",
  "apiset ext-ms-win-usp10-l1-2-0 = gdi32full.dll",
  "apiset ext-ms-unrelated-l1-1-0 = gdi32full.dll",
].join("\n"));

const original = Buffer.from(schema);
const mapped = Buffer.from(guestApiSet(schema));
assert.deepEqual(schema, original);
const u32 = i => mapped.readUInt32LE(i);
const string = i => mapped.toString("utf16le", u32(i), u32(i) + u32(i+4));
const hosts = {};
for (let i = 0; i < u32(12); ++i) {
  const entry = u32(16) + i * 24;
  const table = hosts[string(entry + 4)] = {};
  for (let j = 0; j < u32(entry + 20); ++j) {
    const value = u32(entry + 16) + j * 20;
    table[string(value + 4)] = string(value + 12);
  }
}
assert.deepEqual(hosts["ext-ms-win-gdi-dc-create-l1-1-1"], {"":"gdi32.dll", "other.exe":"alternate.dll"});
assert.equal(hosts["ext-ms-win-gdi-draw-l1-1-0"][""], "gdi32.dll");
assert.equal(hosts["ext-ms-win-gdi-gdiplus-l1-1-0"][""], "gdiplus.dll");
assert.ok(!hosts["ext-ms-win-gdi-empty-l1-1-0"][""]);
assert.deepEqual(hosts["ext-ms-win-usp10-l1-1-0"], {"":"gdi32.dll","other.exe":"alternate.dll"});
assert.equal(hosts["ext-ms-win-usp10-l1-2-0"][""], "gdi32full.dll");
const alternate = buildApiSetSchema("apiset ext-ms-win-usp10-l1-1-1 = usp10.dll");
assert.deepEqual(Buffer.from(guestApiSet(alternate)),Buffer.from(alternate));
assert.equal(hosts["ext-ms-unrelated-l1-1-0"][""], "gdi32full.dll");
