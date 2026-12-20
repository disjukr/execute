/* Classic toolbar/rebar adapters to pinned Wine dlls/comctl32.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "wine-control-helpers.h"
#include <windowsx.h>
#include <limits.h>

#define __WINE_COMCTL32_VERSION 5
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) ARRAYSIZE(a)
#define DCX_USESTYLE 0x00010000
#define TB_UNKWN464 (WM_USER+100)
#define _TrackMouseEvent TrackMouseEvent
#define ReAlloc(p,n) ((p) ? LocalReAlloc((p),(n),LMEM_MOVEABLE|LMEM_ZEROINIT) : Alloc(n))
#define lstrcpyW(dst,src) lstrcpynW(dst,src,lstrlenW(src)+1)
#define wcsnicmp(a,b,n) (CompareStringOrdinal(a,n,b,n,TRUE)-CSTR_EQUAL)
#define abs(n) __builtin_abs(n)

typedef struct { NMHDR hdr; INT idNew, iDirection; DWORD dwReason; } NMTBWRAPHOTITEM;
static struct {
    COLORREF clr3dShadow,clrBtnText,clrBtnFace,clrBtnShadow,clrBtnHighlight,clrHighlight,clrHighlightText,clrWindow;
} comctl32_color;

static void COMCTL32_RefreshSysColors(void)
{
    comctl32_color.clrBtnText=GetSysColor(COLOR_BTNTEXT);
    comctl32_color.clrBtnFace=GetSysColor(COLOR_BTNFACE);
    comctl32_color.clrBtnHighlight=GetSysColor(COLOR_BTNHIGHLIGHT);
    comctl32_color.clrBtnShadow=GetSysColor(COLOR_BTNSHADOW);
    comctl32_color.clrHighlight=GetSysColor(COLOR_HIGHLIGHT);
    comctl32_color.clrHighlightText=GetSysColor(COLOR_HIGHLIGHTTEXT);
    comctl32_color.clr3dShadow=GetSysColor(COLOR_3DSHADOW);
    comctl32_color.clrWindow=GetSysColor(COLOR_WINDOW);
}

/* A private checkerboard in the current system colors. The browser DC
 * supports color pattern brushes but not monochrome text-color mapping. */
static HBRUSH toolbar_dither(void)
{
    COLORREF a=comctl32_color.clrBtnFace,b=comctl32_color.clrBtnHighlight;
    DWORD face=RGB(GetBValue(a),GetGValue(a),GetRValue(a));
    DWORD light=RGB(GetBValue(b),GetGValue(b),GetRValue(b));
    DWORD bits[]={face,light,light,face};
    HBITMAP bitmap=CreateBitmap(2,2,1,32,bits);
    HBRUSH pattern=bitmap ? CreatePatternBrush(bitmap) : NULL;
    if (bitmap) DeleteObject(bitmap);
    return pattern;
}

static void move_bytes(void *dst,const void *src,SIZE_T bytes)
{
    BYTE *d=dst;
    const BYTE *s=src;
    if (d<s) copy_bytes(d,s,bytes);
    else while (bytes) { --bytes; d[bytes]=s[bytes]; }
}
#define memmove move_bytes

static SIZE_T bar_strlen(const char *s)
{
    const char *p=s;
    while (*p) ++p;
    return p-s;
}
#define strlen bar_strlen

static WCHAR *bar_wcschr(WCHAR *s,WCHAR c)
{
    while (*s && *s!=c) ++s;
    return *s==c ? s : NULL;
}
#define wcschr bar_wcschr

#include "wine-bar-helpers.inc"
#define DrawEdge(dc,r,edge,flags) UITOOLS95_DrawRectEdge(dc,r,edge,flags,1)
#include "wine-toolbar.inc"
#include "wine-rebar.inc"
