/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) DWORD RetryValue(void);
static DWORD attached_after_b;

BOOL WINAPI Entry(HINSTANCE image, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH) attached_after_b = RetryValue();
    return TRUE;
}

__declspec(dllexport) DWORD ObserveRetry(void)
{
    return attached_after_b == RetryValue() ? attached_after_b : 0;
}
