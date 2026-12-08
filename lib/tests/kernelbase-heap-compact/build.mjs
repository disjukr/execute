import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../../build-tools.js";
import { buildBuiltins } from "../../process/builtins-pe.js";

const zig = process.env.ZIG || "zig";
const out = resolve(process.argv[2] || "build/heap-compact-tests");
const work = mkdtempSync(join(tmpdir(), "execute-heap-compact-probes-"));
const run = (...args) => runCommand([zig, ...args], work);
mkdirSync(out, {recursive: true});
try {
  buildBuiltins(zig, join(import.meta.dirname, "../../../vendor/wine"), work);
  for (const [dll, basename] of [
    ["kernelbase.dll", "heap-compact-kb"],
    ["api-ms-win-core-heap-l1-1-0.dll", "heap-compact-api-set"],
  ]) {
    writeFileSync(join(work, basename + ".def"), `LIBRARY ${dll}\nEXPORTS\nHeapCompact\nHeapWalk\n`);
    run("dlltool", "-m", "i386:x86-64", "-d", basename + ".def", "-l", basename + ".lib");
  }
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-Werror", "-c", join(import.meta.dirname,"probe.c"), "-o", "probe.obj");
  for (const basename of ["heap-compact-kb", "heap-compact-api-set"])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, basename + ".exe"), "probe.obj", basename + ".lib", "kernel32.lib", "ntdll.lib");
} finally {
  rmSync(work, {recursive: true, force: true});
}
