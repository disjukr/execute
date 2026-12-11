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
    const UINT result=GuiRequest(owner,operation,type,(unsigned *)args);
    if (restore && IsWindow(owner) && !IsWindowInDestroy(owner)) EnableWindow(owner,TRUE);
    if (!result) SetLastError(ERROR_NOT_SUPPORTED);
    return result;
}

/* Wine user32/msgbox.c supplies the button contracts. The embedding displays
 * the application-modal panel and returns the selected Win32 command ID. */
INT WINAPI MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR title, UINT type)
{
    const UINT supported=MB_TYPEMASK|MB_ICONMASK|MB_DEFMASK|MB_SETFOREGROUND|
        MB_TOPMOST|MB_RIGHT|MB_RTLREADING;
    if ((type&~supported) || (type&MB_TYPEMASK)>MB_CANCELTRYCONTINUE ||
        (type&MB_ICONMASK)>MB_ICONINFORMATION) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    const struct { LPCWSTR text,title; } args={text,title};
    return run_modal_box(owner,GUI_MESSAGE_BOX,type,&args);
}

INT WINAPI ExecuteTaskDialogPanel(HWND owner, const void *args)
{
    return run_modal_box(owner,GUI_TASK_DIALOG,0,args);
}

/* The Wine win32u/input.c fallback uses the active user locale until a
 * keyboard driver supplies a per-thread layout handle. */
HKL WINAPI GetKeyboardLayout(DWORD thread)
{
    (void)thread;
    DWORD layout=0;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_ILANGUAGE|LOCALE_RETURN_NUMBER,
                       (WCHAR *)&layout,sizeof(layout)/sizeof(WCHAR))) return NULL;
    return (HKL)(UINT_PTR)(DWORD)MAKELONG(layout,layout);
}

/* The compact driver exposes the active layout only. Wine consults the
 * driver's list first and uses this same locale layout as its fallback. */
INT WINAPI GetKeyboardLayoutList(INT count,HKL *layouts)
{
    if (count<0 || (count && !layouts)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    HKL layout=GetKeyboardLayout(0);
    if (!layout) return 0;
    if (count) *layouts=layout;
    return 1;
}

/* Wine win32u/sysparams.c uses a single driver bell for every type. The
 * browser driver uses Wine's default enabled setting and the host volume. */
BOOL WINAPI MessageBeep(UINT type)
{
    (void)type;
    GuiRequest(NULL,GUI_MESSAGE_BEEP,0,NULL);
    return TRUE;
}
