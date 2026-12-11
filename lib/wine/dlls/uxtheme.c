#define _UXTHEME_
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <vfwmsgs.h>

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-uxtheme-metrics.inc"

/* Wine system.c does not allocate a theme handle when styles are inactive.
 * The compact desktop uses that classic mode for every guest window. */
HTHEME WINAPI OpenThemeData(HWND window,LPCWSTR classes)
{
    SetLastError(classes ? E_PROP_ID_UNSUPPORTED : E_POINTER);
    return NULL;
}

HRESULT WINAPI CloseThemeData(HTHEME theme)
{
    return E_HANDLE; /* No handle is issued in classic mode. */
}

HRESULT WINAPI DrawThemeTextEx(HTHEME theme,HDC dc,int part,int state,LPCWSTR text,int count,DWORD flags,
    RECT *bounds,const DTTOPTS *options)
{
    return E_HANDLE; /* Wine draw.c rejects an absent theme before drawing. */
}
