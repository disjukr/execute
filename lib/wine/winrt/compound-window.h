/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Only Wine's private read-only file backend participates. Caller-provided
 * ILockBytes implementations must observe their original reads and sizes. */
struct storage_window
{
    ULONGLONG start;
    DWORD length;
    BYTE bytes[128 * 1024];
};

void storage_file_snapshot(ILockBytes *iface, BOOL begin)
{
    if (iface->lpVtbl != &FileLockBytesImpl_Vtbl) return;
    FileLockBytesImpl *file = impl_from_ILockBytes(iface);
    if (file->window)
    {
        HeapFree(GetProcessHeap(),0,file->window);
        file->window = NULL;
    }
    if (begin && file->flProtect == PAGE_READONLY)
    {
        file->window = HeapAlloc(GetProcessHeap(),0,sizeof(*file->window));
        if (file->window) file->window->length = 0;
    }
}

static BOOL storage_read_window(FileLockBytesImpl *file, ULONGLONG pos, void *out, ULONG size, ULONG *read)
{
    struct storage_window *window = file->window;
    if (!size || size > sizeof(window->bytes) || pos > INT64_MAX - sizeof(window->bytes)) return FALSE;
    if (size > window->length || pos < window->start || pos - window->start > window->length - size)
    {
        LARGE_INTEGER offset;
        offset.QuadPart = pos;
        window->length = 0;
        DWORD got;
        /* The extra range may be locked or cross the end of the file.
         * Fall back to Wine's exact read for any shortfall or error. */
        if (!SetFilePointerEx(file->hfile,offset,NULL,FILE_BEGIN) ||
            !ReadFile(file->hfile,window->bytes,sizeof(window->bytes),&got,NULL) ||
            got < size || got > sizeof(window->bytes)) return FALSE;
        window->start = pos;
        window->length = got;
    }
    memcpy(out,window->bytes + (SIZE_T)(pos - window->start),size);
    if (read) *read = size;
    return TRUE;
}
