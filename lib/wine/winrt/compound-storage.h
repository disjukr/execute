/* Guest bindings for Wine compound storage on file and memory ILockBytes.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _OLE32_
#define _CRTBLD
#define COBJMACROS
#define CONST_VTABLE
#define WIN32_LEAN_AND_MEAN
#define __INLINE_ISEQUAL_GUID
#define __WINESRC__
#ifdef STORAGE_DEFINE_GUIDS
#include <initguid.h>
#endif
#include <windows.h>
#include <ole2.h>
#include <propidl.h>
#include <stdint.h>
#include <wchar.h>

void storage_file_snapshot(ILockBytes *iface, BOOL begin);

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define TRACE_ON(channel) 0
#define WINE_DEFAULT_DEBUG_CHANNEL(channel)
#define lstrcpyW wcscpy
#define lstrlenW wcslen
#define wcsicmp _wcsicmp

WCHAR WINAPI RtlUpcaseUnicodeChar(WCHAR);
#define towupper RtlUpcaseUnicodeChar

static inline void storage_sleep(DWORD delay)
{
    HANDLE wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (wake)
    {
        WaitForSingleObject(wake, delay);
        CloseHandle(wake);
    }
}
#define Sleep storage_sleep
