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

// Windows and Wine sometimes implement a contract in different modules.
// Keep the host namespace (including importer overrides) and redirect only
// the default mappings for which Execute supplies the Wine implementation.
export function guestApiSet(input) {
  const bytes = prepareApiSetSchema(input);
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  const u32 = offset => view.getUint32(offset, true);
  const decoder = new TextDecoder("utf-16le", { ignoreBOM: true });
  const text = field => {
    const start = u32(field), length = u32(field + 4);
    return decoder.decode(bytes.subarray(start, start + length)).toLowerCase();
  };
  // Plan against the original validated bytes. A schema can share a value
  // table or its strings across unrelated contracts. Never patch those in place.
  const changes = [];
  let size = bytes.length;
  for (let i = 0; i < u32(12); ++i) {
    const entry = u32(16) + i * 24;
    const values = u32(entry + 16), count = u32(entry + 20);
    if (!count) continue;
    const contract = text(entry + 4);
    let replacement;
    if (/^api-ms-win-appmodel-runtime-l1-1-\d+$/.test(contract) && text(values + 12) === "kernel.appcore.dll")
      replacement = "kernelbase.dll";
    // Wine exposes the Windows split between GDI32 and GDI32FULL through
    // one GDI32. Keep non-GDI hosts, empty contracts and importer aliases.
    // RichEdit also imports Uniscribe through a separate contract. Wine
    // implements its Script* entry points in the very same GDI32 module.
    else if ((contract.startsWith("ext-ms-win-gdi-") || /^ext-ms-win-usp10-l1-1-\d+$/.test(contract)) &&
             text(values + 12) === "gdi32full.dll")
      replacement = "gdi32.dll";
    else if (/^ext-ms-win-shell32-shellfolders-l1-1-\d+$/.test(contract) && text(values + 12) === "windows.storage.dll")
      replacement = "shell32.dll";
    else continue;
    const offset = (size + 3) & ~3, length = count * 20;
    size = offset + length + replacement.length * 2;
    if (size > 1024 * 1024) throw Error("Invalid API set schema: guest namespace exceeds 1 MiB");
    changes.push({ entry, values, length, offset, replacement });
  }
  if (!changes.length) return bytes;
  const result = new Uint8Array(size);
  result.set(bytes);
  const output = new DataView(result.buffer);
  output.setUint32(4, size, true);
  for (const { entry, values, length, offset, replacement } of changes) {
    const target = offset + length;
    result.set(bytes.subarray(values, values + length), offset);
    output.setUint32(entry + 16, offset, true);
    output.setUint32(offset + 12, target, true);
    output.setUint32(offset + 16, replacement.length * 2, true);
    for (let j = 0; j < replacement.length; ++j)
      output.setUint16(target + 2 * j, replacement.charCodeAt(j), true);
  }
  return prepareApiSetSchema(result);
}
