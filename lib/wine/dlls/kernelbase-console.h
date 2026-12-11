/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine console.c hands output to condrv. The guest console uses the same
 * UTF-8 byte stream as _cputs, with handles owned by the process broker. */
static BOOL is_console_output(HANDLE handle)
{
    return ((ULONG_PTR)handle & ~(ULONG_PTR)0x1ffffffc)==0x40000003;
}

UINT WINAPI GetConsoleOutputCP(void) { return CP_UTF8; }
__declspec(dllimport) NTSTATUS WINAPI RtlUnicodeToUTF8N(char *,DWORD,DWORD *,const WCHAR *,DWORD);

enum { IOCTL_CONDRV_GET_MODE, IOCTL_CONDRV_WRITE_CONSOLE };
static BOOL console_ioctl(HANDLE handle, DWORD code, void *in, DWORD units,
                          void *out, DWORD capacity, DWORD *read)
{
    if (!is_console_output(handle)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (code==IOCTL_CONDRV_GET_MODE) {
        DWORD status=GuiRequest(NULL,GUI_CONSOLE_OUTPUT,(ULONG_PTR)handle,NULL);
        if (status || !out) {
            SetLastError(status ? status : ERROR_INVALID_ACCESS);
            return FALSE;
        }
        *(DWORD *)out=ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT;
        return TRUE;
    }
    DWORD written;
    if (!units) return WriteFile(handle,"",0,&written,NULL);
    if (!in || units>INT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const WCHAR *text=in;
    while (units) {
        char bytes[3*512];
        DWORD count=units>512 ? 512 : units, size;
        if (count<units && IS_HIGH_SURROGATE(text[count-1])) --count;
        NTSTATUS status=RtlUnicodeToUTF8N(bytes,sizeof(bytes),&size,text,count*sizeof(WCHAR));
        if (status<0) {
            SetLastError(RtlNtStatusToDosErrorNoTeb(status));
            return FALSE;
        }
        if (!WriteFile(handle,bytes,size,&written,NULL) || written!=size) return FALSE;
        text+=count;
        units-=count;
    }
    return TRUE;
}

#include "wine-console-output.inc"

/* CONOUT$ is a write stream. No screen buffer or color cells are attached.
 * Check the broker's live handle and access mask before reporting that. */
static BOOL console_screen_request(HANDLE handle,BOOL write)
{
    DWORD error=ERROR_INVALID_HANDLE;
    if (is_console_output(handle))
        error=GuiRequest((HWND)(ULONG_PTR)write,GUI_CONSOLE_OUTPUT,(ULONG_PTR)handle,NULL);
    SetLastError(error ? error : ERROR_NOT_SUPPORTED);
    return FALSE;
}

BOOL WINAPI GetConsoleScreenBufferInfo(HANDLE handle,CONSOLE_SCREEN_BUFFER_INFO *info)
{
    return console_screen_request(handle,FALSE);
}

BOOL WINAPI SetConsoleTextAttribute(HANDLE handle,WORD attributes)
{
    return console_screen_request(handle,TRUE);
}
