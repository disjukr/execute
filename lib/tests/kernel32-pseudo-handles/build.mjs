import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernel32PseudoHandleFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernel32-pseudo-handles.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work, "api-set-pseudo-handles.def"),
    "LIBRARY api-ms-win-core-processthreads-l1-1-0.dll\nEXPORTS\nGetCurrentThread\nGetCurrentProcess\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-pseudo-handles.def", "-l", "api-set-pseudo-handles.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernel32-pseudo-handles-probe.obj");
  for (const [name, imports] of [
    ["kernel32-pseudo-handles", []],
    ["api-set-pseudo-handles", ["api-set-pseudo-handles.lib"]],
  ])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernel32-pseudo-handles-probe.obj",
      ...imports, "kernel32.lib", "fixture-ntdll.lib");
}
