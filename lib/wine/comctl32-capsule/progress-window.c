/* Wine's progress.c provides the classic GDI renderer, range and
 * position semantics, keyboard-independent updates and marquee timer.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>

#define __WINE_COMCTL32_VERSION 5
#define TRACE(...) ((void)0)
#define ERR(...) ((void)0)
#define Alloc(bytes) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(bytes))
#define Free(ptr) HeapFree(GetProcessHeap(),0,(ptr))
#define COMCTL32_IsReflectedMessage(msg) ((msg)>=0x2000 && (msg)<0x4000)
#include "wine-progress.inc"

BOOL register_progress_class(void)
{
    WNDCLASSW cls={.style=CS_GLOBALCLASS|CS_HREDRAW|CS_VREDRAW,
        .lpfnWndProc=ProgressWindowProc,.cbWndExtra=sizeof(PROGRESS_INFO *),
        .hInstance=GetModuleHandleW(L"comctl32.dll"),.hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512)),
        .lpszClassName=PROGRESS_CLASSW};
    return RegisterClassW(&cls) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}
