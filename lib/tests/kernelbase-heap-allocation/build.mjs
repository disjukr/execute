import { copyFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseHeapAllocationFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-heap-allocation.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernelbase-heap-allocation.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
    "/out:" + join(out, "kernelbase-heap-allocation.exe"), "kernelbase-heap-allocation.obj",
    "kernelbase.lib", "kernel32.lib", "ntdll.lib");
}
