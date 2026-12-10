/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static unsigned *detach_count;
__declspec(dllexport) void WINAPI WatchDetach(unsigned *counter) { detach_count=counter; }

BOOL WINAPI Entry(HINSTANCE image,DWORD reason,void *reserved)
{
#if REJECT_PROCESS_ATTACH
    return reason!=DLL_PROCESS_ATTACH;
#else
    if (reason==DLL_PROCESS_DETACH && !reserved && detach_count) ++*detach_count;
    /* The same thread may query its own name through the recursive loader
       lock during a successful attach, before DllMain has returned. */
    return reason!=DLL_PROCESS_ATTACH || GetModuleHandleW(L"attach-control.dll")==image;
#endif
}
