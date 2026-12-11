import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const debugPrintExports = ["DbgPrint", "DbgPrintEx", "vDbgPrintEx"];

export function buildDebugPrint(zig, wine, work) {
  const rtl = readText(join(wine,"dlls/ntdll/rtl.c"));
  const start = indexOf(rtl,"NTSTATUS WINAPIV DbgPrint(");
  const end = indexOf(rtl,"\n}",indexOf(rtl,"NTSTATUS WINAPI vDbgPrintEx("))+2;
  const code = rtl.slice(start,end).replace('vDbgPrintExWithPrefix( "", id, level, fmt, args )',
    "publish_debug_print(id, level, fmt, args)");
  writeFileSync(join(work,"guest-debug-print.c"),rtl.slice(0,indexOf(rtl,"#include")) + `
#include <windows.h>
#include <winternl.h>
#include <stdarg.h>
#include <ntstatus.h>
#include "process-services.h"

enum { DPFLTR_ERROR_LEVEL = 0 };
unsigned DebugPrintGuestRequest(unsigned, unsigned, unsigned, const char *);
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
NTSTATUS WINAPI vDbgPrintEx(ULONG, ULONG, LPCSTR, va_list);

static void format_debug_hex(char *output, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned int i = 0; i < 8; ++i)
        output[i] = digits[(value >> (28 - 4 * i)) & 15];
}

static NTSTATUS publish_debug_print(ULONG id, ULONG level, LPCSTR format, va_list args)
{
    char output[1024];
    const ULONG mask = level <= 31 ? 1u << level : level;
    if (!format) return STATUS_INVALID_PARAMETER;

    format_debug_hex(output, id);
    output[8] = ':';
    format_debug_hex(output + 9, mask);
    output[17] = ':';
    output[18] = ' ';
    /* The existing Wine AMD64 formatter interprets the guest va_list and
     * terminates short output. Reserve a last byte for truncated output. */
    _vsnprintf(output + 19, sizeof(output) - 20, format, args);
    output[sizeof(output) - 1] = 0;
    return DebugPrintGuestRequest(0, GUI_DEBUG_STRING, 1, output);
}
` + code + "\n");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-Werror","-I",join(import.meta.dirname,"../../process"),
    "-c","guest-debug-print.c","-o","guest-debug-print.obj"],work);
  return "guest-debug-print.obj";
}
