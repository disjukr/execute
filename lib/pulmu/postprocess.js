// SPDX-License-Identifier: GPL-2.0-or-later
// Batch local Wasm passes. Each body must still be independently loadable
// with the original memory64 ABI and only its existing memory import.
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../build-tools.js";

function leb(n) {
  const bytes = [];
  while (n >= 128) {
    bytes.push((n & 127) | 128);
    n >>>= 7;
  }
  return Buffer.from([...bytes,n]);
}

function section(id, parts) {
  const bytes = Buffer.concat(parts);
  return Buffer.concat([Buffer.from([id]),leb(bytes.length),bytes]);
}

function bodies(bytes, header, count) {
  let at = header.length;
  function read() {
    let n = 0;
    for (let shift=0; shift<=28 && at<bytes.length; shift+=7) {
      const byte = bytes[at++];
      n += (byte & 127) * 2**shift;
      if (byte < 128) return n;
    }
    throw Error("Invalid Pulmu section length");
  }
  if (!header.equals(bytes.subarray(0,at)) || bytes[at++] !== 10)
    throw Error("Changed Pulmu imports, signature or function order");
  const length = read();
  if (length !== bytes.length-at || read() !== count) throw Error("Changed Pulmu code section");
  const results = [];
  for (let i=0; i<count; ++i) {
    const start = at, size = read();
    at += size;
    results.push(bytes.subarray(start,at));
  }
  if (at !== bytes.length) throw Error("Malformed Pulmu function body");
  return results;
}

// Avoid whole-module linking, helper extraction and memory speculation.
// Keep the original order and all guards, atomic operations and side exits.
const passes = [
  "--optimize-level=3", "--precompute-propagate", "--optimize-instructions",
  "--remove-unused-brs", "--merge-blocks", "--simplify-locals",
  "--coalesce-locals", "--reorder-locals", "--dce", "--vacuum",
];

export function optimizePulmuBodies(products, work) {
  if (!products.length) return [];
  // See wasm.zig. The type and memory import occupy the first 41 bytes
  // including the preamble. Function and export sections follow them.
  const common = Buffer.from(products[0].subarray(0,41));
  const single = Buffer.concat([common,Buffer.from([3,2,1,0,7,5,1,1,102,0,0])]);
  const count = leb(products.length), exports = [count], code = [count];
  for (const [index,wasm] of products.entries()) {
    const name = Buffer.from("f"+index);
    exports.push(leb(name.length),name,Buffer.from([0]),leb(index));
    code.push(...bodies(wasm,single,1));
  }
  const header = Buffer.concat([common,section(3,[count,Buffer.alloc(products.length)]),section(7,exports)]);
  const input = Buffer.concat([header,section(10,code)]);
  writeFileSync(join(work,"pulmu-batch.wasm"),input);
  runCommand(["wasm-opt","pulmu-batch.wasm","--all-features",...passes,"-o","pulmu-opt.wasm"],work);
  const output = readFileSync(join(work,"pulmu-opt.wasm"));
  return bodies(output,header,products.length).map((body,i) => {
    const result = Buffer.concat([single,section(10,[Buffer.from([1]),body])]);
    return result.length < products[i].length ? result : products[i];
  });
}
