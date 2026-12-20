/* SPDX-License-Identifier: GPL-2.0-or-later */
static void check_touch_registration(HWND hwnd)
{
    ULONG flags=77;
    const ULONG supported=TWF_FINETOUCH|TWF_WANTPALM;
    if (RegisterTouchWindow(NULL,4) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        IsTouchWindow(NULL,&flags) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || flags!=77)
        ExitProcess(180);
    SetLastError(518);
    if (IsTouchWindow(hwnd,&flags) || flags!=77 || !UnregisterTouchWindow(hwnd) ||
        !RegisterTouchWindow(hwnd,0) || !IsTouchWindow(hwnd,NULL) ||
        !IsTouchWindow(hwnd,&flags) || flags || GetLastError()!=518) ExitProcess(181);
    if (!RegisterTouchWindow(hwnd,supported) || RegisterTouchWindow(hwnd,4) ||
        GetLastError()!=ERROR_INVALID_FLAGS || !IsTouchWindow(hwnd,&flags) || flags!=supported ||
        !UnregisterTouchWindow(hwnd) || IsTouchWindow(hwnd,&flags) || flags!=supported ||
        !UnregisterTouchWindow(hwnd)) ExitProcess(182);
    TOUCHINPUT input={.dwID=45};
    if (GetTouchInputInfo(NULL,1,&input,sizeof(input)) || GetLastError()!=ERROR_INVALID_HANDLE ||
        GetTouchInputInfo(NULL,0,&input,sizeof(input)) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        GetTouchInputInfo(NULL,1,&input,sizeof(input)-1) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        GetTouchInputInfo(NULL,1,NULL,sizeof(input)) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        input.dwID!=45 || CloseTouchInputHandle(NULL) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(183);
}
