// SPDX-License-Identifier: MIT
import { createHash } from "node:crypto";
import { appendFileSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../build-tools.js";

const root = resolve(import.meta.dirname, "../../pulmu");
const read = file => readFileSync(file, "utf8");
const compilerFeatures = ["--enable-gc", "--enable-reference-types", "--enable-multivalue",
  "--enable-bulk-memory", "--enable-nontrapping-float-to-int", "--enable-sign-ext",
  "--enable-tail-call", "--enable-simd"];
const executionFeatures = ["--enable-memory64", "--enable-threads", ...compilerFeatures];

function leb(n) {
  const bytes = [];
  do {
    const digit = n & 127;
    n >>>= 7;
    bytes.push(digit | (n ? 128 : 0));
  } while (n);
  return Buffer.from(bytes);
}

// MoonBit may declare an unused memory even when every object and data
// segment lives in WasmGC. Each additional worker would reserve a separate
// linear address space. A used memory cannot be removed from a valid module.
export function omitUnusedMemory(bytes) {
  for (let pos = 8; pos < bytes.length;) {
    const start = pos;
    const id = bytes[pos++];
    let length = 0, shift = 0;
    for (;;) {
      const b = bytes[pos++];
      if (b === undefined || shift > 28) throw Error("Invalid Wasm section size");
      length += (b & 127) * 2 ** shift;
      if (b < 128) break;
      shift += 7;
    }
    pos += length;
    if (id === 5) {
      const stripped = Buffer.concat([bytes.subarray(0, start), bytes.subarray(pos)]);
      return WebAssembly.validate(stripped) ? stripped : bytes;
    }
  }
  return bytes;
}

// AOT and background jobs can instantiate the compiler on its own.
// Private discovery gets a read-only view at bind time. No execution
// entry points or CPU storage are part of the compiler.
export function buildCompilerImage(target = "wasm-gc") {
  runCommand([process.env.MOON ?? "moon", "build", "compiler", "--target", target, "--release", "--deny-warn"], root);
  const image = join(root, "_build", target, "release/build/compiler/compiler.wasm");
  const work = mkdtempSync(join(tmpdir(), "pulmu-compiler-"));
  try {
    runCommand(["wat2wasm", join(root, "compiler/profile.wat"), "-o", "profile.wasm"], work);
    runCommand(["wasm-merge", image, "compiler", "profile.wasm", "profile",
      ...compilerFeatures, "-o", "linked.wasm"], work);
    runCommand(["wasm-opt", "linked.wasm", ...compilerFeatures, "--remove-exports=readProfile",
      "--remove-unused-module-elements", "-O3", "-o", "compiler.wasm"], work);
    const result = readFileSync(join(work, "compiler.wasm"));
    const bytes = target === "wasm-gc" ? omitUnusedMemory(result) : result;
    const mod = new WebAssembly.Module(bytes);
    if (WebAssembly.Module.imports(mod).length) throw Error("Unresolved Pulmu compiler import");
    return bytes;
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

export function buildPulmuCompiler(target = "wasm-gc") {
  runCommand([process.env.MOON ?? "moon", "build", "bridge", "--target", target, "--release", "--deny-warn"], root);
  const image = join(root, "_build", target, "release/build/bridge/bridge.wasm");
  if (target !== "wasm-gc") return readFileSync(image);
  // Optimize the interpreter once at build time. Enabling every Binaryen
  // feature can introduce experimental exact heap types into ordinary GC
  // modules. Keep the same target as the runtime and use binary files on
  // Windows, where stdin and stdout can translate control bytes.
  const work = mkdtempSync(join(tmpdir(), "pulmu-bridge-"));
  try {
    runCommand(["wasm-opt", image, ...compilerFeatures, "-O3",
      // Inline small register and flag helpers on the interpreter path.
      // Larger thresholds also duplicate the decoder and compiler.
      "--always-inline-max-function-size", "14", "--flexible-inline-max-function-size", "90",
      // Keep the two replay loops separate in the optimized bridge.
      "--inline-max-combined-binary-size", "8192",
      "-o", "bridge.wasm"], work);
    const result = omitUnusedMemory(readFileSync(join(work, "bridge.wasm")));
    if (!WebAssembly.validate(result)) throw Error("Invalid optimized Pulmu bridge");
    // Retain an import-free compiler for AOT and background workers.
    // The live CPU also needs the execution module, linked once for all
    // threads. Store the pair together so live reloads cannot mix ABIs.
    const execution = buildExecution(result, work);
    // Neither product generates another Tier 0. Only the standalone
    // compiler still needs to generate adapters for other memory types.
    runCommand(["wasm-opt", "live.wasm", ...compilerFeatures, "--remove-exports=build*",
      "--remove-exports=tier0*", "--remove-exports=connectTier0", "--remove-exports=bindAdapter",
      "--remove-exports=directMetric", "--remove-unused-module-elements", "-o", "compiler.wasm"], work);
    const compiler = readFileSync(join(work, "compiler.wasm"));
    return Buffer.concat([compiler, customSection("pulmu.execution", execution)]);
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

function buildExecution(bridge, work) {
  const vm = new WebAssembly.Instance(new WebAssembly.Module(bridge)).exports;
  const emit = size => {
    const bytes = Buffer.alloc(size);
    let i = 0;
    for (; i + 4 <= size; i += 4) bytes.writeInt32LE(vm.outputWord(i), i);
    for (; i < size; ++i) bytes[i] = vm.output(i);
    return bytes;
  };
  // Match the maximum of the Windows shared Memory64. Smaller memories
  // with their own lower maximum can use the same import descriptor.
  writeFileSync(join(work, "live.wasm"), bridge);
  writeFileSync(join(work, "adapter.wasm"), emit(vm.buildAdapter(262144n)));
  writeFileSync(join(work, "tier0.wasm"), emit(vm.buildTier0(262144n)));
  runCommand(["wasm-merge", "live.wasm", "bridge", "adapter.wasm", "adapter",
    "tier0.wasm", "tier0", ...executionFeatures, "-o", "linked.wasm"], work);
  // The decoder and step callbacks now have direct calls from the
  // generated loop. Do not expose either the linker hooks or emitters.
  runCommand(["wasm-opt", "linked.wasm", ...executionFeatures, "--remove-exports=build*",
    "--remove-exports=adapter", "--remove-exports=tier0*", "--remove-unused-module-elements",
    "-o", "execute.wasm"], work);
  const execution = readFileSync(join(work, "execute.wasm"));
  const module = new WebAssembly.Module(execution);
  if (WebAssembly.Module.imports(module).some(({module})=>module!=="env"))
    throw Error("Unresolved Pulmu execution import");
  return execution;
}

function customSection(key, bytes) {
  const name = Buffer.from(key);
  const section = Buffer.concat([leb(name.length), name, bytes]);
  return Buffer.concat([Buffer.of(0), leb(section.length), section]);
}

export function pulmuCompilerSection(compiler) {
  return customSection("execute.pulmu", compiler);
}

// Retain the compiler in the process module so every new thread receives
// the correct version with its normal structured-cloned process image.
export function addPulmuCpu(assets, target = "wasm-gc") {
  const compiler = buildPulmuCompiler(target);
  appendFileSync(join(assets, "process.wasm"), pulmuCompilerSection(compiler));
  return new WebAssembly.Module(compiler);
}

export function pulmuRunnerSources(processImage) {
  const runtime = ["compiler", "flat", "demand", "paged"].map(file =>
    read(join(root, "runtime", file + ".mjs")).replace(/^import .*;\r?$/gm, "").replace(/^export /gm, ""));
  const optimizer = read(join(import.meta.dirname, "pulmu-optimize.js"));
  const build = createHash("sha256").update("pulmu:memory64:pages:v1")
    .update(processImage).update(runtime[0]).update(optimizer).digest("hex");
  const worker = [
    "const pulmuBuild = " + JSON.stringify(build) + ";",
    runtime[0],
    read(join(import.meta.dirname,"pulmu-page-cache.js")).replace(/^export /gm, ""),
    optimizer.replace(/^import .*;\r?$/gm, "").replace(/^export /gm, ""),
    read(join(import.meta.dirname, "pulmu-compiler-worker.js")),
  ].join("\n");
  // Workers, desktop fixtures and the synchronous API all load run.js.
  const runner = [
    "const createPulmuProcessor = (() => {", ...runtime,
    read(join(import.meta.dirname, "pulmu-runner.js")).replace(/^export /gm, ""),
    "return createProcessor; })();",
    read(join(import.meta.dirname, "../browser/run.js")),
  ].join("\n");
  return {"pulmu-compiler-worker.js": worker, "run.js": runner};
}

export function writePulmuRunner(assets) {
  const scripts = pulmuRunnerSources(readFileSync(join(assets,"process.wasm")));
  for (const [name, script] of Object.entries(scripts)) writeFileSync(join(assets,name),script);
}
