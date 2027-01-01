// SPDX-License-Identifier: MIT
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../../../lib/build-tools.js";

const root = resolve(import.meta.dirname, "../..");
const features = ["--enable-multimemory", "--enable-memory64", "--enable-threads",
  "--enable-multivalue", "--enable-bulk-memory", "--enable-reference-types",
  "--enable-nontrapping-float-to-int", "--enable-sign-ext", "--enable-tail-call", "--enable-simd"];

// Every CPU owns its decoder and prepared operands. The process
// Memory64 also holds a shared, pointer-free cache of decoded spans.
// Resolve all calls between the components here, once per build.
export function buildPulmuEngine({ inspect = false } = {}) {
  runCommand([process.env.MOON ?? "moon", "build", "runtime/dispatch", "tier0/generator", "--release",
    "--target", "wasm", "--deny-warn"], root);
  const work = mkdtempSync(join(tmpdir(), "pulmu-engine-"));
  try {
    const artifact = name => join(root, "_build/wasm/release/build", name, name.split("/").at(-1) + ".wasm");
    const generator = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(artifact("tier0/generator")))).exports;
    if (process.env.PULMU_X87_TRACE === "1") generator.traceX87();
    const components = [artifact("runtime/dispatch"), "engine"];
    for (const name of ["adapter", "tier0"]) {
      // Match the maximum of the Windows shared Memory64. A smaller
      // guest can instantiate the same prebuilt execution module.
      const size = generator[name](262144n);
      const file = name + ".wasm";
      writeFileSync(join(work, file), new Uint8Array(generator.state.buffer, generator.output(), size));
      components.push(file, name);
    }
    const units = {
      decoder: "tier0/decoder", memory: "runtime/memory", frame: "runtime/frame",
      cache: "tier0/cache", handlers: "tier0/emit",
      registry: "runtime/dispatch", dispatch: "runtime/dispatch",
    };
    for (const [name, directory] of Object.entries(units)) {
      const file = name + ".wasm";
      let input = join(root, directory, name + ".wat");
      if (name === "handlers") {
        const size = generator.handlers();
        const body = Buffer.from(generator.state.buffer, generator.output(), size).toString();
        const source = readFileSync(input, "utf8").replace(";; @generated", () => body);
        input = join(work, name + ".wat");
        writeFileSync(input, source);
      }
      runCommand(["wat2wasm", input, "--enable-multi-memory",
        "--enable-memory64", "--enable-threads", "--enable-tail-call", "-o", file], work);
      components.push(file, name);
    }
    runCommand(["wasm-merge", ...components, ...features, "-o", "linked.wasm"], work);
    const internal = ["start", "byte", "immediate", "position", "address",
      "planBlock", "finishBlock", "executeDecoded", "frameSse", "sseStatus",
      "copyForms", "formCount", "executeHandler", "handler*",
      "sharing", "exclusive", "trace", "epochAddress", "tagOffset", "canLease", "readSlot", "writeSlot",
      ...Array.from({length:10}, (_, i) => "t" + i),
      "cachedSplit", "enterDecode", "leaveDecode", "decodeSet", "copyDecode", "putDecode", "matchDecode",
      "sharedEpoch", "pollBudget", "selectWarm", "completeWarm", "retryWarm", "miss", "mayEnter",
      "chargeShort", "resetDispatch", "beginBody", "beginSamples", "beginWindow", "finishWindow"];
    if (!inspect) internal.push("inspect*", "operand*", "registerPage", "registerEntry",
      "targets", "releaseSlot", "resetTable", "linkBase", "refill", "account", "sampleEdge");
    // The decoder, access helpers and Tier 0 opcode loop now share one
    // module. Keep large single-caller handlers out of the dispatch loop
    // while still allowing small guards and accessors to fold into it.
    runCommand(["wasm-opt", "linked.wasm", ...features, ...internal.map(n => "--remove-exports=" + n),
      "--duplicate-import-elimination", "--remove-unused-module-elements",
      "--inline-max-combined-binary-size=8192", "-O3", "-o", "engine.wasm"], work);
    const bytes = readFileSync(join(work, "engine.wasm"));
    const module = new WebAssembly.Module(bytes);
    for (const entry of WebAssembly.Module.imports(module)) {
      if (entry.module !== "env" || (entry.kind === "function" &&
          !["page", "heat", "codeCurrent", "version", "mappingEpoch", "clock", "sample"].includes(entry.name)))
        throw Error(`Unresolved Pulmu engine import ${entry.module}.${entry.name}`);
    }
    return bytes;
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}
