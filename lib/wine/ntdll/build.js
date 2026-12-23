import { compileVirtual } from "./virtual-build.js";
import { compileGuest } from "./guest-build.js";
import { writeFileSync, mkdirSync } from "node:fs";
import { join, dirname, resolve } from "node:path";
import { readText, outputOf } from "../../build-tools.js";
// Compile Wine 11.23 NTDLL translation units with the AMD64 guest data layout.

const here = import.meta.dirname;
export function compileNtdll(zig, wine, work) {
  const include = join(resolve(wine), "include");
  const dll = join(dirname(include), "dlls/ntdll");
  const overlay = join(work, "wine-include");
  mkdirSync(overlay);
  // Select the AMD64 CONTEXT type without enabling x86 assembler for the Wasm host.
  let header = readText(join(include, "winnt.h"));
  for (const [old, replacement] of [
    [
      "#ifdef __x86_64__\n\n#define CONTEXT_CONTROL CONTEXT_AMD64_CONTROL",
      "#if defined(__x86_64__) || defined(__wasm64__)\n\n#define CONTEXT_CONTROL CONTEXT_AMD64_CONTROL",
    ],
    [
      "#ifdef WINE_UNIX_LIB\n# ifdef __GNUC__\nNTSYSAPI struct _TEB",
      "#if defined(WINE_UNIX_LIB) || defined(__wasm64__)\n# ifdef __GNUC__\nNTSYSAPI struct _TEB",
    ],
    [
      "#if defined(__aarch64__) || defined(__arm64ec__)\n    register ULONG_PTR val",
      `#if defined(__wasm__)
    __builtin_trap();
#elif defined(__aarch64__) || defined(__arm64ec__)
    register ULONG_PTR val`,
    ],
  ]) {
    if (header.split(old).length - 1 !== 1) {
      throw new Error("Unexpected Wine winnt.h; use Wine 11.23");
    }
    header = header.replaceAll(old, () => replacement);
  }
  writeFileSync(join(overlay, "winnt.h"), header);
  const env = outputOf([zig, "env"]);
  const libc = join(/\.lib_dir = "([^"]+)"/.exec(env)[1], "libc/include");
  const flags = [
    zig,
    "cc",
    "-target",
    "wasm64-freestanding",
    // Keep generated critical-section names independent of the temporary
    // directory used for this build. Wine includes __FILE__ in them.
    "-ffile-prefix-map=" + work + "=generated",
    "-matomics",
    "-O2",
    "-ffreestanding",
    "-fno-builtin",
    "-fshort-wchar",
    "-D_WIN64",
    "-D__WINESRC__",
    "-D__DEFINED_wchar_t",
    "-DWINE_NO_DEBUG_MSGS",
    "-DWINE_NO_TRACE_MSGS",
    "-Wno-format",
    "-ffunction-sections",
    "-fdata-sections",
    "-include",
    join(here, "port.h"),
    "-I",
    overlay,
    "-I",
    include,
    "-isystem",
    join(libc, "x86_64-linux-musl"),
    "-isystem",
    join(libc, "generic-musl"),
  ];
  compileGuest(flags, dll, work);
  return compileVirtual(flags, join(dll, "unix"), work);
}
