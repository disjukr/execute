/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Reference-counted HTHEME slots by class and DPI. The generation prevents
 * a stale handle from aliasing a later open of the same class. */
enum theme_class { THEME_ANIMATIONS, THEME_TIMING, THEME_BUTTON, THEME_CLASSES };
/* Native OpenThemeDataForDpi accepts 0 through 480 inclusive. Zero shares
 * the default handle even when the desktop itself is running at 96 DPI. */
enum { THEME_MAX_DPI=480, THEME_SLOTS=(THEME_MAX_DPI+1)*THEME_CLASSES };
static struct {
    HTHEME handle;
    ULONG refs;
} theme_handles[THEME_SLOTS];
static ULONG_PTR theme_serial;
static SRWLOCK theme_lock=SRWLOCK_INIT;

static LONG theme_app_properties=STAP_ALLOW_NONCLIENT|STAP_ALLOW_CONTROLS|STAP_ALLOW_WEBCONTENT;

DWORD WINAPI GetThemeAppProperties(void)
{
    return InterlockedCompareExchange(&theme_app_properties,0,0);
}

void WINAPI SetThemeAppProperties(DWORD flags)
{
    InterlockedExchange(&theme_app_properties,flags);
}

BOOL WINAPI IsThemeActive(void)
{
    WCHAR active[4];
    DWORD size=sizeof(active);
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\ThemeManager",
        L"ThemeActive",RRF_RT_REG_SZ,NULL,active,&size) || active[0]!='0';
}

BOOL WINAPI IsAppThemed(void)
{
    return IsThemeActive() && (GetThemeAppProperties()&STAP_ALLOW_CONTROLS);
}

static UINT find_class(LPCWSTR list)
{
    while (*list) {
        LPCWSTR start=list;
        for (;*list && *list!=';';list++)
            if (list[0]==':' && list[1]==':') start=++list+1;
        int n=list-start;
        if (n==6 && CompareStringOrdinal(start,n,L"Button",6,TRUE)==CSTR_EQUAL) return THEME_BUTTON;
        if (n==10 && CompareStringOrdinal(start,n,L"Animations",10,TRUE)==CSTR_EQUAL) return THEME_ANIMATIONS;
        if (n==14 && CompareStringOrdinal(start,n,L"TimingFunction",14,TRUE)==CSTR_EQUAL) return THEME_TIMING;
        if (*list) ++list;
    }
    return THEME_CLASSES;
}

/* The Wine property stores an atom. An empty class list is an explicit
 * opt-out, unlike a NULL list which restores the default. Atom zero is not
 * storable, so cache the parsed class separately before WM_THEMECHANGED. */
static void set_override(HWND window,LPCWSTR classes)
{
    if (classes) SetPropW(window,L"ux_override",(HANDLE)(ULONG_PTR)(1+find_class(classes)));
    else RemovePropW(window,L"ux_override");
    RemovePropW(window,L"ux_open");
}

HTHEME WINAPI GetWindowTheme(HWND window)
{
    if (!window) { SetLastError(E_HANDLE); return NULL; }
    return GetPropW(window,L"ux_open");
}

static BOOL ensure_animations(void);

HTHEME WINAPI OpenThemeDataForDpi(HWND window,LPCWSTR classes,UINT dpi)
{
    if (!classes) { SetLastError(E_POINTER); return NULL; }
    if (dpi>THEME_MAX_DPI) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    ULONG_PTR override=window ? (ULONG_PTR)GetPropW(window,L"ux_override") : 0;
    UINT type=override ? (UINT)(override-1) : find_class(classes);
    if (type>=THEME_CLASSES || (type==THEME_BUTTON ? !IsThemeActive() : !ensure_animations())) {
        if (window) RemovePropW(window,L"ux_open");
        SetLastError(E_PROP_ID_UNSUPPORTED);
        return NULL;
    }
    const UINT slot=dpi*THEME_CLASSES+type;
    AcquireSRWLockExclusive(&theme_lock);
    if (!theme_handles[slot].refs) {
        if (!(++theme_serial<<16)) ++theme_serial;
        theme_handles[slot].handle=(HTHEME)((theme_serial<<16)|slot);
    }
    HTHEME result=theme_handles[slot].handle;
    theme_handles[slot].refs++;
    ReleaseSRWLockExclusive(&theme_lock);
    if (window) SetPropW(window,L"ux_open",result);
    SetLastError(ERROR_SUCCESS);
    return result;
}

HTHEME WINAPI OpenThemeData(HWND window,LPCWSTR classes)
{
    return OpenThemeDataForDpi(window,classes,0);
}

HRESULT WINAPI CloseThemeData(HTHEME theme)
{
    UINT slot=LOWORD((ULONG_PTR)theme);
    if (!theme || slot>=THEME_SLOTS) return E_HANDLE;
    HRESULT hr=E_HANDLE;
    AcquireSRWLockExclusive(&theme_lock);
    if (theme_handles[slot].handle==theme) {
        if (!--theme_handles[slot].refs) theme_handles[slot].handle=NULL;
        hr=S_OK;
    }
    ReleaseSRWLockExclusive(&theme_lock);
    return hr;
}

static HRESULT check_theme(HTHEME theme,UINT expected,void *out,DWORD size)
{
    if (!theme) return E_INVALIDARG;
    UINT slot=LOWORD((ULONG_PTR)theme);
    AcquireSRWLockShared(&theme_lock);
    BOOL valid=slot<THEME_SLOTS && theme_handles[slot].handle==theme;
    ReleaseSRWLockShared(&theme_lock);
    if (!valid) return E_HANDLE;
    if (!out && size) return E_INVALIDARG;
    if (slot%THEME_CLASSES!=expected) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return S_OK;
}


HTHEME WINAPI OpenThemeDataEx(HWND window,LPCWSTR classes,DWORD flags)
{
    return OpenThemeData(window,classes);
}

static HRESULT theme_class_id(HTHEME theme,UINT *type)
{
    if (!theme) return E_HANDLE;
    UINT id=LOWORD((ULONG_PTR)theme)%THEME_CLASSES;
    HRESULT hr=check_theme(theme,id,NULL,0);
    if (SUCCEEDED(hr)) *type=id;
    return hr;
}
