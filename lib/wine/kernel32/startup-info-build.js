import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {readText, runCommand} from "../../build-tools.js";

// Keep the existing service slots for ABI stability. These Wine leaf
// functions can read the AMD64 guest's own TEB and PEB without a gate.
export const tebGetters = ["GetProcessHeap", "GetCurrentProcessId", "GetCurrentThreadId"];
export const startupInfoExports = ["GetStartupInfoW"];
// Private aliases for the existing guest core gates. The Win32 implementation
// itself runs as AMD64 so its output writes use ordinary guest memory access.
export const startupInfoGuestSymbols = {
  ExecuteStartupPeb: "RtlGetCurrentPeb",
  ExecuteStartupEnter: "RtlEnterCriticalSection",
  ExecuteStartupLeave: "RtlLeaveCriticalSection",
};

export function buildKernel32StartupInfo(zig, wine, work) {
  const process = readText(join(wine, "dlls/kernelbase/process.c"));
  const part = /^void WINAPI DECLSPEC_HOTPATCH GetStartupInfoW\( STARTUPINFOW \*info \)\n\{.*?^\}/ms.exec(process);
  if (!part) throw Error("Missing pinned Wine GetStartupInfoW");
  const thread = readText(join(wine, "dlls/kernelbase/thread.c"));
  const getters = tebGetters.map(name => {
    const source = name === "GetCurrentThreadId" ? thread : process;
    const symbol = "kernelbase_" + name;
    const match = new RegExp("^(?:HANDLE|DWORD) WINAPI "+symbol+"\\(void\\)\\s*\\{[^{}]*^}", "m").exec(source);
    if (!match) throw Error("Missing Wine getter " + symbol);
    return match[0].replace(symbol, name);
  });
  writeFileSync(join(work, "kernel32-startup-info.c"), [
    process.slice(0, process.indexOf("#include")),
    '#include "winternl.h"',
    '#include "winbase.h"',
    thread.slice(0, thread.indexOf("#include")),
    ...getters,
    'PEB *WINAPI ExecuteStartupPeb(void);',
    'NTSTATUS WINAPI ExecuteStartupEnter(RTL_CRITICAL_SECTION *);',
    'NTSTATUS WINAPI ExecuteStartupLeave(RTL_CRITICAL_SECTION *);',
    // The pinned Wine ntdll/env.c lock functions enter and leave this exact
    // process-owned FastPebLock, initialized by the pinned loader.
    'static void lock_startup_peb(void) { ExecuteStartupEnter(ExecuteStartupPeb()->FastPebLock); }',
    'static void unlock_startup_peb(void) { ExecuteStartupLeave(ExecuteStartupPeb()->FastPebLock); }',
    '#define RtlGetCurrentPeb ExecuteStartupPeb',
    '#define RtlAcquirePebLock lock_startup_peb',
    '#define RtlReleasePebLock unlock_startup_peb',
    part[0],
  ].join("\n") + "\n");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-D_KERNEL32_","-I"+join(wine,"include"),
    "-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-c","kernel32-startup-info.c","-o","kernel32-startup-info.obj"],work);
  return ["kernel32-startup-info.obj"];
}
