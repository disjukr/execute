import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const [runtime, fixture, mode] = process.argv.slice(2);
assert.ok(runtime && fixture && (!mode || mode === "--expect-missing-muldiv"),
  "usage: node check.mjs RUNTIME_BUILD FIXTURE_BUILD [--expect-missing-muldiv]");
const asset = name => readFileSync(join(runtime, "assets", name));
const run = runInThisContext(["process-services.js", "pe.js", "api-set-schema.js", "run.js"]
  .map(name => asset(name)).concat("runExecutable").join("\n"));
const module = new WebAssembly.Module(asset("process.wasm"));
for (const provider of ["kernel32", "kernelbase", "api-ms-win-core-largeinteger-l1-1-0"]) {
  const image = readFileSync(join(fixture, "muldiv-" + provider + ".exe"));
  const execute = () => run(module, image, () => {}, { libraries: { "kernelbase.dll": asset("kernelbase.dll") } });
  if (mode) assert.throws(execute, /Missing export MulDiv in [\w.-]+\.dll/);
  else assert.equal(execute(), 42, provider);
  console.log(provider + ": " + (mode ? "known missing MulDiv" : "58 native-derived rows + LastError verified"));
}
