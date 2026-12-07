// Encode the v6 .apiset section described by Wine's tools/winebuild/spec32.c.
// Wine's loader handles lookup, contract versions and importer-specific targets.
export function buildApiSetSchema(spec) {
  const factor = 31, headerSize = 28, entrySize = 24, valueSize = 20;
  const hashes = new Set();
  const entries = spec.split(/\r?\n/).flatMap((line) => {
    line = line.split("#", 1)[0].trim();
    if (!line) return [];
    const match = /^apiset\s+((?:api|ext)-[a-z0-9-]+-l\d+-\d+-\d+)\s+=\s*(.*)$/.exec(line);
    if (!match) throw Error("Unexpected Wine API set declaration: " + line);
    const [, name, targets] = match;
    const hashed = name.slice(0, name.lastIndexOf("-"));
    let hash = 0;
    for (const char of hashed) hash = (Math.imul(hash, factor) + char.charCodeAt(0)) >>> 0;
    if (hashes.has(hash)) throw Error("Duplicate Wine API set hash: " + name);
    hashes.add(hash);
    const values = targets ? targets.split(/\s+/).map((target, index) => {
      const match = /^(?:([a-z0-9_.-]+\.(?:dll|exe)):)?([a-z0-9_.-]+\.(?:dll|drv))$/i.exec(target);
      if (!match || Boolean(match[1]) !== (index !== 0))
        throw Error("Unexpected Wine API set target: " + target);
      return { importer: match[1] ?? "", target: match[2] };
    }) : [{ importer: "", target: "" }];
    return [{ name, hashed, hash, values }];
  });
  if (!entries.length) throw Error("No Wine API sets found");

  let valueOffset = headerSize + entries.length * entrySize;
  const stringsStart = valueOffset + entries.reduce((size, e) => size + e.values.length * valueSize, 0);
  const strings = new Map();
  let length = stringsStart;
  function intern(str) {
    if (!str) return 0;
    if (!strings.has(str)) {
      strings.set(str, length);
      length += str.length * 2;
    }
    return strings.get(str);
  }
  for (const entry of entries) {
    intern(entry.name);
    for (const value of entry.values) {
      intern(value.importer);
      intern(value.target);
    }
  }
  const hashOffset = Math.ceil(length / 4) * 4;
  const data = Buffer.alloc(hashOffset + entries.length * 8);
  const write = (offset, values) => values.forEach((n, i) => data.writeUInt32LE(n, offset + i * 4));
  write(0, [6, data.length, 0, entries.length, headerSize, hashOffset, factor]);
  entries.forEach(({ name, hashed, values }, index) => {
    write(headerSize + index * entrySize, [1, intern(name), name.length * 2, hashed.length * 2, valueOffset, values.length]);
    for (const { importer, target } of values) {
      write(valueOffset, [0, intern(importer), importer.length * 2, intern(target), target.length * 2]);
      valueOffset += valueSize;
    }
  });
  for (const [str, offset] of strings) data.write(str, offset, "utf16le");
  entries.map(({ hash }, index) => [hash, index]).sort(([a], [b]) => a - b)
    .forEach((entry, i) => write(hashOffset + i * 8, entry));
  return data;
}

export function apiSetHeader(spec) {
  const lines = buildApiSetSchema(spec).toString("hex").match(/.{1,48}/g);
  return "static const DECLSPEC_ALIGN(4) BYTE guest_api_set_schema[] = {\n" +
    lines.map((line) => "    " + line.match(/../g).map((byte) => "0x" + byte).join(", ") + ",").join("\n") +
    "\n};\n";
}
