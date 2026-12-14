/* Wine user32/hook.c and win32u/hook.c out-of-context WinEvent hooks. The
 * server queues these callbacks for the registering thread's message pump. */
HWINEVENTHOOK WINAPI SetWinEventHook(DWORD first,DWORD last,HMODULE module,
    WINEVENTPROC proc,DWORD process,DWORD thread,DWORD flags)
{
    if ((flags&WINEVENT_INCONTEXT) && !module) {
        SetLastError(ERROR_HOOK_NEEDS_HMOD);
        return NULL;
    }
    if (flags&~(WINEVENT_SKIPOWNPROCESS|WINEVENT_SKIPOWNTHREAD)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (!proc || first>last) {
        SetLastError(first>last ? ERROR_INVALID_HOOK_FILTER : ERROR_INVALID_FILTER_PROC);
        return NULL;
    }
    UINT64 address=(UINT_PTR)proc;
    unsigned args[]={first,last,process,thread,flags,(unsigned)address,(unsigned)(address>>32)};
    unsigned status=GuiRequest(NULL,GUI_WIN_EVENT,GUEST_WIN_EVENT_REGISTER,args);
    if (status) { SetLastError(status); return NULL; }
    return (HWINEVENTHOOK)(UINT_PTR)args[0];
}

BOOL WINAPI UnhookWinEvent(HWINEVENTHOOK handle)
{
    unsigned status=GuiRequest((HWND)handle,GUI_WIN_EVENT,GUEST_WIN_EVENT_UNREGISTER,NULL);
    if (status) SetLastError(status);
    return !status;
}

void WINAPI NotifyWinEvent(DWORD event,HWND hwnd,LONG object,LONG child)
{
    unsigned args[]={event,object,child};
    unsigned status=GuiRequest(hwnd,GUI_WIN_EVENT,GUEST_WIN_EVENT_NOTIFY,args);
    if (status) SetLastError(status);
}

BOOL WINAPI IsWinEventHookInstalled(DWORD event)
{
    return GuiRequest((HWND)(UINT_PTR)event,GUI_WIN_EVENT,GUEST_WIN_EVENT_INSTALLED,NULL)!=0;
}
