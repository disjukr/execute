/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);
static DWORD attached, attaching_tid;
static DWORD image_data=0x983ab218;

BOOL WINAPI Entry(HINSTANCE image,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        if (attached || reserved || !image) return FALSE;
        attached=1;
        attaching_tid=GetCurrentThreadId();
        _cputs("image:explicit-process-attach\n");
    }
    return TRUE;
}

BOOL WINAPI Observe(DWORD expected_tid,const DWORD **data)
{
    if (attached!=1 || expected_tid!=attaching_tid || !data) return FALSE;
    *data=&image_data;
    return TRUE;
}
