/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The built-in classes are hosted here for both versions of comctl32.
 * Decide which behavior to use at creation, while the caller's activation
 * context is still active. Do not infer this from a loaded DLL alone. */
#include <vssym32.h>

static BOOL versioned_control(LPCWSTR name)
{
    struct class_redirect { DWORD size, reserved, name_len, name_offset, module_len, module_offset; };
    ACTCTX_SECTION_KEYED_DATA data={.cbSize=sizeof(data)};
    DWORD saved=GetLastError();
    BOOL found=FindActCtxSectionStringW(0,NULL,ACTIVATION_CONTEXT_SECTION_WINDOW_CLASS_REDIRECTION,name,&data);
    SetLastError(saved);
    if (!found || data.ulLength<sizeof(struct class_redirect)) return FALSE;
    const struct class_redirect *r=data.lpData;
    if (r->module_offset>data.ulSectionTotalLength || r->module_len>data.ulSectionTotalLength-r->module_offset ||
        r->module_len!=sizeof(L"comctl32.dll")-sizeof(WCHAR)) return FALSE;
    LPCWSTR module=(LPCWSTR)((BYTE *)data.lpSectionBase+r->module_offset);
    return CompareStringOrdinal(module,r->module_len/sizeof(WCHAR),L"comctl32.dll",12,TRUE)==CSTR_EQUAL;
}

/* UXTheme imports User32. Delay loading until a themed class is created
 * and keep one module reference for the lifetime of these function pointers. */
static INIT_ONCE control_theme_once=INIT_ONCE_STATIC_INIT;
static struct {
    BOOL (WINAPI *enabled)(void);
    HANDLE (WINAPI *open)(HWND,LPCWSTR);
    HRESULT (WINAPI *close)(HANDLE);
    HRESULT (WINAPI *draw)(HANDLE,HDC,int,int,const RECT *,const RECT *);
    HRESULT (WINAPI *content)(HANDLE,HDC,int,int,const RECT *,RECT *);
    HRESULT (WINAPI *color)(HANDLE,int,int,int,COLORREF *);
} control_theme;

static BOOL CALLBACK control_theme_init(INIT_ONCE *once,void *arg,void **context)
{
    HMODULE module=LoadLibraryW(L"uxtheme.dll");
    if (!module) return FALSE;
    control_theme.enabled=(void *)GetProcAddress(module,"IsAppThemed");
    control_theme.open=(void *)GetProcAddress(module,"OpenThemeData");
    control_theme.close=(void *)GetProcAddress(module,"CloseThemeData");
    control_theme.draw=(void *)GetProcAddress(module,"DrawThemeBackground");
    control_theme.content=(void *)GetProcAddress(module,"GetThemeBackgroundContentRect");
    control_theme.color=(void *)GetProcAddress(module,"GetThemeColor");
    if (control_theme.enabled && control_theme.open && control_theme.close && control_theme.draw &&
        control_theme.content && control_theme.color) return TRUE;
    FreeLibrary(module);
    return FALSE;
}

static void control_close_theme(HWND hwnd)
{
    HANDLE theme=RemovePropW(hwnd,L"ux_control");
    if (theme && control_theme.close) control_theme.close(theme);
}

static void control_open_theme(HWND hwnd,LPCWSTR name)
{
    HIGHCONTRASTW hc={.cbSize=sizeof(hc)};
    if (!InitOnceExecuteOnce(&control_theme_once,control_theme_init,NULL,NULL) || !control_theme.enabled()) return;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON)) return;
    HANDLE theme=control_theme.open(hwnd,name);
    if (theme && !SetPropW(hwnd,L"ux_control",theme)) control_theme.close(theme);
}

static BOOL control_paint_theme(HWND hwnd,HDC dc,int part,int state,RECT *bounds)
{
    HANDLE theme=GetPropW(hwnd,L"ux_control");
    if (!theme || !control_theme.draw || FAILED(control_theme.draw(theme,dc,part,state,bounds,NULL))) return FALSE;
    COLORREF text;
    if (SUCCEEDED(control_theme.color(theme,part,state,TMT_TEXTCOLOR,&text))) SetTextColor(dc,text);
    control_theme.content(theme,dc,part,state,bounds,bounds);
    return TRUE;
}
