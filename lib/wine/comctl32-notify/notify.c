/*
 * COMCTL32 ordinal 341, adapted from Wine dlls/comctl32/commctrl.c.
 * Copyright 1997 Dimitrie O. Paun
 *           1998 Juergen Schmied
 *           1998,2000 Eric Kohl
 *           2014-2015 Michael Müller
 *
 * This library is free software under the GNU Lesser General Public
 * License, version 2.1 or (at your option) any later version.
 */
#include <windows.h>
#include <commctrl.h>

LRESULT WINAPI execute_SendNotify(HWND target,HWND source,UINT code,NMHDR *header)
{
    if (!target) return 0;

    /* Only the owning Unicode GUI thread is supported by this diagnostic
     * capsule. No process crossing, async transport, HWND_BROADCAST or
     * DispatchMessageW substitute for the synchronous sent-message path. */
    DWORD pid=0;
    const DWORD tid=GetWindowThreadProcessId(target,&pid);
    if (!tid || pid!=GetCurrentProcessId() || tid!=GetCurrentThreadId() ||
        !IsWindowUnicode(target)) return 0;

    NMHDR local;
    UINT id;
    if (source==(HWND)(INT_PTR)-1) {
        if (!header) return 0;
        id=(UINT)header->idFrom;
    } else {
        id=source ? (UINT)GetDlgCtrlID(source) : 0;
        if (!header) header=&local;
        header->hwndFrom=source;
        header->idFrom=id;
        header->code=code;
    }
    return SendMessageW(target,WM_NOTIFY,id,(LPARAM)header);
}
