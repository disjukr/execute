// SPDX-License-Identifier: MIT
// Run only against the supplied --with-tests build.
// No compiler, reference CPU or PE fixtures are read from the source tree.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInNewContext, runInThisContext } from "node:vm";
import { checkBuiltinLeaves } from "./pulmu-leaves.mjs";

const root = process.argv[2];
if (!root) throw Error("Pass the path of an Execute --with-tests build");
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
assert(imports.every(i => i.module === "browser"));
assert.deepEqual(WebAssembly.Module.exports(processModule).filter(e=>e.kind==="table")
  .map(e=>e.name).sort(), ["__indirect_function_table","pulmuChains"]);

const {runExecutable:run,createPulmuProcessor} = runInThisContext(["process-services.js", "pe.js", "api-set-schema.js", "run.js"]
  .map(file => read("assets/" + file).toString("utf8")).join("\n") + "\n({runExecutable,createPulmuProcessor})");

// Switch frames and threading modes, then modify warm code. Exercise
// the same call sequence as execute_x64_run, including the linked prefix.
for (const offload of [false, true]) {
  const memory = new WebAssembly.Memory({initial:2n, maximum:2n, address:"i64", shared:true});
  const data = new Uint32Array(memory.buffer, 16384, 1), code = new Uint8Array(memory.buffer, 8192, 64);
  const pc = 0x401000n, address = 0x302000n;
  // mov eax,[rbx] / add eax,step / mov [rbx],eax / jmp back
  code.set(Buffer.from("8b0383c0018903ebf7","hex"));
  let epoch = 1n;
  const chains = new Map();
  const core = {
    pulmuEpoch:() => epoch, pulmuChains:chains,
    pulmuPage(va, access) {
      const base = va & ~4095n;
      if (base === pc && access === 4) return 8192n;
      if (base === address && (access === 1 || access === 2)) return 16384n;
      return -1n;
    },
  };
  // Hold each initial translation until the first multi-threaded call.
  const optimize = offload && runInThisContext("(()=>{let onmessage;\n" +
    read("assets/pulmu-compiler-worker.js") + "\nreturn createPulmuOptimizer;})()")(compilerModule);
  const jobs = [], active = [];
  function baseline(message, finish) {
    jobs.push(message);
    active.push(() => finish(optimize(message)));
    return {};
  }
  baseline.offload = true;
  baseline.depth = () => active.length;
  const options = offload ? {jit:{baseline}} : {};
  const execute = createPulmuProcessor(processModule, core, memory, 2n, String, options);
  let total = 0, warm = 0;
  for (const [offset, compat, sole, n, step] of [
    [0,0,1,257,1], [0,0,1,50,1], [1024,0,0,205,1], [0,0,1,1,1],
    [0,1,1,256,1], [0,1,1,50,1], [1024,1,0,293,1], [0,1,1,1,1],
    [1024,0,0,129,3], [0,1,0,778,3], [0,0,1,811,3],
  ]) {
    const regs = new BigUint64Array(memory.buffer, offset, 128);
    const inactive = new BigUint64Array(memory.buffer, 1024 - offset, 128);
    const previous = inactive.slice();
    regs.fill(0n);
    regs[16] = pc;
    regs[3] = address;
    regs[126] = 4096n;
    regs[127] = 192n;
    if (code[4] !== step) {
      code[4] = step;
      ++epoch;
    }
    if (!sole) while (active.length) active.shift()();
    const count = 4n * BigInt(n), mode = compat | (sole << 1), frame = BigInt(offset);
    const prefix = chains.get(mode)?.(frame, count, epoch, pc) ?? 0n;
    if (prefix) ++warm;
    if (prefix !== count) assert.equal(execute(frame, count, compat, sole, prefix, epoch), count);
    total += step * n;
    assert.deepEqual(inactive, previous);
    assert.equal(data[0], total);
    assert.equal(regs[0], BigInt(total));
    assert.equal(regs[16], pc);
    assert.equal(regs[124], 0n);
    assert.equal(typeof chains.get(mode), "function");
  }
  assert(warm >= 2);
  if (offload) {
    // One body per address size and generation, even when a second
    // thread started before the first request completed.
    assert.deepEqual(jobs.map(j => [j.longMode,j.shared]), [
      [true,2], [false,2], [true,2], [false,2],
    ]);
    assert.equal(chains.get(0), chains.get(2));
    assert.equal(chains.get(1), chains.get(3));
  }
  assert.notEqual(chains.get(0), chains.get(1));
}

const exe = name => read("tests/" + name + ".exe");
assert.ok(exportsOf(processModule).includes("pulmuLeafReturns"));
await checkBuiltinLeaves(run,processModule,exe("pulmu-heap"));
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
console.log("Pulmu process, callbacks, sparse stack, fault dispatch and FLS passed");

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
