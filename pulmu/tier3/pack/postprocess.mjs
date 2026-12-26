// SPDX-License-Identifier: MIT
// Batch local Wasm passes. Each body must still be independently loadable
// with its original memory64 ABI and imports.
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../../lib/build-tools.js";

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

export function optimizePulmuBodies(products, work, linked = false) {
  if (!products.length) return [];
  // See wasm.zig. Linked calls and split functions import the page probe.
  // That function occupies index zero in the linked batch.
  const imported = Number(linked);
  const wasm = products[0];
  // The writer emits a one-byte length for each of these two sections.
  const importSection = 10+wasm[9];
  const common = Buffer.from(wasm.subarray(0,importSection+2+wasm[importSection+1]));
  const single = Buffer.concat([common,Buffer.from([3,2,1,0,7,5,1,1,102,0,imported])]);
  const count = leb(products.length), exports = [count], code = [count];
  for (const [index,wasm] of products.entries()) {
    const name = Buffer.from("f"+index);
    exports.push(leb(name.length),name,Buffer.from([0]),leb(index+imported));
    code.push(...bodies(wasm,single,1));
  }
  const header = Buffer.concat([common,section(3,[count,Buffer.alloc(products.length)]),section(7,exports)]);
  const input = Buffer.concat([header,section(10,code)]);
  writeFileSync(join(work,"pulmu-batch.wasm"),input);
  runCommand(["wasm-opt","pulmu-batch.wasm","--all-features",...passes,"-o","pulmu-opt.wasm"],work);
  const output = readFileSync(join(work,"pulmu-opt.wasm"));
  // Binaryen writes function imports before memory imports. These have
  // independent index spaces. Accept exactly that permutation, checking
  // every type, name, limit and export index in both cases.
  let expected = header;
  if (linked && !output.subarray(0,header.length).equals(header)) {
    const memory = importSection+3;
    const page = common.length-11; // env.page, function type 1
    expected = Buffer.concat([common.subarray(0,memory),common.subarray(page),
      common.subarray(memory,page),header.subarray(common.length)]);
  }
  return bodies(output,expected,products.length).map((body,i) => {
    const result = Buffer.concat([single,section(10,[Buffer.from([1]),body])]);
    return result.length < products[i].length ? result : products[i];
  });
}

// The compact page writer can import enough different move helpers to
// require a multi-byte section length. Counts and indices remain small.
function pageSection(bytes, at, id) {
  if (bytes[at++]!==id) throw Error("Invalid Pulmu page section");
  let size=0;
  for (let shift=0;shift<=28 && at<bytes.length;shift+=7) {
    const b=bytes[at++];
    size+=(b&127)*2**shift;
    if (b<128 && size>0 && at+size<=bytes.length && bytes[at]<128)
      return {start:at,end:at+size,count:bytes[at]};
  }
  throw Error("Invalid Pulmu page section length");
}

