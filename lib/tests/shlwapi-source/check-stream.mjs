/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime, providers = join(runtime ?? "", "assets"), extra] = process.argv.slice(2);
if (!runtime || extra) throw Error("Usage: check-stream.mjs RUNTIME [PROVIDER_DIR]");
const work = mkdtempSync(join(tmpdir(), "execute-shcore-stream-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
const asset = name => readFileSync(join(runtime, "assets", name));
const provider = name => readFileSync(join(providers, name));

function importLibrary(name, declaration) {
  writeFileSync(join(work, "imports.def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + declaration + "\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "imports.def", "-l", name + ".lib");
}

try {
  importLibrary("kernel32", "ExitProcess");
  importLibrary("shcore", "SHCreateMemStream");
  importLibrary("shlwapi", "ShlwapiCreateMemStream @12 NONAME");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-Werror", "-c", join(import.meta.dirname, "stream.c"), "-o", "stream.obj");
  run("lld-link", "/machine:x64", "/entry:start", "/subsystem:console", "/nodefaultlib",
    "/out:stream.exe", "stream.obj", "kernel32.lib", "shcore.lib", "shlwapi.lib");

  const scripts = ["process-services.js", "threads.js", "pe.js", "api-set-schema.js", "run.js"];
  const execute = runInThisContext(scripts.map(asset).concat("runExecutable").join("\n"));
  const processModule = new WebAssembly.Module(asset("process.wasm"));
  const executable = readFileSync(join(work, "stream.exe"));
  const libraries = {
    "kernelbase.dll": asset("kernelbase.dll"),
    "shcore.dll": provider("shcore.dll"),
    "shlwapi.dll": provider("shlwapi.dll"),
  };
  assert.equal(execute(processModule, executable, () => {}, { libraries }), 42);
  console.log("Guest Shcore memory stream passed named and Shlwapi ordinal imports, copying, seeking, resizing, and release.");
} finally {
  rmSync(work, { recursive: true, force: true });
}
