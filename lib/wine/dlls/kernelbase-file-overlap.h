unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
/* Win32 file and pipe queries over the compact guest device namespace.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static NTSTATUS guest_cancel_file_io(HANDLE file,IO_STATUS_BLOCK *requested,IO_STATUS_BLOCK *result)
{
    if ((HandleToULong(file)&0xf0000003u)==0x50000003u) {
        struct { DWORD handle,padding; IO_STATUS_BLOCK *requested; } query={HandleToULong(file),0,requested};
        DWORD error=GuiRequest(NULL,GUI_PIPE,3,(unsigned *)&query);
        return !error ? STATUS_SUCCESS : error==1168 ? STATUS_NOT_FOUND : STATUS_INVALID_HANDLE;
    }
    if (GetFileType(file)==FILE_TYPE_UNKNOWN) return STATUS_INVALID_HANDLE;
    /* Guest files complete synchronously. No pending write can race this
       check, and an unrelated completion packet does not belong to a file. */
    return STATUS_NOT_FOUND;
}

BOOL WINAPI PeekNamedPipe(HANDLE pipe,void *buffer,DWORD size,DWORD *read,DWORD *available,DWORD *message)
{
    DWORD type=GetFileType(pipe);
    if (type==FILE_TYPE_PIPE) {
        struct { DWORD handle,size; void *data; } args={HandleToULong(pipe),buffer ? size : 0,buffer};
        DWORD error=GuiRequest(NULL,GUI_PIPE,2,(unsigned *)&args);
        if (error) { SetLastError(error); return FALSE; }
        if (read) *read=args.handle;
        if (available) *available=args.size;
        if (message) *message=0;
        return TRUE;
    }
    SetLastError(type==FILE_TYPE_UNKNOWN ? ERROR_INVALID_HANDLE : ERROR_INVALID_FUNCTION);
    return FALSE;
}

BOOL WINAPI WaitNamedPipeW(const WCHAR *name,DWORD timeout)
{
    static const WCHAR prefix[]=L"\\\\.\\pipe\\";
    WCHAR device[ARRAY_SIZE(prefix)-1];
    if (!name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    size_t len=0;
    while (len<MAX_PATH && name[len]) {
        if (len<ARRAY_SIZE(device)) device[len]=name[len]=='/' ? '\\' : name[len];
        ++len;
    }
    /* Wine checks the normalized pipe-device prefix before using
       FSCTL_PIPE_WAIT. The compact guest accepts the local DOS pipe
       namespace, which has no instances and needs no filesystem lookup. */
    DWORD error=ERROR_BAD_PATHNAME;
    if (len>=ARRAY_SIZE(device) && len<MAX_PATH &&
        CompareStringOrdinal(device,ARRAY_SIZE(device),prefix,ARRAY_SIZE(device),TRUE)==CSTR_EQUAL)
        error=len==ARRAY_SIZE(device) ? ERROR_INVALID_PARAMETER : ERROR_FILE_NOT_FOUND;
    SetLastError(error);
    return FALSE;
}
