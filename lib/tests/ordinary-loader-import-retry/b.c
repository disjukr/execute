/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static DWORD attached;

BOOL WINAPI Entry(HINSTANCE image, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH) attached = 0x58453231;
    return TRUE;
}

#if HAVE_RETRY_EXPORT
__declspec(dllexport) DWORD RetryValue(void) { return attached; }
#else
__declspec(dllexport) DWORD AnotherValue(void) { return attached; }
#endif
