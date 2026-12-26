// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";
import { pulmuImageKey } from "../browser/pe.js";
import { linkedExports } from "../process/builtins-pe.js";
import { pulmuExecutableSections, pulmuExecutableWindow } from "../../pulmu/runtime/memory/page-cache.mjs";
import { pulmuPageKey } from "../../pulmu/runtime/memory/page-key.mjs";
import { createPulmuPacks } from "../../pulmu/tier3/pack/packs.mjs";
import { pulmuFunctionKey, pulmuSourceKey } from "../../pulmu/tier3/profile/training.mjs";

export { checkBuiltinLeaves } from "./pulmu-leaves.mjs";

export async function checkPulmuPacks(read) {
  const report = JSON.parse(read("tests/pulmu-libraries.json"));
  const {totals, images} = report;
  const manifest = JSON.parse(runInNewContext(read("assets/server-worker.js")+"\nJSON.stringify(pulmuManifest)",{importScripts() {}}));
  assert.deepEqual(report.manifest,manifest);
  const assets = new Set(), reads = [];
  const routes = new Map();
  let blocks = 0;
  for (const [family,rows] of Object.entries(manifest.pages)) {
    // A server without range support must be contacted only once per file.
    const packs = createPulmuPacks(manifest,name => {
      assert(!assets.has(name),name);
      assets.add(name);
      return new Response(read("assets/"+name));
    },event => reads.push(event));
    for (const [key,index] of rows) {
      const id = family+"/"+index;
      const entry = await packs.find(family,index);
      assert(entry,id);
      const [wide,sharing,maximum] = key.split("/");
      assert.equal(pulmuPageKey(entry.source,Number(wide),maximum,Number(sharing)).key,key);
      const mod = await entry.compile();
      const sections = WebAssembly.Module.customSections(mod,"pulmu.starts");
      assert.equal(sections.length,1,id);
      const view = new DataView(sections[0]);
      const starts = new Set();
      for (let i=0,prev=-1; i<view.byteLength; i+=2) {
        const pc = view.getUint16(i,true);
        assert(pc>prev && pc<4096,id);
        starts.add(pc);
        prev = pc;
      }
      assert(starts.size && !routes.has(id),id);
      routes.set(id,{starts,source:entry.source,wide:Number(wide)});
      blocks += starts.size;
    }
  }
  assert.equal(routes.size,totals.unique);
  assert.equal(blocks,totals.verified);
  assert.equal(blocks,totals.blocks);
  assert.equal(images.length,totals.images);
  const crt = new Set(["strlen","wcslen","strcmp","wcscmp","memcmp"]);
  let entries = 0;
  for (const {name,key,embedded,functions,pages,longMode} of images) {
    const bytes = embedded ? undefined : read("assets/"+name);
    const sections = bytes && pulmuExecutableSections(bytes);
    const image = bytes && linkedExports(bytes);
    if (image) {
      assert.equal(pulmuImageKey(bytes) ?? pulmuSourceKey(name,0,bytes),key,name);
      // Keep the profile key independent of the build path and wall clock.
      const nt = bytes.readUInt32LE(60);
      const timestamp = bytes.readUInt32LE(nt+8);
      const debug = nt+24+(longMode ? 112 : 96)+6*8;
      if (timestamp) {
        assert.equal(bytes.readUInt32LE(debug+4),28,name);
        const offset = image.offset(bytes.readUInt32LE(debug));
        assert.equal(bytes.readUInt32LE(offset+12),16,name); // IMAGE_DEBUG_TYPE_REPRO
        assert.equal(bytes.readUInt32LE(offset+4),timestamp,name);
      }
      for (const fn of functions) if (fn.end)
        assert.equal(fn.functionKey,pulmuFunctionKey(name,image,fn),name);
    }
    const roots = new Set();
    for (const page of pages) {
      const {starts,source,wide} = routes.get(page.family+"/"+page.index);
      assert.equal(wide,+longMode,name);
      if (bytes) assert.deepEqual(source,pulmuExecutableWindow(bytes,sections,page.base,source.length),name);
      assert.deepEqual(page.missing,[],name);
      for (const offset of page.entries) {
        assert(starts.has(offset),name+" + "+(page.base+offset));
        roots.add(page.base+offset);
        ++entries;
      }
    }
    if (name==="ucrtbase.dll") {
      for (const {rva,names} of image.codeExports(crt)) {
        assert(roots.has(rva),"Missing packaged CRT function at RVA "+rva);
        for (const symbol of names) crt.delete(symbol);
      }
    }
  }
  assert.equal(crt.size,0);
  assert.equal(entries,totals.entries);
  assert.equal(entries,totals.covered);
  assert.equal(assets.size,new Set(reads.map(e=>e.name)).size);
  for (const file of manifest.files) {
    if (file.size === 4) continue; // All bodies in the group were preferred.
    const used = reads.filter(e=>e.name === file.name);
    assert.equal(used.reduce((n,e)=>n+e.compressed,0),file.compressed);
    assert.equal(used.reduce((n,e)=>n+e.size,0),file.size);
    for (const event of used) {
      assert.equal(event.extra,file.extra === undefined);
      assert.ok(event.elapsed >= 0);
    }
  }
  assert.equal(manifest.files.reduce((n,f)=>n+f.compressed,0),report.totals.compressed);
  console.log("Checked",entries,"DLL entries across",routes.size,"unique Pulmu pages");
}
