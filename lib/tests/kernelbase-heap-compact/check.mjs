import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const [, , runtime, fixture, mode = "N"] = process.argv;
const read = name => readFileSync(join(runtime, "assets", name));
const run = runInThisContext([
  ...["process-services.js", "pe.js", "api-set-schema.js", "run.js"].map(read),
  "runExecutable",
].join("\n"));
const wasm = new WebAssembly.Module(read("process.wasm"));
const runFixture = () => run(wasm, readFileSync(fixture), () => {}, {
  commandLine: mode,
  libraries: {"kernelbase.dll": read("kernelbase.dll")},
});
if (mode === "R") assert.throws(runFixture, /Missing export HeapCompact/);
else assert.equal(runFixture(), 42);
console.log(`AMD64 guest HeapCompact ${mode}: verified`);
