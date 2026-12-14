/* Guest bindings for Wine BCrypt's SymCrypt hash provider.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <bcrypt.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "symcrypt.h"

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(value) (sizeof(value) / sizeof((value)[0]))
SYMCRYPT_ENVIRONMENT_DEFS(WindowsUsermodeWin8_1nLater);

void *malloc(size_t size)
{
    return HeapAlloc(GetProcessHeap(), 0, size ? size : 1);
}

void *calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size) return NULL;
    size *= count;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 1);
}

void free(void *ptr)
{
    if (ptr) HeapFree(GetProcessHeap(), 0, ptr);
}

#include "wine-bcrypt-memory.inc"
#include "../../process/process-services.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#undef RtlGenRandom
/* Web Crypto accepts at most 65536 bytes per getRandomValues call. */
static BOOL guest_random(BYTE *buffer,ULONG count)
{
    while (count) {
        ULONG chunk=count>65536 ? 65536 : count;
        if (!GuiRequest(NULL,GUI_GUEST_RANDOM,chunk,(unsigned *)buffer)) return FALSE;
        buffer+=chunk;
        count-=chunk;
    }
    return TRUE;
}
#define RtlGenRandom(buffer,count) guest_random(buffer,count)
#include "wine-bcrypt-hash.inc"

#include <winternl.h>
ULONG WINAPI RtlLengthRequiredSid(ULONG);
NTSTATUS WINAPI RtlUpcaseUnicodeString(UNICODE_STRING *,const UNICODE_STRING *,BOOLEAN);
#include "wine-service-sid.inc"
