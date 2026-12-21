import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";
import { vectoredHandlers } from "./vectored-build.js";

// Keep exception records, scope callbacks and the captured CPU context in
// the AMD64 guest. Wine's existing virtual unwinder reads its own PE tables.
export function buildUnwindHandlers(zig, wine, work) {
  const dir = join(wine, "dlls/ntdll");
  const signal = readText(join(dir, "signal_x86_64.c"));
  const exception = readText(join(dir, "exception.c"));
  const strings = readText(join(dir, "string.c"));
  const wide = readText(join(dir, "wcstring.c"));
  function through(s, first, end, offset = 0) {
    const start = indexOf(s, first, offset);
    return s.slice(start, indexOf(s, end, start) + end.length);
  }
  const functionBody = (s, first, offset) => through(s, first, "\n}", offset);
  const contextRestore = functionBody(signal, "void CDECL RtlRestoreContext(")
    .replace("NtContinue( context, FALSE );", "restore_guest_context( context );");
  const search = functionBody(signal, "NTSTATUS call_seh_handlers(")
    .replace("    UNWIND_HISTORY_TABLE table;", "    UNWIND_HISTORY_TABLE table = {0};")
    .replace("        status = virtual_unwind(", `        /* Execute uses the same return gate for entry points and host-to-guest
         * callbacks. The outer continuation is owned by the host scheduler. */
        if (context.Rip == EXECUTE_STARTUP_BASE + EXECUTE_GATE_OFFSET) break;
        status = virtual_unwind(`);
  const code = [
    signal.slice(0, indexOf(signal, "#ifdef __x86_64__")),
    '#define _CRTBLD', '#define __fastfail execute_unwind_header_fastfail',
    '#include "ntstatus.h"', '#include "windef.h"', '#include "winbase.h"', '#include "winternl.h"',
    '#include "wine/exception.h"', '#include "wine/asm.h"', '#include <setjmp.h>',
    `#include "${join(import.meta.dirname, "../../process/layout.h").replaceAll("\\", "/")}"`,
    '#define TRACE(...) ((void)0)', '#define ERR(...) ((void)0)',
    '#define TRACE_CONTEXT(...) ((void)0)', '#define TRACE_ON(c) 0', '#define DUMP_SCOPE_TABLE(...) ((void)0)',
    'extern void DECLSPEC_NORETURN restore_guest_context(CONTEXT *);',
    'extern void DECLSPEC_NORETURN WINAPI ExecuteTerminateCxxRaise(DWORD);',
    // Keep the unwinder self-contained even before UCRT is attached.
    '#include <stdint.h>',
    '#include <errno.h>', '#include "winnls.h"', '#undef iswspace',
    functionBody(strings,"size_t __cdecl strlen("),
    functionBody(strings,"int __cdecl strcmp("),
    '#undef tolower',
    functionBody(strings,"int __cdecl tolower("),
    functionBody(strings,"int __cdecl _strnicmp("),
    functionBody(strings,"errno_t __cdecl strcpy_s("),
    functionBody(wide,"int __cdecl _wcsicmp("),
    functionBody(wide,"size_t __cdecl wcslen("),
    functionBody(wide,"int __cdecl wcsncmp("),
    functionBody(wide,"LPWSTR __cdecl wcschr("),
    functionBody(wide,"LPWSTR __cdecl wcsrchr("),
    functionBody(wide,"size_t __cdecl wcscspn("),
    // Native NTDLL returns the start even when both strings are empty.
    functionBody(wide,"LPWSTR __cdecl wcsstr(").replace("\n    while (*str)", "\n    if (!*sub) return (WCHAR *)str;\n    while (*str)"),
    through(wide,"static const unsigned short wctypes[256]", "\n};"),
    functionBody(wide,"INT __cdecl iswctype("),
    functionBody(wide,"INT __cdecl iswspace("),
    functionBody(strings,"int __cdecl memcmp("),
    functionBody(strings,"void * __cdecl memcpy("),
    functionBody(strings,"void * __cdecl memmove("),
    functionBody(strings,"static inline void memset_aligned_32("),
    functionBody(strings,"void *__cdecl memset("),
    functionBody(readText(join(dir,"ntdll_misc.h")), "static inline BOOL is_valid_frame("),
    functionBody(exception, "void DECLSPEC_NORETURN raise_status("),
    vectoredHandlers(wine, "amd64"),
    through(signal, "struct unwind_exception_frame\n", "\n};"),
    functionBody(signal, "DWORD __cdecl unwind_exception_handler("),
    through(signal, "DWORD WINAPI call_unwind_handler(", '"ret" )'),
    functionBody(signal, "EXCEPTION_DISPOSITION WINAPI nested_exception_handler("),
    through(signal, "DWORD WINAPI call_seh_handler(", '"ret" )'),
    through(signal, "extern void * WINAPI call_consolidate_callback(", '"ret")'),
    `static NTSTATUS virtual_unwind(ULONG type, DISPATCHER_CONTEXT *dispatch, CONTEXT *context)
{
    ULONG_PTR stack = context->Rsp;
    if (!is_valid_frame(stack) || !context->Rip) return STATUS_BAD_STACK;
    dispatch->ControlPc = context->Rip;
    dispatch->ScopeIndex = 0;
    dispatch->ImageBase = 0;
    dispatch->FunctionEntry = RtlLookupFunctionEntry(context->Rip, &dispatch->ImageBase, dispatch->HistoryTable);
    dispatch->LanguageHandler = RtlVirtualUnwind(type, dispatch->ImageBase, context->Rip, dispatch->FunctionEntry,
            context, &dispatch->HandlerData, &dispatch->EstablisherFrame, NULL);
    return context->Rsp > stack && context->Rsp <= (ULONG_PTR)NtCurrentTeb()->Tib.StackBase ?
        STATUS_SUCCESS : STATUS_BAD_STACK;
}`,
    search,
    `void WINAPI execute_dispatch_guest_raise(EXCEPTION_RECORD *record, CONTEXT *context)
{
    const DWORD code = record->ExceptionCode;
    NTSTATUS status = STATUS_SUCCESS;
    if (call_vectored_handlers(&vectored_exception_handlers, record, context) != EXCEPTION_CONTINUE_EXECUTION)
        status = call_seh_handlers(record, context);
    if (status == STATUS_SUCCESS)
    {
        if (record->ExceptionFlags & EXCEPTION_NONCONTINUABLE)
            raise_status(STATUS_NONCONTINUABLE_EXCEPTION, record);
        call_vectored_handlers(&vectored_continue_handlers, record, context);
        restore_guest_context(context);
    }
    if (code == 0xe06d7363)
        ExecuteTerminateCxxRaise(status == STATUS_UNHANDLED_EXCEPTION ? code : status);
}`,
    contextRestore,
    functionBody(signal, "void WINAPI RtlUnwindEx("),
    functionBody(readText(join(dir,"unwind.c")), "void WINAPI RtlUnwind("),
  ].join("\n");
  writeFileSync(join(work,"unwind-handlers.c"),code);
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-funwind-tables","-fno-optimize-sibling-calls",
    "-ffreestanding","-fno-builtin","-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-D__WINE_PE_BUILD",
    "-I",join(wine,"include"),"-c","unwind-handlers.c","-o","unwind-handlers.obj"],work);
  runCommand([zig,"cc","-target","x86_64-windows-msvc","-c",join(import.meta.dirname,"restore-context.S"),
    "-o","restore-context.obj"],work);
  return ["unwind-handlers.obj","restore-context.obj"];
}
