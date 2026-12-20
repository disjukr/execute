#define _UXTHEME_
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <vfwmsgs.h>

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-uxtheme-metrics.inc"
#include "wine-window-theme.inc"

#include "uxtheme-animation.h"

/* Only AMAP handles can be opened on the classic desktop. They have no
 * control properties. Preserve output buffers on a failed lookup. */
static HRESULT control_property(HTHEME theme)
{
    if (!theme) return E_HANDLE;
    UINT type=LOWORD((ULONG_PTR)theme)%THEME_CLASSES;
    HRESULT hr=check_animation(theme,type,NULL,0);
    return FAILED(hr) ? hr : E_PROP_ID_UNSUPPORTED;
}

HRESULT WINAPI GetThemeBackgroundContentRect(HTHEME theme,HDC dc,int part,int state,
                                             const RECT *bounds,RECT *content)
{
    return control_property(theme);
}

HRESULT WINAPI GetThemePartSize(HTHEME theme,HDC dc,int part,int state,RECT *bounds,
                                enum THEMESIZE mode,SIZE *size)
{
    return control_property(theme);
}

HRESULT WINAPI GetThemeFont(HTHEME theme,HDC dc,int part,int state,int property,LOGFONTW *font)
{
    return control_property(theme);
}

HRESULT WINAPI GetThemeTransitionDuration(HTHEME theme,int part,int from,int to,int property,DWORD *duration)
{
    if (!duration || from<1 || to<1) return E_INVALIDARG;
    HRESULT hr=control_property(theme);
    if (hr==E_PROP_ID_UNSUPPORTED) *duration=0;
    return hr;
}

HRESULT WINAPI DrawThemeTextEx(HTHEME theme,HDC dc,int part,int state,LPCWSTR text,int count,DWORD flags,
    RECT *bounds,const DTTOPTS *options)
{
    return E_HANDLE; /* Wine draw.c rejects an absent theme before drawing. */
}

BOOL WINAPI IsThemeActive(void) { return FALSE; }
BOOL WINAPI IsAppThemed(void) { return FALSE; }
HRESULT WINAPI DrawThemeBackground(HTHEME theme, HDC dc, int part, int state, const RECT *bounds, const RECT *clip)
{
    return E_HANDLE;
}

/* Immersive colors are available even when classic HWND controls do not
 * have a visual style. Colors are opaque COLORREFs, with red in the low byte. */
struct color_preference { DWORD start, accent; };
static const WCHAR *names[] = {
    L"SystemAccent", L"SystemAccentLight3", L"SystemAccentLight2", L"SystemAccentLight1",
    L"SystemAccent", L"SystemAccentDark1", L"SystemAccentDark2", L"SystemAccentDark3",
    L"SystemBackground", L"SystemForeground", L"SystemHighlight", L"SystemHighlightText",
    L"SystemDisabledText", L"SystemWindow", L"SystemWindowText", L"SystemButtonFace",
    L"SystemButtonText", L"SystemHotlight"
};
static const int system_colors[] = { COLOR_WINDOW,COLOR_WINDOWTEXT,COLOR_HIGHLIGHT,COLOR_HIGHLIGHTTEXT,
    COLOR_GRAYTEXT,COLOR_WINDOW,COLOR_WINDOWTEXT,COLOR_BTNFACE,COLOR_BTNTEXT,COLOR_HOTLIGHT };
static const DWORD default_palette[]={0xffd8a6,0xedb976,0xe39c42,0xd77800,0x9e5a00,0x754200,0x422600};
static DWORD palette[7];
static LONG ready;

static DWORD preference(LPCWSTR name, DWORD fallback)
{
    DWORD n, size=sizeof(n);
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            name,RRF_RT_REG_DWORD,NULL,&n,&size) ? fallback : n;
}
/* The ordinal sets a process-local preference and returns the previous
 * value. It never changes the user's system theme. */
static LONG preferred_app_mode;
int WINAPI SetPreferredAppMode(int mode)
{
    return InterlockedExchange(&preferred_app_mode,mode);
}
BOOLEAN WINAPI ShouldAppsUseDarkMode(void)
{
    switch (InterlockedCompareExchange(&preferred_app_mode,0,0)) {
    case 2: return TRUE;  /* ForceDark */
    case 3: return FALSE; /* ForceLight */
    default: return !preference(L"AppsUseLightTheme",1);
    }
}
BOOLEAN WINAPI ShouldSystemUseDarkMode(void) { return !preference(L"SystemUsesLightTheme",1); }

