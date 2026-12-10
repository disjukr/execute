// Compare the direct imports of the two notepad.exe images in audit-wine-imports TSVs.
import { readFileSync } from "node:fs";

const [system32, packaged, ...extra] = process.argv.slice(2);
if (!system32 || !packaged || extra.length)
  throw Error("Usage: node dev/prioritize-notepad-imports.mjs SYSTEM32.tsv PACKAGED.tsv");

function readMissing(file) {
  const [header, ...lines] = readFileSync(file, "utf8").replace(/^\uFEFF/, "").trimEnd().split(/\r?\n/);
  const fields = header.split("\t");
  for (const field of ["image", "kind", "host_dll", "symbol", "provided_by", "forward_candidates"])
    if (!fields.includes(field)) throw Error("Missing audit field " + field + " in " + file);
  const rows = lines.map(line => Object.fromEntries(line.split("\t").map((value, i) => [fields[i], value])));
  const direct = rows.filter(row => row.image.toLowerCase() === "notepad.exe");
  if (!direct.length) throw Error("No direct notepad.exe imports in " + file);
  return direct.filter(row => row.provided_by === "missing");
}

const groups = new Map();
const links = new Map();
const appRows = [readMissing(system32), readMissing(packaged)];
const keyOf = row => row.host_dll + "!" + row.symbol;
for (const rows of appRows) {
  for (const row of rows) {
    const targets = row.forward_candidates?.split(",").filter(Boolean) ?? [];
    if (targets.length === 1) links.set(keyOf(row), targets[0]);
  }
}
function implementation(key) {
  const path = new Set();
  while (links.has(key)) {
    if (path.has(key)) throw Error("Wine forward cycle at " + key);
    path.add(key);
    key = links.get(key);
  }
  return key;
}
for (const [app, rows] of appRows.entries()) {
  for (const row of rows) {
    const key = keyOf(row), target = implementation(key);
    if (!groups.has(target)) groups.set(target, [new Set(), new Set()]);
    groups.get(target)[app].add(row.kind + " " + key);
  }
}
const order = ([, [system, modern]]) => system.size ? (modern.size ? 0 : 1) : 2;
console.log("priority\twine_candidate\tsystem32_missing\tpackaged_missing");
for (const entry of [...groups].sort((a, b) => order(a) - order(b) || a[0].localeCompare(b[0]))) {
  const [name, apps] = entry;
  console.log([["shared", "system32", "packaged"][order(entry)], name,
    ...apps.map(api => [...api].sort().join(", "))].join("\t"));
}
