static INT run_modal_box(HWND owner, UINT operation, UINT type, const void *args)
{
    BOOL restore=FALSE;
    if (owner) {
        if (GetWindowThreadProcessId(owner,NULL)!=GetCurrentThreadId()) {
            SetLastError(ERROR_INVALID_WINDOW_HANDLE);
            return 0;
        }
        owner=GetAncestor(owner,GA_ROOT);
        if (IsWindowEnabled(owner)) {
            EnableWindow(owner,FALSE);
            restore=IsWindow(owner) && !IsWindowEnabled(owner);
            if (!restore) return 0;
        }
    }
    /* As in Wine's MessageBoxIndirectW, MB_TASKMODAL without an owner
     * disables only enabled top-level windows belonging to this thread.
     * Reuse the snapshot for restoration, even if WM_ENABLE changes it. */
    HWND *disabled=NULL;
    ULONG count=0;
    if (!owner && operation==GUI_MESSAGE_BOX && (type&MB_TASKMODAL)) {
        ULONG total;
        disabled=snapshot_guest_windows(NULL,&total);
        if (!disabled) return 0;
        DWORD tid=GetCurrentThreadId();
        for (ULONG i=0;i<total;i++) {
            HWND window=disabled[i];
            if (GetWindowThreadProcessId(window,NULL)!=tid || !IsWindowEnabled(window)) continue;
            EnableWindow(window,FALSE);
            if (IsWindow(window) && !IsWindowEnabled(window)) disabled[count++]=window;
        }
    }
    const UINT result=GuiRequest(owner,operation,type,(unsigned *)args);
    if (disabled) {
        for (ULONG i=0;i<count;i++) {
            if (IsWindow(disabled[i]) && !IsWindowInDestroy(disabled[i])) EnableWindow(disabled[i],TRUE);
        }
        HeapFree(GetProcessHeap(),0,disabled);
    }
    if (restore && IsWindow(owner) && !IsWindowInDestroy(owner)) EnableWindow(owner,TRUE);
    if (!result) SetLastError(ERROR_NOT_SUPPORTED);
    return result;
}

/* Wine user32/msgbox.c supplies the button contracts. The embedding displays
 * the application-modal panel and returns the selected Win32 command ID. */
INT WINAPI MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR title, UINT type)
{
    const UINT supported=MB_TYPEMASK|MB_ICONMASK|MB_DEFMASK|MB_SETFOREGROUND|
        MB_TOPMOST|MB_TASKMODAL|MB_RIGHT|MB_RTLREADING;
    if ((type&~supported) || (type&MB_TYPEMASK)>MB_CANCELTRYCONTINUE ||
        (type&MB_ICONMASK)>MB_ICONINFORMATION) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    /* GuiRequest reads two 64-bit guest addresses on both architectures.
     * Owner callbacks must run in the calling application's USER32. */
    const ULONGLONG args[2]={(ULONG_PTR)text,(ULONG_PTR)title};
    return run_modal_box(owner,GUI_MESSAGE_BOX,type,args);
}

INT WINAPI ExecuteTaskDialogPanel(HWND owner, const void *args)
{
    return run_modal_box(owner,GUI_TASK_DIALOG,0,args);
}

/* Wine win32u/sysparams.c uses a single driver bell for every type. The
 * browser driver uses Wine's default enabled setting and the host volume. */
BOOL WINAPI MessageBeep(UINT type)
{
    (void)type;
    GuiRequest(NULL,GUI_MESSAGE_BEEP,0,NULL);
    return TRUE;
}
