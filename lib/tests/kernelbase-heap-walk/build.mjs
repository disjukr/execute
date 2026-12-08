import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseHeapWalkFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-heap-walk.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work, "api-set-heap-walk.def"),
    "LIBRARY api-ms-win-core-heap-l1-1-0.dll\nEXPORTS\nHeapWalk\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-heap-walk.def", "-l", "api-set-heap-walk.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernelbase-heap-walk.obj");
  for (const [name, lib] of [["kernelbase-heap-walk", "kernelbase"], ["api-set-heap-walk", "api-set-heap-walk"]])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-heap-walk.obj", lib + ".lib", "kernel32.lib", "ntdll.lib");
}
