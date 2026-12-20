/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Registration belongs to the HWND even when there is no digitizer.
 * Distinguish a zero-flag registration from an absent property. */
static const WCHAR touch_flags_name[]=L"Execute.TouchWindowFlags";

static BOOL touch_window_access(HWND hwnd,BOOL write)
{
    DWORD thread=GetWindowThreadProcessId(hwnd,NULL);
    if (!thread) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (write && thread!=GetCurrentThreadId()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    return TRUE;
}

BOOL WINAPI RegisterTouchWindow(HWND hwnd,ULONG flags)
{
    DWORD error=GetLastError();
    if (!touch_window_access(hwnd,TRUE)) return FALSE;
    if (flags&~(TWF_FINETOUCH|TWF_WANTPALM)) { SetLastError(ERROR_INVALID_FLAGS); return FALSE; }
    if (!SetPropW(hwnd,touch_flags_name,(HANDLE)(ULONG_PTR)(flags+1))) return FALSE;
    SetLastError(error);
    return TRUE;
}

BOOL WINAPI UnregisterTouchWindow(HWND hwnd)
{
    DWORD error=GetLastError();
    if (!touch_window_access(hwnd,TRUE)) return FALSE;
    RemovePropW(hwnd,touch_flags_name);
    SetLastError(error);
    return TRUE;
}

BOOL WINAPI IsTouchWindow(HWND hwnd,PULONG flags)
{
    DWORD error=GetLastError();
    if (!touch_window_access(hwnd,FALSE)) return FALSE;
    ULONG_PTR value=(ULONG_PTR)GetPropW(hwnd,touch_flags_name);
    if (value && flags) *flags=(ULONG)value-1;
    SetLastError(error);
    return value!=0;
}

BOOL WINAPI GetTouchInputInfo(HTOUCHINPUT handle,UINT count,PTOUCHINPUT inputs,INT size)
{
    /* Mouse promotion generates WM_POINTER, never WM_TOUCH handles. */
    SetLastError(!inputs || !count || size!=sizeof(*inputs) ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL WINAPI CloseTouchInputHandle(HTOUCHINPUT handle)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
