import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const resourceExports = ["RtlInitializeResource", "RtlDeleteResource",
  "RtlAcquireResourceExclusive", "RtlAcquireResourceShared", "RtlReleaseResource"];

export function buildResources(zig, wine, work) {
  const sync = readText(join(wine, "dlls/ntdll/sync.c"));
  const start = indexOf(sync, "void WINAPI RtlInitializeResource(");
  const end = indexOf(sync, "\n}", indexOf(sync, "void WINAPI RtlReleaseResource(", start)) + 2;
  // Use the ordinary guest critical section, which has no Wine debug record.
  // The semaphore handles and waits go through the same Wine server as Win32.
  const body = sync.slice(start, end)
    .replace("RtlInitializeCriticalSectionEx( &rwl->rtlCS, 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO )",
      "RtlInitializeCriticalSection( &rwl->rtlCS )")
    .replace(/^    rwl->rtlCS\.DebugInfo->Spare\[0\] = .*;$/gm, "");
  writeFileSync(join(work, "resource.c"), sync.slice(0, indexOf(sync, "#include")) + `
#define __fastfail execute_resource_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#define ERR(...) ((void)0)
#define GetCurrentThreadId() HandleToULong(NtCurrentTeb()->ClientId.UniqueThread)
DWORD WINAPI ExecuteResourceWait(HANDLE, DWORD, BOOL);
#define NtWaitForSingleObject(handle, alert, timeout) ExecuteResourceWait(handle, INFINITE, alert)
` + body);
  runCommand([zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine,"include"),
    "-c", "resource.c", "-o", "resource.obj"], work);
  return "resource.obj";
}
