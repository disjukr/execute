// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../build-tools.js";
import { buildPulmuFixture } from "./fixtures-build.js";
import { FlatCpu } from "../../pulmu/runtime/flat.mjs";

export const names = ["pulmu", "pulmu-cycle", "pulmu-hot", "pulmu-inline", "pulmu-dispatch",
  "pulmu-vary", "pulmu-retarget", "pulmu-pages", "pulmu-guards"];

export function bridge(target) {
  const root = resolve(import.meta.dirname, "../../pulmu");
  runCommand([process.env.MOON ?? "moon", "build", "bridge", "--target", target, "--release", "--deny-warn"], root);
  const mod = new WebAssembly.Module(readFileSync(join(root, "_build", target, "release/build/bridge/bridge.wasm")));
  assert.deepEqual(WebAssembly.Module.imports(mod), []);
  return mod;
}

// Only the self-contained AMD64 test programs. Do not run a host PE.
export function fixture(name) {
  const work = mkdtempSync(join(tmpdir(), "pulmu-pe-"));
  try {
    const dir = process.env.PULMU_PE_DIR ?? work;
    if (dir === work) buildPulmuFixture(process.env.ZIG ?? "zig", work, dir, name);
    const pe = readFileSync(join(dir, name + ".exe"));
    const opt = pe.readUInt32LE(60) + 24;
    assert.equal(pe.readUInt16LE(opt), 0x20b);
    const base = pe.readBigUInt64LE(opt + 24);
    const entry = base + BigInt(pe.readUInt32LE(opt + 16));
    let text, rw;
    let section = opt + pe.readUInt16LE(opt - 4);
    for (let i = 0; i < pe.readUInt16LE(opt - 18); ++i, section += 40) {
      const name = pe.toString("ascii", section, section + 8).replace(/\0.*$/, "");
      const start = base + BigInt(pe.readUInt32LE(section + 12));
      const size = pe.readUInt32LE(section + 8);
      const raw = pe.readUInt32LE(section + 20);
      const bytes = Buffer.alloc(size);
      pe.copy(bytes, 0, raw, raw + Math.min(size, pe.readUInt32LE(section + 16)));
      if (name === ".text") text = { start, bytes };
      if (name === ".data") rw = { start, bytes };
    }
    assert.ok(text && entry >= text.start && entry < text.start + BigInt(text.bytes.length));
    const dataBase = rw?.start ?? 0x400000000n;
    const data = Buffer.alloc(Math.ceil((rw?.bytes.length ?? 0) / 4096) * 4096 + 4096);
    rw?.bytes.copy(data);
    const sp = dataBase + BigInt(data.length - 248);
    return { start: text.start, bytes: text.bytes, entry, dataBase, data, sp };
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

export function initialize(mod, { start, bytes, entry, dataBase, data, sp, longMode = true }) {
  const vm = new WebAssembly.Instance(mod).exports;
  vm.begin(bytes.length, dataBase, data.length);
  bytes.forEach((b, i) => vm.putCode(i, b));
  vm.seal(start, +longMode);
  vm.put(16, entry);
  vm.put(4, sp);
  data.forEach((b, i) => { if (b) vm.putData(i, b); });
  return vm;
}

export function translated(mod, { start, bytes, entry, dataBase, data, sp, longMode = true }, options = {}) {
  const maximum = BigInt(Math.ceil((4096 + data.length) / 65536));
  const memory = new WebAssembly.Memory({ initial: maximum, maximum, shared: options.lock != null || !!options.shared, address: "i64" });
  const vm = new FlatCpu(mod, {
    memory, maximum, offset: 4096n, base: dataBase, size: BigInt(data.length), ...options,
  });
  vm.load(bytes, start, longMode);
  vm.data.set(data);
  vm.setFlags(0x202n);
  vm.put(16, entry);
  vm.put(4, sp);
  return vm;
}