// Lock, split, read, batch and guard helpers follow the first entry.
// Keep their exact indices in both the batch and each page. Each batch
// shares byte-identical signatures, imports and complete helper bodies.
export function optimizePulmuPages(products, work, mode="default") {
  if (mode==="none") return products;
  if (mode!=="default" && mode!=="compact") throw Error("Unknown Pulmu page passes");
  const extra=mode==="compact" ? ["--precompute-propagate","--remove-unused-brs","--merge-blocks",
    "--simplify-locals","--dce","--optimize-instructions"] : [];
  const batches = new Map(), output = products.slice();
  function flush(batch) {
    const {common, imported, helpers, helperTypes, rows} = batch;
    const count = rows.length + helpers.length;
    const list = Buffer.alloc(count);
    list.set(helperTypes,1);
    const exports = [leb(rows.length)], code = [leb(count)];
    for (const [i,row] of rows.entries()) {
      const name = Buffer.from("f"+i);
      exports.push(leb(name.length),name,Buffer.from([0]),leb(imported+i+(i ? helpers.length : 0)));
      code.push(row.body);
      if (!i) code.push(...helpers);
    }
    const header = Buffer.concat([common,section(3,[leb(count),list]),section(7,exports)]);
    writeFileSync(join(work,"pulmu-pages.wasm"),Buffer.concat([header,section(10,code)]));
    runCommand(["wasm-opt","pulmu-pages.wasm","--all-features","--preserve-type-order",
      "--optimize-level=3","--optimize-instructions",...extra,"--coalesce-locals","--reorder-locals","--vacuum",
      "-o","pulmu-pages-opt.wasm"],work);
    const bytes = readFileSync(join(work,"pulmu-pages-opt.wasm"));
    // Binaryen may append block types for multiple results (notably
    // the pair of lock addresses). Keep their indices when splitting,
    // but require the original type prefix and the complete import,
    // declaration and export tables to remain unchanged.
    const before=pageSection(header,8,1), after=pageSection(bytes,8,1);
    const oldEnd=before.end, newEnd=after.end;
    if (after.count<before.count ||
        !bytes.subarray(0,9).equals(header.subarray(0,9)) ||
        !bytes.subarray(after.start+1,newEnd).subarray(0,oldEnd-before.start-1).equals(header.subarray(before.start+1,oldEnd)))
      throw Error("Changed Pulmu page types");
    const prefix = bytes.subarray(0,newEnd);
    const optimized = bodies(bytes,Buffer.concat([prefix,header.subarray(oldEnd)]),count);
    for (const [i,{single,index}] of rows.entries()) {
      const body = optimized[i+(i ? helpers.length : 0)];
      const code = [leb(helpers.length+1),body,...optimized.slice(1,helpers.length+1)];
      const wasm = Buffer.concat([prefix,single.subarray(oldEnd),section(10,code)]);
      if (wasm.length < products[index].length) output[index] = wasm;
    }
    rows.length = batch.bytes = 0;
  }
  for (const [index,product] of products.entries()) {
    const wasm = Buffer.from(product.buffer,product.byteOffset,product.byteLength);
    const types=pageSection(wasm,8,1), imports=pageSection(wasm,types.end,2);
    const functions=imports.end, {count}=pageSection(wasm,functions,3);
    const common=wasm.subarray(0,functions), imported=imports.count-1;
    if (!(count>=1 && count<=7)) throw Error("Invalid Pulmu page ABI");
    const helperTypes = wasm.subarray(functions+4,functions+3+count);
    let n=helperTypes.length;
    if (n>=2 && helperTypes[n-2]===types.count-2 && helperTypes[n-1]===types.count-1) {
      n-=2;
      if (n && helperTypes[n-1]===types.count-1) --n;
    }
    if (helperTypes.some(id=>id>=types.count) || n>3 || (n>1 && !helperTypes[0]) ||
        helperTypes.subarray(1,n).some(id=>id!==0))
      throw Error("Invalid Pulmu page helpers");
    const single = Buffer.concat([common,
      Buffer.from([3,1+count,count,0,...helperTypes]),
      Buffer.from([7,5,1,1,102,0,imported])]);
    const [body,...helpers] = bodies(wasm,single,count);
    // Versioned and ordinary locks can have identical signatures.
    // Never let a page inherit a helper from a different lock protocol.
    const key = [single,...helpers].map(fn=>fn.toString("base64")).join("|");
    if (!batches.has(key)) batches.set(key,{common,imported,helpers,helperTypes,rows:[],bytes:0});
    const batch = batches.get(key);
    batch.rows.push({single,index,body});
    batch.bytes += body.length;
    // Split build work only between complete modules to avoid keeping
    // Binaryen IR for an entire library resident at once.
    if (batch.bytes >= 4*1024*1024) flush(batch);
  }
  for (const batch of batches.values()) if (batch.rows.length) flush(batch);
  return output;
}
