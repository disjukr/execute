// SPDX-License-Identifier: MIT
// Run only against the supplied --pulmu-cpu --with-tests build.
// No compiler, reference CPU or PE fixtures are read from the source tree.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const root = process.argv[2];
if (!root) throw Error("Pass the path of an Execute --pulmu-cpu --with-tests build");
const read = file => readFileSync(join(root, file));
const processModule = new WebAssembly.Module(read("assets/process.wasm"));
const sections = WebAssembly.Module.customSections(processModule, "execute.pulmu");
assert.equal(sections.length, 1);
assert.deepEqual(WebAssembly.Module.imports(new WebAssembly.Module(sections[0])), []);
const imports = WebAssembly.Module.imports(processModule);
assert(imports.some(i => i.module === "browser" && i.name === "pulmuRun"));
assert(!imports.some(i => i.module !== "browser" || /SharedJit|kwemu/i.test(i.name)));

const run = runInThisContext(["process-services.js", "pe.js", "api-set-schema.js", "run.js"]
  .map(file => read("assets/" + file).toString("utf8")).join("\n") + "\nrunExecutable");
const exe = name => read("tests/" + name + ".exe");
const libraries = Object.fromEntries([
  "kernelbase", "ucrtbase", "combase", "mfplat", "mf", "shlwapi", "ole32", "user32", "gdi32",
  "shell32", "rpcrt4", "version", "oleaut32",
].map(name => [name + ".dll", read("assets/" + name + ".dll")]));
function execute(bytes, options = {}) {
  return run(processModule, bytes, () => {}, options);
}

let output = "";
assert.equal(run(processModule, exe("hello"), chunk => output += Buffer.from(chunk).toString(), {
  libraries: { "support.dll": read("tests/support.dll") }, commandLine: "C:\\hello.exe 테스트",
}), 42);
assert.equal(output, "Hello from process.wasm!\n");
const sparse = exe("main-stack");
sparse.writeBigUInt64LE(32n << 30n, sparse.readUInt32LE(60) + 24 + 72);
assert.equal(execute(sparse), 42);
assert.equal(execute(exe("main-stack-large")), 42);
assert.throws(() => execute(exe("main-stack-guard")), /Guest access violation.*access 2/);
assert.throws(() => execute(exe("main-stack-overflow")), error => error.ntstatus === 0xc00000fd);
assert.equal(execute(exe("kernel32-fls"), { commandLine: "!" }), 42);
console.log("Pulmu standalone process, callbacks, sparse stack, fault dispatch and FLS passed");

for (const name of [
  "pulmu", "pulmu-leaf", "pulmu-accessors", "pulmu-heap", "pulmu-alloc", "pulmu-link",
  "pulmu-crt", "pulmu-math", "pulmu-branch", "pulmu-pack", "pulmu-thunk", "pulmu-cycle",
  "pulmu-dispatch", "pulmu-guards", "pulmu-hot", "pulmu-inline", "pulmu-pages",
  "pulmu-retarget", "pulmu-vary", "guest-hotpaths", "rtl-guid", "media-foundation",
]) {
  assert.equal(execute(exe(name), { libraries }), 42, name);
  console.log(name + " passed");
}
