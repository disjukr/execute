/* SPDX-License-Identifier: GPL-2.0-or-later */
struct restart_settings {
    DWORD handle, flags, length;
    WCHAR command[RESTART_MAX_CMD_LINE + 1];
};
_Static_assert(RESTART_MAX_CMD_LINE==APPLICATION_RESTART_COMMAND_LIMIT &&
               sizeof(struct restart_settings)==4+APPLICATION_RESTART_REPLY_BYTES,
               "Application restart packet");

HRESULT WINAPI RegisterApplicationRestart(PCWSTR command, DWORD flags)
{
    if (flags & ~(RESTART_NO_CRASH|RESTART_NO_HANG|RESTART_NO_PATCH|RESTART_NO_REBOOT))
        return E_INVALIDARG;
    struct { PCWSTR command; DWORD flags; } request={command,flags};
    return GuiRequest(NULL,GUI_APPLICATION_RESTART,APPLICATION_RESTART_SET,(unsigned *)&request);
}

HRESULT WINAPI GetApplicationRestartSettings(HANDLE process, WCHAR *command, DWORD *size, DWORD *flags)
{
    ULONG_PTR handle=(ULONG_PTR)process;
    if ((handle>MAXDWORD && process!=GetCurrentProcess()) || !size || (!command && *size))
        return E_INVALIDARG;
    struct restart_settings settings;
    settings.handle=(DWORD)handle;
    const HRESULT status=GuiRequest(NULL,GUI_APPLICATION_RESTART,APPLICATION_RESTART_QUERY,(unsigned *)&settings);
    if (FAILED(status)) return status;
    const DWORD capacity=*size;
    *size=settings.length;
    if (command && capacity<settings.length) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    if (command) for (DWORD i=0;i<settings.length;i++) command[i]=settings.command[i];
    if (flags) *flags=settings.flags;
    return S_OK;
}

HRESULT WINAPI UnregisterApplicationRestart(void)
{
    return GuiRequest(NULL,GUI_APPLICATION_RESTART,APPLICATION_RESTART_REMOVE,NULL);
}
