// SPDX-License-Identifier: MIT
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../build-tools.js";

const root = resolve(import.meta.dirname, "../../pulmu");
const features = ["--enable-multimemory", "--enable-memory64", "--enable-threads",
  "--enable-multivalue", "--enable-bulk-memory", "--enable-reference-types",
  "--enable-nontrapping-float-to-int", "--enable-sign-ext", "--enable-tail-call", "--enable-simd"];

// The decoder and preparation tables use private linear storage. Only
// architectural state and guest mappings live in the process Memory64.
// Resolve all calls between the components here, once per build.
export function buildPulmuEngine({ inspect = false } = {}) {
  runCommand([process.env.MOON ?? "moon", "build", "engine", "--release",
    "--target", "wasm", "--deny-warn"], root);
  const work = mkdtempSync(join(tmpdir(), "pulmu-engine-"));
  try {
    const engine = join(root, "_build/wasm/release/build/engine/engine.wasm");
    const components = [engine, "engine"];
    for (const name of ["decoder"]) {
      const file = name + ".wasm";
      runCommand(["wat2wasm", join(root, "engine", name + ".wat"), "--enable-multi-memory",
        "--enable-memory64", "--enable-threads", "--enable-tail-call", "-o", file], work);
      components.push(file, name);
    }
    runCommand(["wasm-merge", ...components, ...features, "-o", "linked.wasm"], work);
    const internal = ["start", "byte", "immediate", "position", "address"];
    if (!inspect) internal.push("inspect*");
    runCommand(["wasm-opt", "linked.wasm", ...features, ...internal.map(n => "--remove-exports=" + n),
      "--remove-unused-module-elements", "-O3", "-o", "engine.wasm"], work);
    const bytes = readFileSync(join(work, "engine.wasm"));
    const module = new WebAssembly.Module(bytes);
    for (const entry of WebAssembly.Module.imports(module)) {
      if (entry.module !== "env" || entry.kind === "function")
        throw Error(`Unresolved Pulmu engine import ${entry.module}.${entry.name}`);
    }
    return bytes;
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}
