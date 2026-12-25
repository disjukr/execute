// SPDX-License-Identifier: MIT
// Run only against the supplied --pulmu-cpu --with-tests build.
// No compiler, reference CPU or PE fixtures are read from the source tree.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInNewContext, runInThisContext } from "node:vm";

const root = process.argv[2];
if (!root) throw Error("Pass the path of an Execute --pulmu-cpu --with-tests build");
const read = file => readFileSync(join(root, file));
// Exercise both orders of the broker reply and the worker's last message.
// A delayed completion must never wake another incarnation of the thread.
{
  class Worker {
    terminate() { this.closed=true; }
  }
  const {createThreadWorker,releaseThreadWorker}=runInNewContext(read("assets/server-worker.js")+
    "\n({createThreadWorker,releaseThreadWorker})",{Worker});
  const caller={mailbox:new Int32Array(new SharedArrayBuffer(8))};
  const first=createThreadWorker();
  first.suspended[0]=1;
  first.userTime.set([123n,456n]);
  first.jitNotifications[0]=2;
  const results=[];
  const reply=status=>{
    caller.mailbox[1]=status;
    Atomics.store(caller.mailbox,0,1);
    caller.restart?.();
  };
  releaseThreadWorker(caller,first,value=>results.push(value));
  const stale=caller.restart;
  assert.ok(first.closed);
  assert.deepEqual(results,[]);
  reply(0x102);
  assert.deepEqual(results,[0x102]);
  const next=createThreadWorker(first);
  assert.equal(next.suspended,first.suspended);
  assert.equal(next.userTime,first.userTime);
  assert.notEqual(next.jitNotifications,first.jitNotifications);
  assert.equal(next.jitNotifications[0],0);
  Atomics.store(caller.mailbox,0,0);
  reply(0xc0000008);
  releaseThreadWorker(caller,next,value=>results.push(value));
  assert.ok(next.closed);
  stale();
  assert.deepEqual(results,[0x102,0xc0000008]);
  assert.equal(caller.restart,undefined);
}
const processModule = new WebAssembly.Module(read("assets/process.wasm"));
const sections = WebAssembly.Module.customSections(processModule, "execute.pulmu");
assert.equal(sections.length, 1);
const compilerModule = new WebAssembly.Module(sections[0]);
assert.deepEqual(WebAssembly.Module.imports(compilerModule), []);
const packaged = WebAssembly.Module.customSections(compilerModule, "pulmu.execution");
assert.equal(packaged.length, 1);
const cpuModule = new WebAssembly.Module(packaged[0]);
const cpuImports = WebAssembly.Module.imports(cpuModule);
assert(cpuImports.every(i => i.module === "env"));
assert.deepEqual(cpuImports.filter(i => i.kind === "memory").map(i => i.name), ["memory"]);
const exportsOf = mod => WebAssembly.Module.exports(mod).map(e => e.name);
const execution = exportsOf(cpuModule), compiler = exportsOf(compilerModule);
for (const symbol of ["probeCode", "f", "runChain", "runWarm", "cpuProbe", "m0", "m9"]) {
  assert(execution.includes(symbol) && !compiler.includes(symbol), symbol);
}
for (const symbol of ["compile", "connectProfile", "sealWorker"]) {
  assert(compiler.includes(symbol) && !execution.includes(symbol), symbol);
}
for (const symbol of ["connectTier0", "restore", "save", "run", "memoryAdapter"]) {
  assert(!compiler.includes(symbol) && !execution.includes(symbol), symbol);
}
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

// Exercise the Windows exception boundary with a private copy of the
// minimal executable. The interrupted UD2 must be visible to the guest
// as STATUS_ILLEGAL_INSTRUCTION even if no handler was registered.
const illegal = exe("pulmu");
const nt = illegal.readUInt32LE(60), entry = illegal.readUInt32LE(nt+40);
const sectionsAt = nt + 24 + illegal.readUInt16LE(nt+20);
let instruction;
for (let i=0;i<illegal.readUInt16LE(nt+6);i++) {
  const section = sectionsAt+40*i, offset = entry-illegal.readUInt32LE(section+12);
  if (offset>=0 && offset+2<=illegal.readUInt32LE(section+16))
    instruction = illegal.readUInt32LE(section+20)+offset;
}
assert.notEqual(instruction,undefined);
illegal.set([0x0f,0x0b],instruction);
assert.equal(execute(illegal,{libraries})>>>0,0xc000001d);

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

const wow = {
  ...libraries,
  ...Object.fromEntries([
    "wow64host.exe", "i386-kernel32.dll", "i386-ntdll.dll", "i386-combase.dll", "i386-shell32.dll",
    "i386-ole32.dll", "i386-rpcrt4.dll", "i386-advapi32.dll", "i386-shlwapi.dll", "i386-msvcrt.dll", "i386-gdi32.dll",
  ].map(name => [name, read("assets/" + name)])),
};
const getI386Imports = () => runInNewContext(read("assets/wow64-imports.js") + "\nwow64Imports");
for (const name of [
  "legacy-string-x86", "wow64-sync", "parameterized-iid-x86", "shell-task-allocator-x86", "shlwapi-strret-x86", "wow64-actctx",
  "wow64-memory", "wow64-memory-walk", "wow64-memory-walk-wide", "wow64-clocks", "wow64-locale",
  "wow64-arithmetic", "wow64-exception", "wow64-crt", "gdi-regions32",
]) {
  assert.equal(execute(exe(name), { libraries: wow, getI386Imports, systemDllPaths: true }), 42, name);
  console.log(name + " passed");
}
