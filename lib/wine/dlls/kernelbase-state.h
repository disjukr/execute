/* ApplicationDataProvider requests the current package's three state
 * folders. Use the same launch paths as AppDataPaths, including scratch
 * paths supplied by the Windows test host. */
static LONG state_users;

HANDLE WINAPI OpenState(void)
{
    WCHAR path[MAX_PATH];
    if (GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,0,(unsigned *)path)) {
        SetLastError(APPMODEL_ERROR_NO_PACKAGE);
        return NULL;
    }
    InterlockedIncrement(&state_users);
    return &state_users;
}

BOOL WINAPI CloseState(HANDLE state)
{
    LONG refs;
    if (state==&state_users)
        while ((refs=InterlockedCompareExchange(&state_users,0,0))>0)
            if (InterlockedCompareExchange(&state_users,refs-1,refs)==refs) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL WINAPI GetStateFolder(HANDLE state,DWORD kind,WCHAR *buffer,DWORD *length)
{
    static const unsigned slots[]={0,1,9};
    WCHAR path[MAX_PATH];
    if (state!=&state_users || !InterlockedCompareExchange(&state_users,0,0)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!length || !kind || kind>ARRAYSIZE(slots)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,slots[kind-1],(unsigned *)path)) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    DWORD size=1;
    while (path[size-1]) size++;
    DWORD capacity=*length;
    *length=size;
    if (!buffer || capacity<size) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    for (DWORD i=0;i<size;i++) buffer[i]=path[i];
    return TRUE;
}
