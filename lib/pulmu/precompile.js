// SPDX-License-Identifier: GPL-2.0-or-later
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pulmuImageKey } from "../browser/pe.js";
import { linkedExports } from "../process/builtins-pe.js";
import { compilePulmu } from "./compile.js";

// Only build from our linked images. These are the same guarded modules
// used for dynamic translation, with no dependency on the loaded base VA.
export function precompileLibraries(assets) {
  const binary = readFileSync(join(assets, "pulmu.wasm"));
  const compiler = new WebAssembly.Instance(new WebAssembly.Module(binary)).exports;
  const libraries = {};
  const targets = {
    "ucrtbase.dll":["strlen", "wcslen", "strcmp", "wcscmp", "memcmp"],
  };
  for (const [name, symbols] of Object.entries(targets)) {
    const file = readFileSync(join(assets, name));
    const key = pulmuImageKey(file);
    if (!key) throw Error("Invalid bundled Win64 DLL " + name);
    const entries = {};
    for (const {rva, bytes} of linkedExports(file).codeExports(new Set(symbols))) {
      const result = compilePulmu(compiler, bytes, 0, {tier:"aot",rva});
      if (!result) throw Error("Cannot precompile " + name + " at RVA " + rva);
      const {span, wasm, foldedLoops, unrolledLoops} = result;
      if (!WebAssembly.validate(wasm)) throw Error("Invalid Pulmu output for " + name);
      entries[rva] = {
        source:[...bytes.subarray(0,span)], wasm:Buffer.from(wasm).toString("base64"),
        foldedLoops, unrolledLoops,
      };
    }
    if (Object.keys(entries).length !== symbols.length) throw Error("Incomplete bundled exports for " + name);
    libraries[key] = entries;
  }
  return libraries;
}
