#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <limits.h>
#define DWMAPI HRESULT WINAPI
#define DWMAPI_(type) type WINAPI
#include <dwmapi.h>
#include "../../process/process-services.h"
#include "../../process/layout.h"

unsigned GuiRequest(HWND hwnd, unsigned op, unsigned arg, unsigned *reply);

#ifndef MILERR_MISMATCHED_SIZE
#define MILERR_MISMATCHED_SIZE ((HRESULT)0x88980090)
#endif

/* Execute always composites guest windows into its browser desktop. */
HRESULT WINAPI DwmIsCompositionEnabled(BOOL *enabled)
{
    if (!enabled) return E_INVALIDARG;
    *enabled = TRUE;
    return S_OK;
}

/* DWM's private query uses ARGB, unlike the ABGR immersive palette.
 * Both queries refer to the same per-user DWM preferences. */
struct colorization_parameters {
    DWORD color, afterglow, balance, afterglow_balance, blur_balance, reflection;
    BOOL opaque;
};
static DWORD color_preference(LPCWSTR name,DWORD fallback)
{
    DWORD value,size=sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\DWM",name,
            RRF_RT_REG_DWORD,NULL,&value,&size)) return fallback;
    return value;
}

HRESULT WINAPI DwmGetColorizationColor(DWORD *color,BOOL *opaque)
{
    if (!color || !opaque) return E_INVALIDARG;
    *color=color_preference(L"ColorizationColor",0xc40078d7);
    *opaque=!!color_preference(L"ColorizationOpaqueBlend",0);
    return S_OK;
}

HRESULT WINAPI DwmpGetColorizationParameters(struct colorization_parameters *params)
{
    if (!params) return E_INVALIDARG;
    DwmGetColorizationColor(&params->color,&params->opaque);
    params->afterglow=color_preference(L"ColorizationAfterglow",params->color);
    params->balance=color_preference(L"ColorizationColorBalance",89);
    params->afterglow_balance=color_preference(L"ColorizationAfterglowBalance",10);
    params->blur_balance=color_preference(L"ColorizationBlurBalance",1);
    params->reflection=color_preference(L"ColorizationGlassReflectionIntensity",0);
    return S_OK;
}

/* Same no-op as Wine dlls/dwmapi/dwmapi_main.c. The browser desktop
 * doesn't draw a separate DWM pointer-contact indicator. */
HRESULT WINAPI DwmShowContact(DWORD pointer_id, enum DWM_SHOWCONTACT showcontact)
{
    return S_OK;
}

HRESULT WINAPI DwmGetCompositionTimingInfo(HWND hwnd, DWM_TIMING_INFO *info)
{
    unsigned sample[4];
    _Static_assert(sizeof(DWM_TIMING_INFO) == 292, "DWM_TIMING_INFO Windows ABI");
    if (hwnd || !info) return E_INVALIDARG;
    if (info->cbSize != sizeof(*info)) return MILERR_MISMATCHED_SIZE;
    if (!GuiRequest(NULL, GUI_DWM_COMPOSITION_TIMING, 0, sample) || !sample[0])
        return E_NOTIMPL;
    /* Browser composition opportunities, not physical presentation. It cannot
     * observe hardware vblank, DX presents/completions or pixel counters. */
    for (unsigned i = 0; i < sizeof(*info); ++i) ((volatile BYTE *)info)[i] = 0;
    info->cbSize = sizeof(*info);
    info->qpcRefreshPeriod = sample[0];
    info->rateCompose.uiNumerator = info->rateRefresh.uiNumerator = EXECUTE_QPC_FREQUENCY;
    info->rateCompose.uiDenominator = info->rateRefresh.uiDenominator = sample[0];
    info->qpcCompose = ((QPC_TIME)sample[2] << 32) | sample[1];
    info->cFrame = sample[3]; /* Counter of actual observed callbacks. */
    return S_OK;
}

/* As in Wine, extended frame bounds are a top-level window query in device
 * pixels. Use the Execute desktop's geometry, never host Windows handles. */
