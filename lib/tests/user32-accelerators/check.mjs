import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";

const [runtime,fixture,mode]=process.argv.slice(2);
assert.ok(runtime&&fixture&&(mode===undefined||mode==="--expect-missing-export"),
  "usage: node lib/tests/user32-accelerators/check.mjs RUNTIME_BUILD FIXTURE_BUILD [--expect-missing-export]");
const asset=name=>readFileSync(join(runtime,"assets",name));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"].map(name=>asset(name))
  .concat("runExecutable").join("\n"));
const module=new WebAssembly.Module(asset("process.wasm"));
const image=readFileSync(join(fixture,"user32-accelerators.exe"));
const libraries=Object.fromEntries(["user32.dll","kernelbase.dll","gdi32.dll"].map(name=>[name,asset(name)]));
const execute=()=>run(module,image,()=>{},{libraries});
if (mode) {
  assert.throws(execute,/(?:Missing export.*(?:Create|Copy)AcceleratorTableW.*user32\.dll|(?:Create|Copy)AcceleratorTableW.*Missing export.*user32\.dll)/i);
  console.log("Known red: compact USER32 accelerator table import is absent");
} else {
  assert.equal(execute(),42);
  console.log("AMD64 compact USER32 owns, copies and destroys typed accelerator tables");
}
