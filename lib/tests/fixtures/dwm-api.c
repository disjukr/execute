#include <windows.h>
#include <dwmapi.h>

void start(void)
{
    const HWND live = (HWND)(UINT_PTR)1, invalid = (HWND)(UINT_PTR)2;
    BOOL enabled = FALSE;
    if (DwmIsCompositionEnabled(&enabled) != S_OK || !enabled ||
        DwmIsCompositionEnabled(NULL) != E_INVALIDARG) ExitProcess(1);
    RECT rect = {0};
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)) != S_OK ||
        rect.left != -17 || rect.top != 26 || rect.right != 223 || rect.bottom != 186) ExitProcess(2);
    if (DwmGetWindowAttribute(invalid, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)) != E_HANDLE)
        ExitProcess(3);
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)-1) !=
        HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) ExitProcess(4);
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, NULL, sizeof(rect)) != E_INVALIDARG ||
        DwmGetWindowAttribute(live, 0xffff, &rect, sizeof(rect)) != E_NOTIMPL) ExitProcess(5);
    LRESULT untouched = 17;
    if (DwmDefWindowProc(live, WM_NCHITTEST, 0, 0, &untouched) || untouched != 17) ExitProcess(6);
    ExitProcess(42);
}
