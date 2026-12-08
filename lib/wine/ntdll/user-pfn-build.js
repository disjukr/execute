import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const userPfnExports = [
  "NtdllDefWindowProc_A", "NtdllDefWindowProc_W",
  "NtdllDialogWndProc_A", "NtdllDialogWndProc_W",
  "RtlInitializeNtUserPfn", "RtlRetrieveNtUserPfn", "RtlResetNtUserPfn",
];

// This Wine code calls WNDPROCs directly. Compile it as guest PE code so
// function pointers and static data stay in the application's address space,
// not in the host Wasm function table.
export function buildUserPfn(zig, wine, work) {
  const rtl = readText(join(wine, "dlls/ntdll/rtl.c"));
  const start = indexOf(rtl, "static struct ntuser_client_procs_table user_procs;");
  const end = indexOf(rtl, "/* data is a place holder", start);
  const prologue = rtl.slice(0, indexOf(rtl, "#include"));
  writeFileSync(join(work, "user-pfn.c"), prologue + `
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "ntuser.h"

/* The guest NTDLL PE is freestanding and has no CRT imports. */
static void user_pfn_copy(volatile unsigned char *out, const unsigned char *in, SIZE_T len)
{
    while (len--) *out++ = *in++;
}

static void user_pfn_fill(volatile unsigned char *out, unsigned char value, SIZE_T len)
{
    while (len--) *out++ = value;
}

#define memcpy(out, in, n) user_pfn_copy((unsigned char *)(out), (const unsigned char *)(in), (n))
#define memset(out, c, n) user_pfn_fill((unsigned char *)(out), (c), (n))
` + rtl.slice(start, end));

  const obj = "user-pfn.obj";
  runCommand([
    zig, "cc", "-target", "x86_64-windows-gnu", "-O2",
    "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine, "include"),
    "-c", "user-pfn.c", "-o", obj,
  ], work);
  return obj;
}
