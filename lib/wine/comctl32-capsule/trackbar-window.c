/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Classic Wine trackbar for the guest's common-control class registry. */
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>
#include <stdlib.h>
#include <limits.h>

#define __WINE_COMCTL32_VERSION 5
#define TRACE(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) ARRAYSIZE(a)
#define COMCTL32_IsReflectedMessage(msg) ((msg)>=0x2000 && (msg)<0x4000)
#define Alloc(bytes) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(bytes))
#define Free(ptr) HeapFree(GetProcessHeap(),0,(ptr))
#define ReAlloc(ptr,bytes) ((ptr) ? HeapReAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(ptr),(bytes)) : Alloc(bytes))

/* floor(x+0.5) over the full signed position range. */
static LONG round_position(double pos)
{
    if (pos>=LONG_MAX) return LONG_MAX;
    if (pos<=LONG_MIN) return LONG_MIN;
    double shifted=pos+0.5;
    LONG n=(LONG)shifted;
    return n-(n>shifted);
}

static HBRUSH thumb_pattern(void)
{
    COLORREF a=GetSysColor(COLOR_3DFACE),b=GetSysColor(COLOR_3DHILIGHT);
    DWORD face=RGB(GetBValue(a),GetGValue(a),GetRValue(a));
    DWORD light=RGB(GetBValue(b),GetGValue(b),GetRValue(b));
    DWORD bits[]={face,light,light,face};
    HBITMAP bitmap=CreateBitmap(2,2,1,32,bits);
    HBRUSH brush=bitmap ? CreatePatternBrush(bitmap) : NULL;
    if (bitmap) DeleteObject(bitmap);
    return brush;
}

#include "wine-trackbar.inc"

BOOL register_trackbar_class(void)
{
    WNDCLASSW cls={.style=CS_GLOBALCLASS,.lpfnWndProc=TRACKBAR_WindowProc,
        .cbWndExtra=sizeof(TRACKBAR_INFO *),.hInstance=GetModuleHandleW(L"comctl32.dll"),
        .hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512)),.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1),
        .lpszClassName=TRACKBAR_CLASSW};
    return RegisterClassW(&cls) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}
