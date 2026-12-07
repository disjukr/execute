// Validate the raw v6 API_SET_NAMESPACE that the Wine loader dereferences.
// Keep this function self-contained: build.js also emits it for classic Workers.
export function prepareApiSetSchema(input) {
  const headerSize = 28, entrySize = 24, hashSize = 8, valueSize = 20;
  const fail = () => { throw new Error("Invalid API set schema: expected a bounded v6 .apiset namespace"); };
  if (!(input instanceof Uint8Array) || input.byteLength < headerSize || input.byteLength > 1024 * 1024) fail();
  // Take an owned snapshot before inspecting data supplied by the embedding app.
  const bytes = new Uint8Array(input);
  const view = new DataView(bytes.buffer);
  const u32 = offset => view.getUint32(offset, true);
  const size = u32(4);
  if (u32(0) !== 6 || size < headerSize || size > bytes.length) fail();

  function table(offset, count, stride) {
    return (!count && !offset) || (offset >= headerSize && !(offset % 4) && offset + count * stride <= size);
  }
  function wide(offset, length) {
    return !(length % 2) && length < 65536 &&
      ((!length && !offset) || (offset >= headerSize && !(offset % 2) && offset + length <= size));
  }

  const count = u32(12), entries = u32(16), hashes = u32(20), factor = u32(24);
  if (!table(entries, count, entrySize) || !table(hashes, count, hashSize) || (count && !factor)) fail();
  const seen = new Uint8Array(count);
  // Bound the work even when a bogus file points many records to the same long
  // name or value table. Shared strings and aliased target tables are allowed.
  let budget = 8 * size;
  function checkText(offset, length) {
    budget -= length;
    if (budget < 0) fail();
    for (let p = 0; p < length; p += 2) if (!view.getUint16(offset + p, true)) fail();
  }
  let previousHash = -1;
  for (let i = 0; i < count; ++i) {
    const record = hashes + i * hashSize;
    const hash = u32(record), index = u32(record + 4);
    if (hash < previousHash || index >= count || seen[index]) fail();
    seen[index] = 1;
    previousHash = hash;

    const entry = entries + index * entrySize;
    const name = u32(entry + 4), nameLength = u32(entry + 8), hashedLength = u32(entry + 12);
    const values = u32(entry + 16), valueCount = u32(entry + 20);
    if (!wide(name, nameLength) || hashedLength < 8 || hashedLength > nameLength ||
      hashedLength % 2 || !table(values, valueCount, valueSize)) fail();
    budget -= hashedLength + valueCount * valueSize;
    checkText(name, nameLength);

    let calculated = 0;
    for (let p = 0; p < hashedLength; p += 2) {
      const ch = view.getUint16(name + p, true);
      calculated = (Math.imul(calculated, factor) + (ch >= 65 && ch <= 90 ? ch + 32 : ch)) >>> 0;
    }
    if (calculated !== hash) fail();
    for (let j = 0; j < valueCount; ++j) {
      const value = values + j * valueSize;
      const importer = u32(value + 4), importerLength = u32(value + 8);
      const target = u32(value + 12), targetLength = u32(value + 16);
      if (!wide(importer, importerLength) || !wide(target, targetLength) ||
        // Wine treats entry zero as the default and ValueOffset=0 as no target.
        (j === 0 ? importerLength !== 0 : !importerLength) || Boolean(target) !== Boolean(targetLength)) fail();
      checkText(importer, importerLength);
      checkText(target, targetLength);
    }
  }
  return bytes.subarray(0, size);
}
