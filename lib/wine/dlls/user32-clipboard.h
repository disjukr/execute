/* Clipboard memory follows Wine USER32's direct HGLOBAL path. The Wine
 * server retains a copy and tracks which guest thread currently opened it. */
struct clipboard_request {
    unsigned format,size;
    UINT64 data; /* guest address on both sides of the WoW64 transition */
    unsigned sequence;
};

static HGLOBAL clipboard_memory;
static unsigned clipboard_sequence;

static BOOL request_clipboard(HWND owner,unsigned action,struct clipboard_request *request)
{
    if ((UINT_PTR)owner>UINT32_MAX) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    const DWORD status=GuiRequest(owner,GUI_CLIPBOARD,action,(unsigned *)request);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI OpenClipboard(HWND owner)
{
    struct clipboard_request request={0};
    return request_clipboard(owner,GUEST_CLIPBOARD_OPEN,&request);
}

BOOL WINAPI CloseClipboard(void)
{
    struct clipboard_request request={0};
    return request_clipboard(NULL,GUEST_CLIPBOARD_CLOSE,&request);
}

static void release_clipboard_memory(HGLOBAL replacement,unsigned sequence)
{
    if (clipboard_memory && clipboard_memory!=replacement) GlobalFree(clipboard_memory);
    clipboard_memory=replacement;
    clipboard_sequence=sequence;
}

BOOL WINAPI EmptyClipboard(void)
{
    struct clipboard_request request={0};
    if (!request_clipboard(NULL,GUEST_CLIPBOARD_EMPTY,&request)) return FALSE;
    release_clipboard_memory(NULL,0);
    return TRUE;
}

BOOL WINAPI IsClipboardFormatAvailable(UINT format)
{
    struct clipboard_request request={.format=format};
    return format && request_clipboard(NULL,GUEST_CLIPBOARD_AVAILABLE,&request) && request.size;
}

static DWORD clipboard_info(UINT action)
{
    struct clipboard_request request={0};
    return request_clipboard(NULL,action,&request) ? request.size : 0;
}

int WINAPI CountClipboardFormats(void) { return clipboard_info(GUEST_CLIPBOARD_COUNT); }
HWND WINAPI GetClipboardViewer(void) { return (HWND)(UINT_PTR)clipboard_info(GUEST_CLIPBOARD_VIEWER); }
HWND WINAPI GetClipboardOwner(void) { return (HWND)(UINT_PTR)clipboard_info(GUEST_CLIPBOARD_OWNER); }
HWND WINAPI GetOpenClipboardWindow(void) { return (HWND)(UINT_PTR)clipboard_info(GUEST_CLIPBOARD_OPEN_WINDOW); }
DWORD WINAPI GetClipboardSequenceNumber(void) { return clipboard_info(GUEST_CLIPBOARD_SEQUENCE); }

UINT WINAPI EnumClipboardFormats(UINT previous)
{
    struct clipboard_request request={.format=previous};
    if (!request_clipboard(NULL,GUEST_CLIPBOARD_ENUM,&request)) return 0;
    SetLastError(ERROR_SUCCESS);
    return request.size;
}

BOOL WINAPI AddClipboardFormatListener(HWND hwnd)
{
    struct clipboard_request request={0};
    return request_clipboard(hwnd,GUEST_CLIPBOARD_LISTEN,&request);
}

BOOL WINAPI RemoveClipboardFormatListener(HWND hwnd)
{
    struct clipboard_request request={0};
    return request_clipboard(hwnd,GUEST_CLIPBOARD_UNLISTEN,&request);
}

/* Wine win32u/clipboard.c, NtUserGetPriorityClipboardFormat. */
int WINAPI GetPriorityClipboardFormat(UINT *formats,int count)
{
    if (!CountClipboardFormats()) return 0;
    for (int i=0;i<count;i++)
        if (IsClipboardFormatAvailable(formats[i])) return formats[i];
    return -1;
}

HANDLE WINAPI SetClipboardData(UINT format,HANDLE handle)
{
    if (format!=CF_UNICODETEXT) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (!handle) {
        struct clipboard_request request={.format=format};
        if (request_clipboard(NULL,GUEST_CLIPBOARD_DELAY,&request)) {
            release_clipboard_memory(NULL,request.sequence);
            SetLastError(ERROR_SUCCESS);
        }
        return NULL;
    }
    const SIZE_T size=GlobalSize(handle);
    if (size<sizeof(WCHAR) || size>GUEST_CLIPBOARD_LIMIT || size%sizeof(WCHAR)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    void *data=GlobalLock(handle);
    if (!data) return NULL;
    struct clipboard_request request={.format=format,.size=size,.data=(UINT_PTR)data};
    BOOL ok=request_clipboard(NULL,GUEST_CLIPBOARD_SET,&request);
    const DWORD status=ok ? 0 : GetLastError();
    GlobalUnlock(handle);
    if (!ok) {
        SetLastError(status);
        return NULL;
    }
    release_clipboard_memory(handle,request.sequence);
    return handle;
}

HANDLE WINAPI GetClipboardData(UINT format)
{
    struct clipboard_request request={.format=format};
    if (!request_clipboard(NULL,GUEST_CLIPBOARD_SIZE,&request)) return NULL;
    if (!request.size) {
        /* Wine win32u/clipboard.c asks the owning HWND to supply delayed
         * data without opening the clipboard again. Retry exactly once. */
        HWND owner=GetClipboardOwner();
        if (owner) SendMessageTimeoutW(owner,WM_RENDERFORMAT,format,0,SMTO_ABORTIFHUNG,5000,NULL);
        if (!request_clipboard(NULL,GUEST_CLIPBOARD_RENDERED,&request)) return NULL;
    }
    if (clipboard_memory && clipboard_sequence==request.sequence) return clipboard_memory;
    HGLOBAL handle=GlobalAlloc(GMEM_MOVEABLE,request.size);
    if (!handle) return NULL;
    request.data=(UINT_PTR)GlobalLock(handle);
    const BOOL ok=request.data && request_clipboard(NULL,GUEST_CLIPBOARD_GET,&request);
    const DWORD status=ok ? 0 : GetLastError();
    if (request.data) GlobalUnlock(handle);
    if (!ok) {
        GlobalFree(handle);
        SetLastError(status);
        return NULL;
    }
    release_clipboard_memory(handle,request.sequence);
    return handle;
}
