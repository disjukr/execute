import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildKernelBaseModuleLookupFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-module-lookup.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  const source = join(import.meta.dirname, "probe.c");
  const cc = ["cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror", "-c", source];
  writeFileSync(join(work, "module-lookup-target.def"),
    "LIBRARY module-lookup-target.dll\nEXPORTS\nLookupValue @1\nLookupOrdinal @23 NONAME\nForwardHeap=kernelbase.GetProcessHeap\n");
  run(...cc, "-DBUILD_TARGET", "-o", "module-lookup-target.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:" + join(out, "module-lookup-target.dll"), "/implib:module-lookup-target.lib",
    "/def:module-lookup-target.def", "module-lookup-target.obj");
  writeFileSync(join(work, "api-set-module-lookup.def"),
    "LIBRARY api-ms-win-core-libraryloader-l1-1-0.dll\nEXPORTS\nGetModuleFileNameW\nGetModuleHandleW\nGetProcAddress\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "api-set-module-lookup.def", "-l", "api-set-module-lookup.lib");
  run(...cc, "-o", "kernelbase-module-lookup.obj");
  for (const [name, lib] of [["kernelbase-module-lookup", "kernelbase"], ["api-set-module-lookup", "api-set-module-lookup"]])
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-module-lookup.obj", lib + ".lib",
      "module-lookup-target.lib", "kernel32.lib");
}
