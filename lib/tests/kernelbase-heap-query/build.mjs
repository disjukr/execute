import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseHeapQueryFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-heap-query.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work, "api-set-heap-query.def"),
    "LIBRARY api-ms-win-core-heap-l1-1-0.dll\nEXPORTS\nHeapQueryInformation\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-heap-query.def", "-l", "api-set-heap-query.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernelbase-heap-query.obj");
  for (const [name, lib] of [["kernelbase-heap-query", "kernelbase"], ["api-set-heap-query", "api-set-heap-query"]])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-heap-query.obj", lib + ".lib", "kernel32.lib", "ntdll.lib");
}
