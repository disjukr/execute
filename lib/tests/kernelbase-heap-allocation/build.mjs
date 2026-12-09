import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";
import { apiSetHeapCase, directHeapCase, heapCasesFile } from "./cases.mjs";

export function buildKernelBaseHeapAllocationFixtures(zig, work, out) {
  copyFileSync(join(import.meta.dirname, "index.html"), join(out, "kernelbase-heap-allocation.html"));
  const run = (...args) => runCommand([zig, ...args], work);
  const cases = [directHeapCase];
  const skip = process.env.EXECUTE_SKIP_API_SET_HEAP_ALLOCATION;
  if (skip === "1" || (process.platform === "win32" && skip !== "0")) {
    console.log("SKIP building api-set-heap-allocation.exe");
  } else {
    cases.push(apiSetHeapCase);
    writeFileSync(join(work, "api-set-heap-allocation.def"),
    "LIBRARY api-ms-win-core-heap-l1-1-0.dll\nEXPORTS\nHeapAlloc\nHeapFree\nHeapReAlloc\nHeapSize\nHeapValidate\nGetProcessHeap\n");
    run("dlltool", "-m", "i386:x86-64", "-d", "api-set-heap-allocation.def", "-l", "api-set-heap-allocation.lib");
  }
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-Werror",
    "-c", join(import.meta.dirname, "probe.c"), "-o", "kernelbase-heap-allocation.obj");
  for (const name of cases) {
    const lib = name === directHeapCase ? "kernelbase" : apiSetHeapCase;
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, name + ".exe"), "kernelbase-heap-allocation.obj", lib + ".lib", "kernel32.lib", "ntdll.lib");
  }
  writeFileSync(join(out, heapCasesFile), JSON.stringify(cases));
}
