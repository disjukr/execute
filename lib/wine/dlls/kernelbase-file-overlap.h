unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
/* Win32 file and pipe queries over the compact guest device namespace.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static NTSTATUS guest_bind_completion(HANDLE file,IO_STATUS_BLOCK *io,FILE_COMPLETION_INFORMATION *info,
                                      ULONG size,FILE_INFORMATION_CLASS kind)
{
    if ((HandleToULong(file)&0xf0000003u)!=0x50000003u)
        return GetFileType(file)==FILE_TYPE_UNKNOWN ? STATUS_INVALID_HANDLE : STATUS_INVALID_PARAMETER;
    struct { DWORD handle,port; ULONG_PTR key; } args={
        HandleToULong(file),HandleToULong(info->CompletionPort),info->CompletionKey};
    DWORD error=GuiRequest(NULL,GUI_PIPE,11,(unsigned *)&args);
    io->Information=0;
    return io->Status=!error ? STATUS_SUCCESS : error==87 ? STATUS_INVALID_PARAMETER : STATUS_INVALID_HANDLE;
}

static NTSTATUS guest_completion_modes(HANDLE file,IO_STATUS_BLOCK *io,
    FILE_IO_COMPLETION_NOTIFICATION_INFORMATION *info,ULONG size,FILE_INFORMATION_CLASS kind)
{
    if (info->Flags&~3u) return STATUS_INVALID_PARAMETER;
    if ((HandleToULong(file)&0xf0000003u)!=0x50000003u)
        return GetFileType(file)==FILE_TYPE_UNKNOWN ? STATUS_INVALID_HANDLE : STATUS_INVALID_PARAMETER;
    unsigned args[]={HandleToULong(file),info->Flags};
    DWORD error=GuiRequest(NULL,GUI_PIPE,12,args);
    io->Information=0;
    return io->Status=!error ? STATUS_SUCCESS : error==ERROR_INVALID_HANDLE ? STATUS_INVALID_HANDLE :
        STATUS_INVALID_PARAMETER;
}

static NTSTATUS guest_remove_completion(HANDLE port,ULONG_PTR *key,ULONG_PTR *value,
                                        IO_STATUS_BLOCK *io,LARGE_INTEGER *timeout)
{
    FILE_IO_COMPLETION_INFORMATION entry;
    ULONG count;
    NTSTATUS status=NtRemoveIoCompletionEx(port,&entry,1,&count,timeout,FALSE);
    if (status) return status;
    *key=entry.CompletionKey;
    *value=entry.CompletionValue;
    *io=entry.IoStatusBlock;
    return STATUS_SUCCESS;
}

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

static NTSTATUS guest_cancel_thread_io(HANDLE file,IO_STATUS_BLOCK *result)
{
    if ((HandleToULong(file)&0xf0000003u)==0x50000003u) {
        unsigned handle=HandleToULong(file);
        if (GuiRequest(NULL,GUI_PIPE,10,&handle)) return STATUS_INVALID_HANDLE;
    } else if (GetFileType(file)==FILE_TYPE_UNKNOWN) return STATUS_INVALID_HANDLE;
    result->Status=STATUS_SUCCESS;
    result->Information=0;
    return STATUS_SUCCESS;
}

BOOL WINAPI PeekNamedPipe(HANDLE pipe,void *buffer,DWORD size,DWORD *read,DWORD *available,DWORD *message)
{
    DWORD type=GetFileType(pipe);
    if (type==FILE_TYPE_PIPE) {
        struct { DWORD handle,size; void *data; DWORD remaining; } args={HandleToULong(pipe),buffer ? size : 0,buffer};
        DWORD error=GuiRequest(NULL,GUI_PIPE,2,(unsigned *)&args);
        if (error) { SetLastError(error); return FALSE; }
        if (read) *read=args.handle;
        if (available) *available=args.size;
        if (message) *message=args.remaining;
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
    /* Match the local pipe namespace before asking the broker to wait. */
    DWORD error=ERROR_BAD_PATHNAME;
    if (len>=ARRAY_SIZE(device) && len<MAX_PATH &&
        CompareStringOrdinal(device,ARRAY_SIZE(device),prefix,ARRAY_SIZE(device),TRUE)==CSTR_EQUAL) {
        struct { DWORD timeout,pad; const WCHAR *name; } args={timeout,0,name+ARRAY_SIZE(device)};
        error=len==ARRAY_SIZE(device) ? ERROR_INVALID_PARAMETER : GuiRequest(NULL,GUI_PIPE,9,(unsigned *)&args);
        if (!error) return TRUE;
    }
    SetLastError(error);
    return FALSE;
}
