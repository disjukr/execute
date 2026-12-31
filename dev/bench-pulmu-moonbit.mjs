// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { createServer } from "node:http";
import { join, resolve } from "node:path";
import { withDesktopBrowser } from "../lib/tests/desktop-browser.mjs";
import { fixture, names } from "../lib/tests/pulmu-moonbit-fixtures.mjs";
import { buildCompilerImage } from "../pulmu/runtime/js/build.mjs";

const root = resolve(import.meta.dirname, "../pulmu");
const files = new Map([["/", ["text/html", "<!doctype html><title>Pulmu</title>"]]]);
for (const file of ["runtime/js/compiler.mjs", "runtime/js/flat.mjs", "tier2/specialize/function-options.mjs"])
  files.set("/" + file, ["text/javascript", readFileSync(join(root, file))]);
const targets = ["wasm", "wasm-gc"];
for (const target of targets) {
  files.set("/" + target, ["application/wasm", buildCompilerImage(target)]);
}
const inputs = names.map(name => {
  const { start, bytes, entry, dataBase, data, sp } = fixture(name);
  files.set("/" + name + ".code", ["application/octet-stream", bytes]);
  files.set("/" + name + ".data", ["application/octet-stream", data]);
  return { name, start: String(start), entry: String(entry), dataBase: String(dataBase), sp: String(sp) };
});

const server = createServer((req, res) => {
  const item = files.get(req.url);
  if (!item) return res.writeHead(404).end();
  res.writeHead(200, {
    "Content-Type": item[0],
    "Cross-Origin-Opener-Policy": "same-origin",
    "Cross-Origin-Embedder-Policy": "require-corp",
  });
  res.end(item[1]);
});

async function measure(targets, inputs) {
  if (!crossOriginIsolated) throw Error("Shared memory unavailable");
  const { Compiler } = await import("/runtime/js/compiler.mjs");
  const { FlatCpu } = await import("/runtime/js/flat.mjs");
  const read = async name => new Uint8Array(await (await fetch("/" + name)).arrayBuffer());
  const rows = [];
  for (const target of targets) {
    const mod = await WebAssembly.compileStreaming(fetch("/" + target));
    const compiler = new Compiler(mod);
    for (const input of inputs) {
      const { name } = input;
      const code = await read(name + ".code"), data = await read(name + ".data");
      const base = BigInt(input.start), entry = BigInt(input.entry);
      for (const tier of [1, 2]) {
        const memory = new WebAssembly.Memory({ initial: 1n, maximum: 1n, shared: true, address: "i64" });
        const options = { maximum: 1n, base: BigInt(input.dataBase), size: BigInt(data.length), offset: 4096n, tier };
        const vm = new FlatCpu(mod, { memory, ...options });
        const begin = performance.now();
        vm.load(code, base);
        vm.put(4, BigInt(input.sp));
        vm.put(16, entry);
        vm.setFlags(0x202n);
        vm.data.set(data);
        const count = vm.run(1000000000n);
        const elapsed = performance.now() - begin;
        if (vm.get(0) !== 42n || vm.get(16) !== 0n || vm.stop() !== 1) throw Error(name + " failed");
        // Measure a separate translation to avoid taking anything out of
        // launch time, which includes late targets and Wasm instantiation.
        const start = performance.now();
        compiler.load(code, base);
        const wasm = compiler.compile([entry], 1n, { tier });
        const emit = performance.now() - start;
        rows.push({ name, target, tier, instructions: Number(count), launchMs: +elapsed.toFixed(2),
          firstModuleBytes: wasm.length, firstModuleEmitMs: +emit.toFixed(3) });
      }
    }
    // LOCK INC followed by a packed add on the resulting shared value.
    const memory = new WebAssembly.Memory({ initial: 1n, maximum: 1n, shared: true, address: "i64" });
    const cpu = new FlatCpu(mod, { memory, maximum: 1n, base: 0x400000000n, size: 4096n,
      offset: 4096n, lock: 1024n, tier: 2 });
    cpu.load(Uint8Array.of(0xf0, 0x48, 0xff, 3, 0x66, 15, 0xfc, 3), 0x1000n);
    cpu.put(16, 0x1000n);
    cpu.put(3, 0x400000000n);
    if (cpu.run(2n) !== 2n || cpu.get(26) !== 1n || cpu.getData(0) !== 1) throw Error("Shared SIMD failed");
  }
  return rows;
}

await withDesktopBrowser([server], async ({ call, until, evaluate }) => {
  const url = "http://127.0.0.1:" + server.address().port + "/";
  await call("Page.navigate", { url });
  await until(async () => (await evaluate("location.href")) === url);
  const reply = await call("Runtime.evaluate", { awaitPromise: true, returnByValue: true,
    expression: "(" + measure + ")(" + JSON.stringify(targets) + "," + JSON.stringify(inputs) + ")" });
  if (reply.exceptionDetails) throw Error(reply.exceptionDetails.exception?.description);
  const rows = reply.result.value;
  assert.equal(rows.length, targets.length * inputs.length * 2);
  for (const name of names) assert.equal(new Set(rows.filter(r => r.name === name).map(r => r.instructions)).size, 1);
  console.table(rows);
});
