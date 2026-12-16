import assert from "node:assert/strict";
import { test } from "node:test";
import { runInNewContext } from "node:vm";
import { warpDriverVersion, systemWarpVersion } from "./warp-driver.js";

const pe = 0x80, optional = pe + 24, sectionTable = optional + 0xf0;
const text = 0x200, exports = 0x400, resources = 0x600;
const version = 0x000a000065f42808n;

function fixture() {
  const bytes = new Uint8Array(0x800);
  const view = new DataView(bytes.buffer);
  const u16 = (offset, value) => view.setUint16(offset, value, true);
  const u32 = (offset, value) => view.setUint32(offset, value, true);
  u16(0, 0x5a4d);
  u32(0x3c, pe);
  u32(pe, 0x4550);
  u16(pe + 4, 0x8664);
  u16(pe + 6, 3);
  u16(pe + 20, 0xf0);
  u16(pe + 22, 0x2002);
  u16(optional, 0x20b);
  u32(optional + 56, 0x4000);
  u32(optional + 60, 0x200);
  u32(optional + 108, 16);
  u32(optional + 112, 0x2000);
  u32(optional + 116, 0x100);
  u32(optional + 128, 0x3000);
  u32(optional + 132, 0x200);
  for (const [i, name, raw, flags] of [
    [0, ".text", text, 0x60000020],
    [1, ".edata", exports, 0x40000040],
    [2, ".rsrc", resources, 0x40000040],
  ]) {
    const section = sectionTable + i * 40;
    bytes.set(new TextEncoder().encode(name), section);
    u32(section + 8, 0x200);
    u32(section + 12, (i + 1) * 0x1000);
    u32(section + 16, 0x200);
    u32(section + 20, raw);
    u32(section + 36, flags);
  }
  bytes[text] = 0xc3;

  // Two public names may refer to the same executable ordinal.
  u32(exports + 20, 1);
  u32(exports + 24, 2);
  u32(exports + 28, 0x2040);
  u32(exports + 32, 0x2050);
  u32(exports + 36, 0x2060);
  u32(exports + 0x40, 0x1000);
  u32(exports + 0x50, 0x2070);
  u32(exports + 0x54, 0x2080);
  bytes.set(new TextEncoder().encode("Alias"), exports + 0x70);
  bytes.set(new TextEncoder().encode("OpenAdapter10_2"), exports + 0x80);

  // Three directory levels, then IMAGE_RESOURCE_DATA_ENTRY and VS_VERSIONINFO.
  for (const [directory, id, target] of [
    [0x00, 16, 0x80000020],
    [0x20, 1, 0x80000040],
    [0x40, 1033, 0x60],
  ]) {
    u16(resources + directory + 14, 1);
    u32(resources + directory + 16, id);
    u32(resources + directory + 20, target);
  }
  u32(resources + 0x60, 0x3080);
  u32(resources + 0x64, 92);
  const info = resources + 0x80;
  u16(info, 92);
  u16(info + 2, 52);
  for (const [i, c] of Array.from("VS_VERSION_INFO").entries()) u16(info + 6 + i * 2, c.charCodeAt(0));
  const fixed = info + 40;
  u32(fixed, 0xfeef04bd);
  u32(fixed + 4, 0x10000);
  u32(fixed + 8, Number(version >> 32n));
  u32(fixed + 12, Number(version & 0xffffffffn));
  u32(fixed + 16, 0x12345678); // Product version is distinct.
  u32(fixed + 20, 0xdeadbeef);
  return {bytes, u16, u32};
}

test("the selected System32 DXGI or WARP image determines adapter discovery", async () => {
  const system = "c:\\windows\\system32\\";
  const {bytes} = fixture();
  const emitted = runInNewContext(warpDriverVersion + "\n(" + systemWarpVersion + ")");
  for (const lookup of [systemWarpVersion, emitted]) {
    const reads = [];
    const read = path => { reads.push(path); return bytes; };
    assert.equal(await lookup(system, system + "d3d10warp.dll", bytes, read), version);
    assert.equal(await lookup(system, "d:\\app\\dxgi.dll", bytes, read), undefined);
    assert.equal(await lookup(system, "d:\\app\\d3d10warp.dll", bytes, read), undefined);
    assert.deepEqual(reads, []);
    assert.equal(await lookup(system, system + "dxgi.dll", null, read), version);
    assert.deepEqual(reads, [system + "d3d10warp.dll"]);
    assert.equal(await lookup(system, system + "dxgi.dll", bytes, async () => undefined), undefined);
  }
});

test("reads the file version from a byte view and a standalone emitted helper", () => {
  const {bytes} = fixture();
  assert.equal(warpDriverVersion(bytes), version);
  const padded = new Uint8Array(bytes.length + 21);
  padded.set(bytes, 13);
  const subview = padded.subarray(13, 13 + bytes.length);
  assert.equal(warpDriverVersion(subview), version);
  const emitted = runInNewContext("(" + warpDriverVersion.toString() + ")");
  assert.equal(emitted(subview), version);
});

test("rejects invalid PE and non-executable, forwarded or absent entry points", () => {
  for (const alter of [
    ({u16}) => u16(0, 0),
    ({u32}) => u32(0x3c, 0xffffff00),
    ({u16}) => u16(pe + 4, 0x14c),
    ({u16}) => u16(pe + 22, 2),
    ({u16}) => u16(optional, 0x10b),
    ({u32}) => u32(sectionTable + 40 + 12, 0x1000),
    ({u32}) => u32(sectionTable + 40 + 20, text),
    ({u32}) => u32(sectionTable + 36, 0x40000020),
    ({u32}) => u32(exports + 0x40, 0),
    ({u32}) => u32(exports + 0x40, 0x3100),
    ({u16}) => u16(exports + 0x62, 1),
    ({bytes}) => { bytes[exports + 0x80 + "OpenAdapter10_2".length] = 65; },
    ({u32}) => {
      u32(sectionTable + 40 + 36, 0x60000040);
      u32(exports + 0x40, 0x2080);
    },
    ({u32}) => u32(exports + 24, 0xffffffff),
  ]) {
    const image = fixture();
    alter(image);
    assert.equal(warpDriverVersion(image.bytes), undefined);
  }
  assert.equal(warpDriverVersion(fixture().bytes.subarray(0, 0x700)), undefined);
  assert.equal(warpDriverVersion(null), undefined);
});

test("rejects malformed or missing fixed version resources", () => {
  for (const alter of [
    ({u32}) => u32(optional + 132, 15),
    ({u32}) => u32(resources + 16, 10),
    ({u32}) => u32(resources + 20, 0x80000000),
    ({u32}) => u32(resources + 0x60, 0x2000),
    ({u32}) => u32(resources + 0x64, 90),
    ({u16}) => u16(resources + 0x80, 40),
    ({u16}) => u16(resources + 0x82, 0),
    ({u16}) => u16(resources + 0x86, 0),
    ({u32}) => u32(resources + 0xa8, 0),
  ]) {
    const image = fixture();
    alter(image);
    assert.equal(warpDriverVersion(image.bytes), undefined);
  }
});
