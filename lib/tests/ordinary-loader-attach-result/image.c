/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

BOOL WINAPI Entry(HINSTANCE image,DWORD reason,void *reserved)
{
#if REJECT_PROCESS_ATTACH
    return reason!=DLL_PROCESS_ATTACH;
#else
    /* The same thread may query its own name through the recursive loader
       lock during a successful attach, before DllMain has returned. */
    return reason!=DLL_PROCESS_ATTACH || GetModuleHandleW(L"attach-control.dll")==image;
#endif
}
