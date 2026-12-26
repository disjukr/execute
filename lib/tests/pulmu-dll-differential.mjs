// SPDX-License-Identifier: MIT
// The build verifier compares emitted AOT code with Tier 0. Replay the
// same packed DLL entry maps against a separately built MoonBit CPU.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { createPulmuPacks } from "../../pulmu/tier3/pack/packs.mjs";
import { pulmuPageKey } from "../../pulmu/runtime/memory/page-key.mjs";
import { Compiler } from "../../pulmu/runtime/js/compiler.mjs";
import { createPageComparison } from "./pulmu-differential.mjs";

const [root,mode,...rest] = process.argv.slice(2);
const application = mode==="--application";
if (!root || (mode && !application) || rest.length)
  throw Error("Usage: node lib/tests/pulmu-dll-differential.mjs RUNTIME [--application]");
const asset = name => readFileSync(join(root,"assets",name));
// An application build may supplement the DLL pack or replace it.
// Check the actual page map served by its worker, including shifted
// file indices after appending to an existing manifest.
const report = JSON.parse(readFileSync(join(root,
  application ? "pulmu-application.json" : "tests/pulmu-libraries.json")));
const {totals} = report;
let {manifest} = report;
if (application) {
  const tables = [...asset("server-worker.js").toString().matchAll(/^const pulmuManifest = (.+);$/gm)];
  assert.equal(tables.length,1,"expected an application runtime");
  manifest = JSON.parse(tables[0][1]);
  assert(manifest.pages?.application?.length);
}
const processImage = new WebAssembly.Module(asset("process.wasm"));
const [bytes] = WebAssembly.Module.customSections(processImage,"execute.pulmu");
const compiler = new WebAssembly.Module(bytes);
const execution = Compiler.execution(compiler);
// Exercise the actual packaged modules and the generated interpreter
// against the independent CPU for both DLLs and applications.
const check = [false,true].map(wide => createPageComparison(execution,wide,compiler));
let pages = 0, blocks = 0;
for (const [family,routes] of Object.entries(manifest.pages)) {
  if (application && family!=="application") continue;
  // Release compiled modules and decompressed chunks between families.
  const packs = createPulmuPacks(manifest, async name => new Response(asset(name)));
  let checked = 0;
  for (const [key,index] of routes) {
    const id = family + "/" + index;
    const entry = await packs.find(family,index);
    assert(entry,id);
    const [wide,sharing,maximum] = key.split("/");
    assert.equal(pulmuPageKey(entry.source,Number(wide),maximum,Number(sharing)).key,key);
    const module = await entry.compile();
    const map = WebAssembly.Module.customSections(module,"pulmu.starts");
    assert.equal(map.length,1,id);
    const view = new DataView(map[0]);
    assert(view.byteLength > 0 && view.byteLength % 2 === 0,id);
    const offsets = Array.from({length:view.byteLength/2},(_,i) => view.getUint16(2*i,true));
    assert(offsets.every((pc,i)=>pc<4096 && (!i || pc>offsets[i-1])),id);
    check[Number(wide)](entry.source,offsets,id,module);
    checked += offsets.length;
    ++pages;
  }
  console.log(family,checked,"blocks passed");
  blocks += checked;
}
assert.equal(pages,totals.unique);
assert.equal(blocks,totals.verified);
console.log(pages,application ? "application pages," : "unique DLL pages,",blocks,"blocks checked with both budgets");
