/* Private, non-interactive display objects live in the Wine server.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct display_request {
    DWORD access,attrs,length,result;
    void *data;
    LPCWSTR name;
};

/* The virtual desktop has no taskbar process or snap layout manager. */
HWND WINAPI GetShellWindow(void)
{
    return NULL;
}

BOOL WINAPI IsWindowArranged(HWND hwnd)
{
    if (!IsWindow(hwnd)) SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}

BOOL WINAPI GetWindowDisplayAffinity(HWND hwnd,DWORD *affinity)
{
    if (!affinity) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    *affinity=WDA_NONE;
    return TRUE;
}

BOOL WINAPI SetWindowDisplayAffinity(HWND hwnd,DWORD affinity)
{
    DWORD pid;
    if (!GetWindowThreadProcessId(hwnd,&pid)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (GetAncestor(hwnd,GA_ROOT)!=hwnd) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* A browser canvas cannot enforce monitor-only presentation. */
    if (affinity!=WDA_NONE) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return TRUE;
}

static HANDLE create_display_object(unsigned action,LPCWSTR name,DWORD access,SECURITY_ATTRIBUTES *sa)
{
    if (!name || !*name || lstrlenW(name)>GUEST_USER_ATOM_NAME_MAX) {
        SetLastError(ERROR_INVALID_NAME);
        return NULL;
    }
    struct display_request request={.access=access,.attrs=sa && sa->bInheritHandle ? 2 : 0,.name=name};
    if (sa && sa->lpSecurityDescriptor) {
        if (!IsValidSecurityDescriptor(sa->lpSecurityDescriptor)) {
            SetLastError(ERROR_INVALID_SECURITY_DESCR);
            return NULL;
        }
        MakeSelfRelativeSD(sa->lpSecurityDescriptor,NULL,&request.length);
        if (!request.length || request.length>DISPLAY_SECURITY_LIMIT) {
            SetLastError(ERROR_INVALID_SECURITY_DESCR);
            return NULL;
        }
        request.data=HeapAlloc(GetProcessHeap(),0,request.length);
        if (!request.data) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
        if (!MakeSelfRelativeSD(sa->lpSecurityDescriptor,request.data,&request.length)) {
            DWORD error=GetLastError();
            HeapFree(GetProcessHeap(),0,request.data);
            SetLastError(error);
            return NULL;
        }
    }
    DWORD status=GuiRequest(NULL,GUI_DISPLAY_OBJECT,action,(unsigned *)&request);
    if (request.data) HeapFree(GetProcessHeap(),0,request.data);
    if (status) { SetLastError(status); return NULL; }
    return (HANDLE)(ULONG_PTR)request.result;
}

HWINSTA WINAPI CreateWindowStationW(LPCWSTR name,DWORD flags,ACCESS_MASK access,SECURITY_ATTRIBUTES *sa)
{
    if (flags&~1u) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    /* The interactive guest has one local account and one logon session. */
    if (!name || !*name) name=L"Service-0x0-3e8$";
    return (HWINSTA)create_display_object(DISPLAY_CREATE_STATION,name,access,sa);
}

HDESK WINAPI CreateDesktopW(LPCWSTR name,LPCWSTR device,DEVMODEW *mode,DWORD flags,
                            ACCESS_MASK access,SECURITY_ATTRIBUTES *sa)
{
    if (device || mode || flags) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    if (!GetProcessWindowStation()) return NULL;
    return (HDESK)create_display_object(DISPLAY_CREATE_DESKTOP,name,access,sa);
}

static BOOL change_display_object(HANDLE handle,unsigned action)
{
    if (!handle || (ULONG_PTR)handle>UINT_MAX) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    struct display_request request={0};
    DWORD status=GuiRequest((HWND)handle,GUI_DISPLAY_OBJECT,action,(unsigned *)&request);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI SetProcessWindowStation(HWINSTA station)
{
    return change_display_object(station,DISPLAY_SET_STATION);
}
BOOL WINAPI CloseWindowStation(HWINSTA station)
{
    return change_display_object(station,DISPLAY_CLOSE_STATION);
}
BOOL WINAPI CloseDesktop(HDESK desktop)
{
    return change_display_object(desktop,DISPLAY_CLOSE_DESKTOP);
}
