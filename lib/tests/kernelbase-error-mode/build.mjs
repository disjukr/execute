import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseErrorModeFixtures(zig, work, out) {
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work, "api-set-error-mode.def"),
    "LIBRARY api-ms-win-core-errorhandling-l1-1-0.dll\nEXPORTS\nGetErrorMode\nSetErrorMode\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-error-mode.def", "-l", "api-set-error-mode.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-c", join(import.meta.dirname, "fixture.c"), "-o", "kernelbase-error-mode-probe.obj");
  for (const [name, lib] of [["kernelbase-error-mode", "kernelbase"], ["api-set-error-mode", "api-set-error-mode"]])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-error-mode-probe.obj", lib + ".lib", "kernel32.lib");
}
