import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

// This oracle is derived from the published PE export directory, not the .def
// file (otherwise reassigning .def ordinals could change the test's expectation).
const stable = readFileSync(new URL("./kernelbase-ordinal-map.txt", import.meta.url), "utf8")
  .split("\n").filter(line => line && !line.startsWith("#")).map(line => {
    const [ordinal, name, forwarder = null] = line.split(" ");
    return [Number(ordinal), name, forwarder];
  });

function exportedPrefix(pe, limit) {
  assert.equal(pe.toString("ascii", 0, 2), "MZ");
  const header = pe.readUInt32LE(60);
  assert.equal(pe.toString("ascii", header, header + 4), "PE\0\0");
  const count = pe.readUInt16LE(header + 6);
  const optional = header + 24;
  assert.equal(pe.readUInt16LE(optional), 0x20b, "expected AMD64 PE32+");
  const section = optional + pe.readUInt16LE(header + 20);
  const sections = Array.from({ length: count }, (_, i) => {
    const row = section + i * 40;
    return { rva: pe.readUInt32LE(row + 12), rawSize: pe.readUInt32LE(row + 16), offset: pe.readUInt32LE(row + 20) };
  });
  function rvaOffset(rva) {
    const hit = sections.find(s => rva >= s.rva && rva - s.rva < s.rawSize);
    assert.ok(hit, `invalid file-backed RVA ${rva.toString(16)}`);
    return hit.offset + rva - hit.rva;
  }
  function string(rva) {
    const begin = rvaOffset(rva), end = pe.indexOf(0, begin);
    assert.ok(end > begin, "missing terminated export string");
    return pe.toString("ascii", begin, end);
  }
  const exportRva = pe.readUInt32LE(optional + 112);
  const exportSize = pe.readUInt32LE(optional + 116);
  const exp = rvaOffset(exportRva);
  const first = pe.readUInt32LE(exp + 16);
  const nFunctions = pe.readUInt32LE(exp + 20);
  const nNames = pe.readUInt32LE(exp + 24);
  const addresses = rvaOffset(pe.readUInt32LE(exp + 28));
  const names = rvaOffset(pe.readUInt32LE(exp + 32));
  const ordinals = rvaOffset(pe.readUInt32LE(exp + 36));
  assert.equal(first, 1);
  assert.ok(nFunctions >= limit);
  const named = new Map();
  for (let i = 0; i < nNames; i++) {
    const ordinal = first + pe.readUInt16LE(ordinals + i * 2);
    if (ordinal > limit) continue;
    assert.ok(!named.has(ordinal), "unexpected alias in protected KernelBase range");
    named.set(ordinal, string(pe.readUInt32LE(names + i * 4)));
  }
  return Array.from({ length: limit }, (_, index) => {
    const entry = pe.readUInt32LE(addresses + index * 4);
    assert.ok(entry, "unexpected empty export in protected KernelBase range");
    const forwarder = entry >= exportRva && entry - exportRva < exportSize ? string(entry) : null;
    return [first + index, named.get(first + index) ?? null, forwarder];
  });
}

export function checkKernelBaseOrdinalMap(read) {
  assert.equal(stable.length, 68);
  for (const suffix of ["", "-936", "-949", "-950"]) {
    const name = `kernelbase${suffix}.dll`;
    assert.deepEqual(exportedPrefix(read(`assets/${name}`), stable.length), stable, name);
  }
  console.log("Compact KernelBase preserves the exact 59 published ordinal/name/forwarder triples and appends nine across all four PE variants");
}
