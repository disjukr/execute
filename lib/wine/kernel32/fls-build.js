import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {readText, runCommand} from "../../build-tools.js";

// Wine's kernel32 spec forwards these Win32 wrappers through kernelbase.
// Include the equivalent wrappers in the standalone guest kernel32 PE so
// any host KernelBase DLL is independent of our Wine-backed FLS storage.
const wineFls = ["FlsAlloc","FlsFree","FlsGetValue","FlsSetValue"];
export const flsExports = [...wineFls,"FlsGetValue2","TlsGetValue2"];
export const flsGuestSymbols = ["RtlFlsAlloc","RtlFlsFree","RtlFlsGetValue","RtlFlsSetValue",
  "RtlNtStatusToDosError","RtlSetLastWin32Error"];

export function buildKernel32Fls(zig, wine, work) {
  const source=path=>readText(join(wine,"dlls/kernelbase",path));
  function functionBody(text,name) {
    const part = new RegExp("^[A-Za-z][\\w *]+\\b"+name+"\\([^;{}]*\\)\\s*\\{.*?^}", "ms").exec(text);
    if (!part) throw Error("Missing Wine FLS wrapper: "+name);
    return part[0];
  }
  const thread=source("thread.c");
  writeFileSync(join(work,"wine-kernel32-fls.inc"), [
    functionBody(source("kernelbase.h"),"set_ntstatus"),
    ...wineFls.map(name=>functionBody(thread,name)),
  ].join("\n\n")+"\n");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-iquote",".","-c",join(import.meta.dirname,"fls.c"),"-o","kernel32-fls.obj"],work);
  return ["kernel32-fls.obj"];
}
