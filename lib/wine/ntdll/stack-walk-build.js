import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const stackWalkExports = ["RtlWalkFrameChain", "RtlCaptureStackBackTrace"];

function functionSource(source, startMarker) {
  const start = indexOf(source, startMarker);
  return source.slice(start, indexOf(source, "\n}", start) + 2);
}

// Compile as AMD64 COFF with SEH tables so Wine can walk these frames too;
// starting inside a Wasm service would observe the wrong call stack.
export function buildStackWalk(zig, wine, work) {
  const ntdll = join(wine, "dlls/ntdll");
  const signal = readText(join(ntdll, "signal_x86_64.c"));
  let walk = functionSource(signal, "ULONG WINAPI RtlWalkFrameChain(");
  const frameCheck = functionSource(readText(join(ntdll, "ntdll_misc.h")), "static inline BOOL is_valid_frame(");
  const pinnedCall = `        if (RtlVirtualUnwind2( UNW_FLAG_NHANDLER, base, context.Rip, func, &context, NULL,
                               &data, &frame, NULL, NULL, NULL, &handler, 0 ))`;
  if (walk.split(pinnedCall).length !== 2) throw Error("Unexpected Wine x64 stack walk");
  walk = walk.replace("    PEXCEPTION_ROUTINE handler;\n", "")
    .replace("    void *data;\n", "")
    .replace("    ULONG_PTR frame, base;", "    ULONG_PTR frame, base, previous_rsp;")
    .replace(pinnedCall, `        previous_rsp = context.Rsp;
        if (ExecuteWalkUnwind(base, context.Rip, func, &context, &frame))`)
    .replace("if (!context.Rip) break;", "if (!context.Rip || context.Rsp <= previous_rsp || !is_valid_frame(context.Rsp)) break;")
    .replace("        func = RtlLookupFunctionEntry", "        if (!is_valid_frame(context.Rsp)) break;\n        func = RtlLookupFunctionEntry");

  const exceptions = readText(join(ntdll, "exception.c"));
  let capture = functionSource(exceptions, "USHORT WINAPI RtlCaptureStackBackTrace(");
  capture = capture.replace(/^    TRACE\(.*\n/m, "")
    .replace("    skip++;", `    if (skip >= 0xffffff || count > 0xffffffff - skip - 1)
    {
        if (hash_ret) *hash_ret = 0;
        return 0;
    }
    skip++;`);
  writeFileSync(join(work, "stack-walk.c"), signal.slice(0, indexOf(signal, "#ifdef __x86_64__")) + `
/* Clang emits Wine's __fastfail header definition as an external symbol. */
#define __fastfail execute_walk_header_fastfail
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#undef __fastfail
NTSYSAPI VOID WINAPI RtlCaptureContext(CONTEXT *);
NTSYSAPI RUNTIME_FUNCTION * WINAPI RtlLookupFunctionEntry(ULONG_PTR, ULONG_PTR *, UNWIND_HISTORY_TABLE *);
NTSTATUS WINAPI ExecuteWalkUnwind(ULONG_PTR, ULONG_PTR, RUNTIME_FUNCTION *, CONTEXT *, ULONG_PTR *);

${frameCheck}

${walk}

${capture}
`);
  runCommand([
    zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-funwind-tables", "-fno-optimize-sibling-calls",
    "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine, "include"),
    "-c", "stack-walk.c", "-o", "stack-walk.obj",
  ], work);
  return "stack-walk.obj";
}
