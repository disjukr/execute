import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText, runCommand } from "../../build-tools.js";

// Keep the service numbers for private callers and WoW64. The AMD64
// exports can use the same TEB as the kernel32 accessors, entirely in PE.
const accessors = ["RtlGetLastNtStatus", "RtlGetLastWin32Error", "RtlSetLastWin32Error"];
export const ntdllTebFunctions = [...accessors, "RtlRestoreLastWin32Error", "RtlGetCurrentPeb"];

export function buildNtdllTeb(zig, wine, work) {
  const source = file => readText(join(wine, "dlls/ntdll", file));
  const error = source("error.c"), process = source("process.c");
  function body(text, name) {
    const match = new RegExp("^[\\w *]+ WINAPI " + name + "\\([^)]*\\)\\s*\\{[^{}]*^}", "m").exec(text);
    if (!match) throw Error("Missing pinned Wine TEB accessor " + name);
    return match[0];
  }
  if (!source("ntdll.spec").includes("RtlRestoreLastWin32Error(long) RtlSetLastWin32Error"))
    throw Error("Unexpected RtlRestoreLastWin32Error alias");
  writeFileSync(join(work, "ntdll-teb.c"), [
    error.slice(0, error.indexOf("#include")),
    "#define __fastfail execute_teb_header_fastfail",
    '#include "winternl.h"',
    ...accessors.map(name => body(error, name)),
    body(error, "RtlSetLastWin32Error").replace("RtlSetLastWin32Error", "RtlRestoreLastWin32Error"),
    process.slice(0, process.indexOf("#include")),
    body(process, "RtlGetCurrentPeb"),
  ].join("\n") + "\n");
  runCommand([zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-fomit-frame-pointer", "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine, "include"),
    "-c", "ntdll-teb.c", "-o", "ntdll-teb.obj"], work);
  return "ntdll-teb.obj";
}
