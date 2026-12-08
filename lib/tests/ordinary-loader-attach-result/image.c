/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

BOOL WINAPI Entry(HINSTANCE image,DWORD reason,void *reserved)
{
#if REJECT_PROCESS_ATTACH
    return reason!=DLL_PROCESS_ATTACH;
#else
    return TRUE;
#endif
}
