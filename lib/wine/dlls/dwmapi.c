#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include "../../process/process-services.h"

__declspec(dllimport) unsigned GuiRequest(HWND hwnd, unsigned op, unsigned arg, unsigned *reply);

/* Execute always composites guest windows into its browser desktop. */
HRESULT WINAPI DwmIsCompositionEnabled(BOOL *enabled)
{
    if (!enabled) return E_INVALIDARG;
    *enabled = TRUE;
    return S_OK;
}

/* As in Wine, extended frame bounds are a top-level window query in device
 * pixels. Use the Execute desktop's geometry, never host Windows handles. */
HRESULT WINAPI DwmGetWindowAttribute(HWND hwnd, DWORD attr, PVOID value, DWORD size)
{
    unsigned geometry[4];
    if (!GuiRequest(hwnd, GUI_DWM_FRAME_BOUNDS, 0, geometry)) return E_HANDLE;
    if (attr != DWMWA_EXTENDED_FRAME_BOUNDS) return E_NOTIMPL;
    if (!value) return E_INVALIDARG;
    if (size < sizeof(RECT)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    *(RECT *)value = (RECT){(LONG)geometry[0], (LONG)geometry[1],
                           (LONG)geometry[2], (LONG)geometry[3]};
    return S_OK;
}

/* The browser compositor does not consume Win32 non-client messages. */
BOOL WINAPI DwmDefWindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, LRESULT *result)
{
    return FALSE;
}
