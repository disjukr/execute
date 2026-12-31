// SPDX-License-Identifier: MIT
import { createHash } from "node:crypto";
import { appendFileSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { buildPulmuEngine } from "../dispatch/build.mjs";
import { runCommand } from "../../../lib/build-tools.js";

const root = resolve(import.meta.dirname, "../..");
const read = file => readFileSync(file, "utf8");
const compilerFeatures = ["--enable-gc", "--enable-reference-types", "--enable-multivalue",
  "--enable-bulk-memory", "--enable-nontrapping-float-to-int", "--enable-sign-ext",
  "--enable-tail-call", "--enable-simd"];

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
      ...(process.env.PULMU_X87_TRACE === "1" ? [] : ["--remove-exports=traceX87"]),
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

// Ship the two independently built modules together. Each live CPU
// instantiates the same engine image, on either compiler target.
export function buildPulmuCompiler(target = "wasm-gc") {
  return Buffer.concat([buildCompilerImage(target), customSection("pulmu.execution", buildPulmuEngine())]);
}

export function customSection(key, bytes) {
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

// The microbenchmarks serve the same sources as ES modules. Production
// workers receive a classic script so they need no extra network requests.
export const pulmuWorkerModules = [
  "runtime/memory/page-key.mjs", "runtime/memory/page-cache.mjs", "runtime/profile/history.mjs",
  "tier3/promotion/profile.mjs", "tier3/promotion/feedback.mjs",
  "tier4/profile/selection.mjs", "tier4/pack/lookup.mjs", "runtime/js/pages.mjs",
  "tier2/graph.mjs", "tier3/specialize/function-options.mjs", "tier1/baseline/broker.mjs", "runtime/js/scheduler.mjs",
];

function inlineModule(file) {
  return read(join(root, file)).replace(/^import .*;\r?$/gm, "").replace(/^export /gm, "");
}

// Both classic workers start with the same scheduling and sharing code.
// Development launches can update this prefix without rebuilding Windows.
export const workerStart = "// Begin Pulmu worker modules\n";
export const workerEnd = "\n// End Pulmu worker modules";

export function pulmuWorkerSources() {
  return workerStart + pulmuWorkerModules.map(inlineModule).join("\n") + workerEnd;
}

export function pulmuRunnerSources(processImage) {
  const runtime = [
    "runtime/js/compiler.mjs", "runtime/js/engine.mjs", "runtime/js/flat.mjs",
    "tier3/promotion/candidates.mjs", "tier3/promotion/budget.mjs", "tier3/promotion/feedback.mjs",
    "tier1/baseline/demand.mjs", "tier3/trace/demand.mjs", "runtime/js/paged.mjs",
  ].map(inlineModule);
  // Keep shared pass selection in both generated programs and in the build key.
  runtime[0] = inlineModule("tier2/graph.mjs") + "\n" +
    inlineModule("tier3/specialize/function-options.mjs") + "\n" + runtime[0];
  const optimizer = read(join(import.meta.dirname, "optimize.mjs"));
  const build = createHash("sha256").update("pulmu:memory64:pages:v3")
    .update(processImage).update(runtime[0]).update(optimizer).digest("hex");
  const worker = [
    "const pulmuBuild = " + JSON.stringify(build) + ";",
    runtime[0],
    inlineModule("runtime/memory/page-cache.mjs"),
    optimizer.replace(/^import .*;\r?$/gm, "").replace(/^export /gm, ""),
    read(join(import.meta.dirname, "compiler-worker.js")),
  ].join("\n");
  // Workers, desktop fixtures and the synchronous API all load run.js.
  const runner = [
    "const createPulmuProcessor = (() => {", ...runtime,
    inlineModule("runtime/js/runner.js"),
    "return createProcessor; })();",
    read(join(import.meta.dirname, "../../../lib/browser/run.js")),
  ].join("\n");
  return {"pulmu-compiler-worker.js": worker, "run.js": runner};
}

export function writePulmuRunner(assets) {
  const scripts = pulmuRunnerSources(readFileSync(join(assets,"process.wasm")));
  for (const [name, script] of Object.entries(scripts)) writeFileSync(join(assets,name),script);
}
