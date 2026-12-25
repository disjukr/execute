// SPDX-License-Identifier: MIT
// The build verifier compares emitted AOT code with Tier 0. Replay the
// same packed DLL entry maps against a separately built MoonBit CPU.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { createPulmuPacks } from "../pulmu/packs.js";
import { pulmuPageKey } from "../process/pulmu-pages.js";
import { Compiler } from "../../pulmu/runtime/compiler.mjs";
import { createPageComparison } from "./pulmu-differential.mjs";

const root = process.argv[2];
if (!root) throw Error("Pass an Execute --pulmu-cpu --with-tests build directory");
const asset = name => readFileSync(join(root,"assets",name));
const {manifest,totals} = JSON.parse(readFileSync(join(root,"tests/pulmu-libraries.json")));
const processImage = new WebAssembly.Module(asset("process.wasm"));
const [bytes] = WebAssembly.Module.customSections(processImage,"execute.pulmu");
const execution = Compiler.execution(new WebAssembly.Module(bytes));
const check = [false,true].map(wide => createPageComparison(execution,wide));
let pages = 0, blocks = 0;
for (const [family,routes] of Object.entries(manifest.pages)) {
  // Release compiled modules and decompressed chunks between families.
  const packs = createPulmuPacks(manifest, async name => new Response(asset(name)));
  let checked = 0;
  for (const [key,index] of routes) {
    const id = family + "/" + index;
    const entry = await packs.find(family,index);
    assert(entry,id);
    const [wide,sharing,maximum] = key.split("/");
    assert.equal(pulmuPageKey(entry.source,Number(wide),maximum,Number(sharing)).key,key);
    const map = WebAssembly.Module.customSections(await entry.compile(),"pulmu.starts");
    assert.equal(map.length,1,id);
    const view = new DataView(map[0]);
    assert(view.byteLength > 0 && view.byteLength % 2 === 0,id);
    const offsets = Array.from({length:view.byteLength/2},(_,i) => view.getUint16(2*i,true));
    check[Number(wide)](entry.source,offsets,id);
    checked += offsets.length;
    ++pages;
  }
  console.log(family,checked,"blocks passed");
  blocks += checked;
}
assert.equal(pages,totals.unique);
assert.equal(blocks,totals.verified);
console.log(pages,"unique DLL pages,",blocks,"blocks checked with both budgets");
