/* Glue for Wine's UUID string functions. SPDX-License-Identifier: LGPL-2.1-or-later */
#define _RPCRT4_
/* Wine's input UUID is non-const in its definition; the PE ABI is identical. */
#define UuidToStringW SDK_UuidToStringW
#include <windows.h>
#include <rpc.h>
#include <rpcasync.h>
#undef UuidToStringW
#include <stdarg.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);

static BOOL uuid_random(void *output, ULONG length)
{
    return GuiRequest(NULL, GUI_GUEST_RANDOM, length, output) != 0;
}

static UUID uuid_nil;
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

/* The sole sprintf call in UuidToStringW formats a 36-character UUID. */
static int uuid_format(char *buffer, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int count = _vsnprintf(buffer, 37, format, args);
    va_end(args);
    return count;
}

#define sprintf uuid_format
#define malloc(size) HeapAlloc(GetProcessHeap(), 0, (size))
#define free(ptr) do { if (ptr) HeapFree(GetProcessHeap(), 0, (ptr)); } while (0)
#include "wine-functions.inc"
#define TRACE(...) ((void)0)
#include "wine-uuid-create.inc"
#include "rpcrt4-local-binding.h"
