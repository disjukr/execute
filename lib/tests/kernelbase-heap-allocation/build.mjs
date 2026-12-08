import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseHeapAllocationFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-heap-allocation.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work, "api-set-heap-allocation.def"),
    "LIBRARY api-ms-win-core-heap-l1-1-0.dll\nEXPORTS\nHeapAlloc\nHeapFree\nHeapReAlloc\nHeapSize\nHeapValidate\nGetProcessHeap\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-heap-allocation.def", "-l", "api-set-heap-allocation.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernelbase-heap-allocation.obj");
  for (const [name, lib] of [["kernelbase-heap-allocation", "kernelbase"], ["api-set-heap-allocation", "api-set-heap-allocation"]])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-heap-allocation.obj", lib + ".lib", "kernel32.lib", "ntdll.lib");
}