HRESULT WINAPI DwmGetWindowAttribute(HWND hwnd, DWORD attr, PVOID value, DWORD size)
{
    unsigned geometry[4];
    if (attr == DWMWA_CLOAKED || attr == DWMWA_CLOAK) {
        if (!value || size != sizeof(DWORD)) return E_INVALIDARG;
        unsigned query=GUI_DWM_CLOAK;
#ifdef EXECUTE_TEST_DWM_OWNED_CLOAK_REASON
        if (attr==DWMWA_CLOAKED) query=DWM_CLOAK_OWNED_REASON_FIXTURE;
#endif
        if (!GuiRequest(hwnd, GUI_DWM_GET_SETTING, query, geometry)) return E_HANDLE;
        if (attr == DWMWA_CLOAK) return E_INVALIDARG;
        *(DWORD *)value = geometry[0];
        return S_OK;
    }
    if (attr == DWMWA_TRANSITIONS_FORCEDISABLED || attr == DWMWA_NONCLIENT_RTL_LAYOUT ||
        attr == DWMWA_DISALLOW_PEEK || attr == DWMWA_EXCLUDED_FROM_PEEK) {
        if (!value || size != sizeof(BOOL)) return E_INVALIDARG;
        /* A valid HWND still yields E_INVALIDARG: these native attributes are write-only. */
        return GuiRequest(hwnd, GUI_IS_WINDOW, 0, geometry) ? E_INVALIDARG : E_HANDLE;
    }
    if (attr == DWMWA_CAPTION_BUTTON_BOUNDS || attr == DWMWA_VISIBLE_FRAME_BORDER_THICKNESS) {
        BOOL buttons = attr == DWMWA_CAPTION_BUTTON_BOUNDS;
        if (buttons && size < sizeof(RECT)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        if (!value || (!buttons && size != sizeof(UINT))) return E_INVALIDARG;
        if (!GuiRequest(hwnd, GUI_DWM_GET_CHROME, buttons ? DWM_CHROME_CAPTION_BUTTONS : DWM_CHROME_VISIBLE_BORDER,
                        geometry)) return E_HANDLE;
        if (buttons)
            *(RECT *)value = (RECT){(LONG)geometry[0], (LONG)geometry[1], (LONG)geometry[2], (LONG)geometry[3]};
        else *(UINT *)value = geometry[0];
        return S_OK;
    }
    if (attr == DWMWA_USE_IMMERSIVE_DARK_MODE || attr == DWMWA_WINDOW_CORNER_PREFERENCE) {
        if (!value || size != sizeof(DWORD)) return E_INVALIDARG;
        unsigned op = attr == DWMWA_USE_IMMERSIVE_DARK_MODE ? GUI_DWM_DARK_MODE : GUI_DWM_CORNER_PREFERENCE;
        if (!GuiRequest(hwnd, GUI_DWM_GET_SETTING, op, geometry)) return E_HANDLE;
        *(DWORD *)value = geometry[0];
        return S_OK;
    }
    if (attr == DWMWA_CAPTION_COLOR || attr == DWMWA_TEXT_COLOR || attr == DWMWA_BORDER_COLOR)
        return E_INVALIDARG; /* The native getters do not expose these colors. */
    if (!GuiRequest(hwnd, GUI_DWM_FRAME_BOUNDS, 0, geometry)) return E_HANDLE;
    if (attr != DWMWA_EXTENDED_FRAME_BOUNDS) return E_NOTIMPL;
    if (!value) return E_INVALIDARG;
    if (size < sizeof(RECT)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    *(RECT *)value = (RECT){(LONG)geometry[0], (LONG)geometry[1],
                           (LONG)geometry[2], (LONG)geometry[3]};
    return S_OK;
}

/* Wine's generic setter is a stub. Handle the chrome we actually draw in
 * Execute; unsupported attributes must not report a successful change. */
HRESULT WINAPI DwmSetWindowAttribute(HWND hwnd, DWORD attr, LPCVOID value, DWORD size)
{
    unsigned op;
    switch (attr) {
    case DWMWA_CLOAK: op = GUI_DWM_CLOAK; break;
    case DWMWA_CLOAKED: { /* Query-only. */
        unsigned state[4];
        if (!value || size != sizeof(DWORD)) return E_INVALIDARG;
        return GuiRequest(hwnd, GUI_DWM_GET_SETTING, GUI_DWM_CLOAK, state) && state[1] ? E_INVALIDARG : E_HANDLE;
    }
    case DWMWA_EXCLUDED_FROM_PEEK: op = GUI_DWM_EXCLUDED_FROM_PEEK; break;
    case DWMWA_DISALLOW_PEEK: op = GUI_DWM_DISALLOW_PEEK; break;
    case DWMWA_NONCLIENT_RTL_LAYOUT: op = GUI_DWM_NONCLIENT_RTL; break;
    case DWMWA_TRANSITIONS_FORCEDISABLED: op = GUI_DWM_DISABLE_TRANSITIONS; break;
    case DWMWA_USE_IMMERSIVE_DARK_MODE: op = GUI_DWM_DARK_MODE; break;
    case DWMWA_CAPTION_COLOR: op = GUI_DWM_CAPTION_COLOR; break;
    case DWMWA_TEXT_COLOR: op = GUI_DWM_TEXT_COLOR; break;
    case DWMWA_BORDER_COLOR: op = GUI_DWM_BORDER_COLOR; break;
    case DWMWA_WINDOW_CORNER_PREFERENCE: op = GUI_DWM_CORNER_PREFERENCE; break;
    default: return E_NOTIMPL;
    }
    if (!value || size != sizeof(DWORD)) return E_INVALIDARG;
    DWORD data = *(const DWORD *)value;
    if (op == GUI_DWM_CLOAK || op == GUI_DWM_DARK_MODE || op == GUI_DWM_DISABLE_TRANSITIONS ||
        op == GUI_DWM_NONCLIENT_RTL || op == GUI_DWM_DISALLOW_PEEK || op == GUI_DWM_EXCLUDED_FROM_PEEK) {
        data = !!data; /* BOOL accepts any nonzero value. */
    } else if (op == GUI_DWM_CORNER_PREFERENCE) {
        if (data > DWMWCP_ROUNDSMALL) return E_INVALIDARG;
    } else if ((data & 0xff000000) && data != DWMWA_COLOR_DEFAULT &&
               (op != GUI_DWM_BORDER_COLOR || data != DWMWA_COLOR_NONE)) {
        return E_INVALIDARG;
    }
    unsigned reply[4];
    return GuiRequest(hwnd, op, data, reply) ? S_OK : E_HANDLE;
}

/* Wine currently stubs this call. Send all four signed pixel margins to
 * the browser compositor; no Windows host handle or native glass is used. */
HRESULT WINAPI DwmExtendFrameIntoClientArea(HWND hwnd, const MARGINS *margins)
{
    if (!margins) return E_INVALIDARG;
    return GuiRequest(hwnd, GUI_DWM_EXTEND_FRAME, 0, (unsigned *)margins) ? S_OK : E_INVALIDARG;
}

/* The ordinary compositor does not consume Win32 non-client messages.
 * The private opted-in slice handles only real caption-button geometry. */
BOOL WINAPI DwmDefWindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, LRESULT *result)
{
#ifdef EXECUTE_TEST_DWM_CAPTION_HIT
    unsigned reply[4];
    if (!hwnd || (ULONG_PTR)hwnd>UINT_MAX || !result || message!=WM_NCHITTEST ||
        !GuiRequest(hwnd, GUI_DWM_CAPTION_HIT_FIXTURE, (unsigned)(ULONG_PTR)lparam, reply)) return FALSE;
    switch (reply[0]) {
    case HTMINBUTTON: case HTMAXBUTTON: case HTCLOSE:
        *result=(LRESULT)reply[0];
        return TRUE;
    }
#endif
    return FALSE;
}
