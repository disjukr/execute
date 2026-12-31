// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFile, spawn } from "node:child_process";
import { once } from "node:events";
import { join, resolve } from "node:path";
import { promisify } from "node:util";
import { fixture } from "../lib/tests/pulmu-moonbit-fixtures.mjs";
import { runCommand } from "../lib/build-tools.js";

const root = resolve(import.meta.dirname, "../pulmu");
const input = fixture("pulmu");
assert.equal(input.start, 0x140001000n);
assert.equal(input.entry, input.start);
const code = input.bytes.toString("hex");
const refs = [], rows = [];

// The OS reports the whole process, including the runner on Wasm targets.
async function peakMemory(pid) {
  if (process.platform !== "win32") return null;
  const cmd = `$p=Get-Process -Id ${pid} -ErrorAction SilentlyContinue; if ($p) {
    $peak=0
    while (!$p.HasExited) {
      $p.Refresh()
      $peak=[Math]::Max([long]$peak, $p.PeakWorkingSet64)
      Start-Sleep -Milliseconds 20
    }
    $peak
  }`;
  const { stdout } = await promisify(execFile)("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command", cmd],
    { windowsHide: true });
  return Number(stdout.trim()) || null;
}

for (const target of ["native", "wasm", "wasm-gc"]) {
  runCommand([process.env.MOON ?? "moon", "build", "bench", "--target", target, "--release", "--deny-warn"], root);
  const path = join(root, "_build", target, "release/build/bench/bench");
  const args = target === "native" ? [path + (process.platform === "win32" ? ".exe" : "")] :
    [process.env.MOONRUN ?? "moonrun", path + ".wasm"];
  const child = spawn(args[0], [...args.slice(1), code], { windowsHide: true, stdio: ["ignore", "pipe", "inherit"] });
  const close = once(child, "close");
  let output = "";
  child.stdout.setEncoding("utf8").on("data", text => output += text);
  const [[exitCode], peak] = await Promise.all([close, peakMemory(child.pid)]);
  assert.equal(exitCode, 0, target);
  const lines = output.trim().split(/\r?\n/);
  assert.equal(lines.length, 3, target);
  const row = { target, peakProcessMiB: peak ? +(peak / 1048576).toFixed(2) : null };
  for (const i of [0, 1]) {
    const [n, ms, total, hex] = lines[i].split(" ");
    const bytes = Buffer.from(hex, "hex");
    assert.ok(bytes.length && WebAssembly.validate(bytes));
    refs[i] ??= [total, bytes];
    assert.deepEqual([total, bytes], refs[i], target + " tier " + (i ? 3 : 1));
    row["tier" + (i ? 3 : 1) + "Us"] = +(Number(ms) * 1000 / Number(n)).toFixed(2);
  }
  const [n, ms, rax, pc] = lines[2].split(" ");
  assert.equal(n, "5000000");
  refs[2] ??= [rax, pc];
  assert.deepEqual([rax, pc], refs[2]);
  row.interpretMs = Number(ms);
  rows.push(row);
}
console.table(rows);