void WINAPI RefreshImmersiveColorPolicyState(void)
{
    DWORD colors[8], size=sizeof(colors);
    LONG err=RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
        L"AccentPalette",RRF_RT_REG_BINARY,NULL,colors,&size);
    for (UINT i=0;i<7;i++)
        InterlockedExchange((LONG *)&palette[i],0xff000000 | (!err && size>i*4+3 ? colors[i] : default_palette[i]));
    InterlockedExchange(&ready,1);
}
BOOL WINAPI GetIsImmersiveColorUsingHighContrast(void)
{
    HIGHCONTRASTW hc={sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON);
}
UINT WINAPI GetImmersiveColorTypeFromName(const WCHAR *name)
{
    if (!name) return ~0u;
    static const WCHAR prefix[]=L"Immersive";
    UINT n=0;
    while (prefix[n] && prefix[n]==name[n]) ++n;
    if (!prefix[n]) name+=n;
    for (UINT i=1;i<ARRAYSIZE(names);i++) {
        UINT j=0;
        while (name[j] && names[i][j]==name[j]) ++j;
        if (!name[j] && !names[i][j]) return i;
    }
    return ~0u;
}
const WCHAR **WINAPI GetImmersiveColorNamedTypeByIndex(UINT index)
{
    return index<ARRAYSIZE(names) ? &names[index] : NULL;
}
int WINAPI GetImmersiveUserColorSetPreference(BOOL refresh,BOOL skip)
{
    if (refresh || !ready) RefreshImmersiveColorPolicyState();
    return 0;
}
HRESULT WINAPI GetUserColorPreference(struct color_preference *colors,BOOLEAN refresh)
{
    if (!colors) return E_POINTER;
    GetImmersiveUserColorSetPreference(refresh,FALSE);
    colors->start=colors->accent=palette[3];
    return S_OK;
}
DWORD WINAPI GetColorFromPreference(const struct color_preference *colors,UINT type,BOOL ignore_contrast,UINT mode)
{
    if (type>=8 && type<ARRAYSIZE(names)) return 0xff000000|GetSysColor(system_colors[type-8]);
    if (type>7) return 0;
    if (!ignore_contrast && GetIsImmersiveColorUsingHighContrast()) return 0xff000000|GetSysColor(COLOR_HIGHLIGHT);
    if (colors && (type==0 || type==4)) return colors->accent;
    if (!ready) RefreshImmersiveColorPolicyState();
    return palette[type ? type-1 : 3];
}
DWORD WINAPI GetImmersiveColorFromColorSetEx(UINT set,UINT type,BOOL ignore_contrast,UINT mode)
{
    return GetColorFromPreference(NULL,type,ignore_contrast,mode);
}

#define WARN(...) ((void)0)
#include "wine-uxtheme-buffer.inc"

/* The DIB is local to the buffer, while the optional rectangle is in
 * target coordinates. A positive-height DIB stores its last row first. */
static HRESULT change_buffer(HPAINTBUFFER handle,const RECT *rect,BYTE alpha,BOOL clear)
{
    struct paintbuffer *buffer=get_buffer_obj(handle);
    if (!buffer) return E_INVALIDARG;
    RECT r=buffer->rect;
    if (rect && !IntersectRect(&r,rect,&buffer->rect)) return S_OK;
    if (!buffer->bits || buffer->format==BPBF_TOPDOWNMONODIB) {
        if (!clear) return E_FAIL;
        return BitBlt(buffer->memorydc,r.left,r.top,r.right-r.left,r.bottom-r.top,
                      NULL,0,0,BLACKNESS) ? S_OK : E_FAIL;
    }
    SIZE_T width=buffer->rect.right-buffer->rect.left;
    for (int y=r.top;y<r.bottom;y++) {
        int row=buffer->format==BPBF_DIB ? buffer->rect.bottom-1-y : y-buffer->rect.top;
        RGBQUAD *pixel=(RGBQUAD *)buffer->bits+row*width+(r.left-buffer->rect.left);
        for (int x=r.left;x<r.right;x++,pixel++) {
            if (clear) *pixel=(RGBQUAD){0};
            else pixel->rgbReserved=alpha;
        }
    }
    return S_OK;
}

HRESULT WINAPI BufferedPaintSetAlpha(HPAINTBUFFER buffer,const RECT *rect,BYTE alpha)
{
    return change_buffer(buffer,rect,alpha,FALSE);
}
HRESULT WINAPI BufferedPaintClear(HPAINTBUFFER buffer,const RECT *rect)
{
    return change_buffer(buffer,rect,0,TRUE);
}
