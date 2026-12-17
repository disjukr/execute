import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const debugPrintExports = ["DbgPrint", "DbgPrintEx", "vDbgPrintEx", "vDbgPrintExWithPrefix"];

export function buildDebugPrint(zig, wine, work, i386 = false) {
  const stem=i386 ? "guest-debug-print32" : "guest-debug-print";
  const rtl = readText(join(wine,"dlls/ntdll/rtl.c"));
  const start = indexOf(rtl,"NTSTATUS WINAPIV DbgPrint(");
  const end = indexOf(rtl,"\n}",indexOf(rtl,"NTSTATUS WINAPI vDbgPrintEx("))+2;
  const code = rtl.slice(start,end);
  writeFileSync(join(work,stem+".c"),rtl.slice(0,indexOf(rtl,"#include")) + `
#include <windows.h>
#include <winternl.h>
#include <stdarg.h>
#include <ntstatus.h>
#include "process-services.h"

enum { DPFLTR_ERROR_LEVEL = 0 };
${i386 ? `
/* Keep the CRT optional during early NTDLL startup. Its i386 formatter
 * consumes the stack va_list in the calling guest, before crossing ABIs. */
static void format_guest(char *buf,size_t cap,const char *fmt,va_list args)
{
    HMODULE crt=GetModuleHandleW(L"msvcrt.dll");
    if (!crt) crt=LoadLibraryW(L"msvcrt.dll");
    int (__cdecl *format)(char *,size_t,const char *,va_list)=
        crt ? (void *)GetProcAddress(crt,"_vsnprintf") : NULL;
    if (format) format(buf,cap,fmt,args);
    else {
        while (cap && *fmt) { *buf++=*fmt++; cap--; }
        *buf=0;
    }
}
` : `
unsigned DebugPrintGuestRequest(unsigned, unsigned, unsigned, const char *);
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
#define format_guest _vsnprintf
`}
NTSTATUS WINAPI vDbgPrintEx(ULONG, ULONG, LPCSTR, va_list);

static void format_debug_hex(char *output, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned int i = 0; i < 8; ++i)
        output[i] = digits[(value >> (28 - 4 * i)) & 15];
}

NTSTATUS WINAPI vDbgPrintExWithPrefix(LPCSTR prefix, ULONG id, ULONG level, LPCSTR format, va_list args)
{
    char output[1024];
    const ULONG mask = level <= 31 ? 1u << level : level;
    if (!format) return STATUS_INVALID_PARAMETER;

    format_debug_hex(output, id);
    output[8] = ':';
    format_debug_hex(output + 9, mask);
    output[17] = ':';
    output[18] = ' ';
    /* Reserve a final byte for a truncated Wine format result. */
    size_t off=19;
    if (prefix)
        while (*prefix && off<sizeof(output)-1) output[off++]=*prefix++;
    if (off<sizeof(output)-1) format_guest(output + off, sizeof(output) - off - 1, format, args);
    output[sizeof(output) - 1] = 0;
    ${i386 ? "OutputDebugStringA(output);\n    return 0;" : "return DebugPrintGuestRequest(0, GUI_DEBUG_STRING, 1, output);"}
}
` + code + "\n");
  runCommand([zig,"cc","-target",i386 ? "x86-windows-gnu" : "x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-Werror","-I",join(import.meta.dirname,"../../process"),
    "-c",stem+".c","-o",stem+".obj"],work);
  return stem+".obj";
}
