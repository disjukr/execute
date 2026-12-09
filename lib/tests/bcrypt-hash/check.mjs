/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime, bcrypt = join(runtime ?? "", "assets/bcrypt.dll"), extra] = process.argv.slice(2);
if (!runtime || extra) throw Error("Usage: check.mjs RUNTIME [BCRYPT_DLL]");
const work = mkdtempSync(join(tmpdir(), "execute-bcrypt-hash-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
const asset = name => readFileSync(join(runtime, "assets", name));

try {
  writeFileSync(join(work, "kernel32.def"), "LIBRARY kernel32.dll\nEXPORTS\nExitProcess\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "kernel32.def", "-l", "kernel32.lib");
  run("dlltool", "-m", "i386:x86-64", "-d", join(import.meta.dirname, "../../wine/dlls/bcrypt.def"), "-l", "bcrypt.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-Werror", "-c", join(import.meta.dirname, "probe.c"), "-o", "probe.obj");
  run("lld-link", "/machine:x64", "/entry:start", "/subsystem:console", "/nodefaultlib",
    "/out:probe.exe", "probe.obj", "kernel32.lib", "bcrypt.lib");

  const scripts = ["process-services.js", "threads.js", "pe.js", "api-set-schema.js", "run.js"];
  const execute = runInThisContext(scripts.map(asset).concat("runExecutable").join("\n"));
  const processModule = new WebAssembly.Module(asset("process.wasm"));
  const libraries = { "bcrypt.dll": readFileSync(bcrypt), "kernelbase.dll": asset("kernelbase.dll") };
  assert.equal(execute(processModule, readFileSync(join(work, "probe.exe")), () => {}, { libraries }), 99);
  console.log("Guest BCrypt passed seven hash vectors, reusable and incremental hashing, HMAC-SHA256, and unsupported AES status.");
} finally {
  rmSync(work, { recursive: true, force: true });
}
