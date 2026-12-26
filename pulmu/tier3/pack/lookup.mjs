// SPDX-License-Identifier: MIT
import { samePulmuPage } from "../../runtime/memory/page-key.mjs";

// Pack metadata is part of the trusted build. Its compact keys only
// route the request. Check the complete live fetch window before asking
// the browser to compile the authenticated payload.
export function createPulmuAot(manifest, packs) {
  const routes = new Map();
  for (const [family,rows] of Object.entries(manifest.pages ?? {})) {
    for (const [key,index] of rows) {
      if (!routes.has(key)) routes.set(key,[]);
      routes.get(key).push({family,index});
    }
  }
  async function find(page) {
    for (const {family,index} of routes.get(page.key) ?? []) {
      const item = await packs.find(family,index);
      if (!item || !samePulmuPage(page.bytes,item.source)) continue;
      const module = await item.compile();
      const [table] = WebAssembly.Module.customSections(module,"pulmu.starts");
      if (!table?.byteLength || table.byteLength%2) continue;
      const data = new DataView(table), starts = [];
      for (let i=0;i<data.byteLength;i+=2) {
        const pc = data.getUint16(i,true);
        if (pc>=4096 || (starts.length && starts.at(-1)>=pc)) return;
        starts.push(pc);
      }
      return {module,starts,tier:3,deopt:true,cache:"aot",wasmBytes:item.wasmBytes};
    }
  }
  return {routes,find};
}
