#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

static void copy_bytes(void *dest, const void *source, SIZE_T len)
{
    for (SIZE_T i=0; i<len; ++i) ((BYTE *)dest)[i] = ((const BYTE *)source)[i];
}

static HGLOBAL drop_data(UINT flags, const void *names, SIZE_T size, BOOL wide)
{
    HGLOBAL handle = GlobalAlloc(flags | GMEM_ZEROINIT, sizeof(DROPFILES) + size);
    if (!handle) ExitProcess(1);
    DROPFILES *file = GlobalLock(handle);
    if (!file || ((void *)file == handle) == !!(flags & GMEM_MOVEABLE)) ExitProcess(2);
    file->pFiles = sizeof(*file);
    file->fWide = wide;
    copy_bytes(file + 1, names, size);
    if (flags & GMEM_MOVEABLE) {
        if (GlobalLock(handle) != file || !GlobalUnlock(handle)) ExitProcess(3);
        SetLastError(ERROR_INVALID_FUNCTION);
        if (GlobalUnlock(handle) || GetLastError() != ERROR_SUCCESS) ExitProcess(4);
        if (GlobalUnlock(handle) || GetLastError() != ERROR_NOT_LOCKED) ExitProcess(5);
    } else if (!GlobalUnlock(handle)) ExitProcess(6);
    return handle;
}

static BOOL equal_wide(const WCHAR *a, const WCHAR *b)
{
    do { if (*a != *b++) return FALSE; } while (*a++);
    return TRUE;
}

static BOOL equal_ansi(const char *a, const char *b)
{
    do { if (*a != *b++) return FALSE; } while (*a++);
    return TRUE;
}

void start(void)
{
    const WCHAR wide[] = L"C:\\日本.exe\0D:\\second.txt\0";
    const CHAR ansi[] = "C:\\\x93\xfa\x96\x7b.exe\0D:\\second.txt\0";
    WCHAR path[MAX_PATH];
    CHAR bytes[MAX_PATH];
    HGLOBAL handle = drop_data(GMEM_MOVEABLE, wide, sizeof(wide), TRUE);
    HDROP drop = (HDROP)handle;

    if (GlobalSize(handle) != sizeof(DROPFILES)+sizeof(wide) ||
        DragQueryFileW(drop, (UINT)-1, NULL, 0) != 2 ||
        DragQueryFileA(drop, (UINT)-1, NULL, 0) != 2 ||
        DragQueryFileW(drop, 0, NULL, 0) != 9 ||
        DragQueryFileW(drop, 0, path, ARRAYSIZE(path)) != 9 || !equal_wide(path, wide) ||
        DragQueryFileA(drop, 0, bytes, ARRAYSIZE(bytes)) != 11 || !equal_ansi(bytes, ansi) ||
        DragQueryFileW(drop, 1, path, ARRAYSIZE(path)) != 13 || !equal_wide(path, L"D:\\second.txt"))
        ExitProcess(7);

    path[2] = 0x1234;
    if (DragQueryFileW(drop, 0, path, 2) != 1 || path[0] != 'C' || path[1] || path[2] != 0x1234 ||
        DragQueryFileW(drop, 2, NULL, 0) ||
        DragQueryFileW(drop, 0, path, 0) != 9 || path[0] != 'C' || path[1] || path[2] != 0x1234 ||
        DragQueryFileA(drop, 0, bytes, 1) || bytes[0]) ExitProcess(8);
    if (GlobalUnlock(handle) || GetLastError() != ERROR_NOT_LOCKED) ExitProcess(9);

    /* Wine frees a valid global block even if a client left it locked. */
    if (!GlobalLock(handle)) ExitProcess(10);
    DragFinish(drop);
    if (GlobalLock(handle) || GetLastError() != ERROR_INVALID_HANDLE ||
        GlobalSize(handle) || GetLastError() != ERROR_INVALID_HANDLE ||
        DragQueryFileW(drop, 0, path, ARRAYSIZE(path))) ExitProcess(11);
    DragFinish(drop);
    if (GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(12);

    handle = drop_data(GMEM_FIXED, ansi, sizeof(ansi), FALSE);
    drop = (HDROP)handle;
    if (DragQueryFileW(drop, 0, path, ARRAYSIZE(path)) != 9 || !equal_wide(path, wide) ||
        DragQueryFileA(drop, 1, bytes, ARRAYSIZE(bytes)) != 13 || !equal_ansi(bytes, "D:\\second.txt"))
        ExitProcess(13);

    DROPFILES *malformed = GlobalLock(handle);
    malformed->pFiles = 2;
    if (DragQueryFileW(drop, (UINT)-1, NULL, 0)) ExitProcess(14);
    malformed->pFiles = 0xfffffffe;
    if (DragQueryFileW(drop, 0, NULL, 0)) ExitProcess(15);
    DragFinish(drop);

    const char unterminated[] = {'x', 0}; /* Missing the second terminator. */
    handle = drop_data(GMEM_MOVEABLE, unterminated, sizeof(unterminated), FALSE);
    bytes[0] = '!';
    if (DragQueryFileA((HDROP)handle, 0, bytes, ARRAYSIZE(bytes)) || bytes[0] != '!')
        ExitProcess(16);
    DragFinish((HDROP)handle);

    handle = GlobalAlloc(GMEM_MOVEABLE, 0);
    if (!handle || GlobalSize(handle) || GlobalLock(handle) || GetLastError() != ERROR_DISCARDED)
        ExitProcess(17);
    DragFinish((HDROP)handle);
    if (DragQueryFileW((HDROP)(UINT_PTR)0xabcd0, 0, path, ARRAYSIZE(path)) ||
        DragQueryFileA(NULL, 0, bytes, ARRAYSIZE(bytes))) ExitProcess(18);

    /* Wine shares the global and local allocator without conflating a
     * movable handle and its pointer. */
    handle = GlobalAlloc(GMEM_MOVEABLE, 20);
    if (!handle || LocalFree(handle)) ExitProcess(19);
    HLOCAL local = LocalAlloc(LPTR, 20);
    if (!local || GlobalLock(local) != local || GlobalSize(local) != 20 || GlobalFree(local))
        ExitProcess(20);
    HANDLE heap = GetProcessHeap();
    HLOCAL raw = HeapAlloc(heap, 0, 37);
    if (!raw || !HeapValidate(heap, 0, raw) || GlobalLock(raw) != raw ||
        GlobalSize(raw) < 37 || !GlobalUnlock(raw) || LocalFree(raw) ||
        HeapValidate(heap, 0, raw)) ExitProcess(21);
    HLOCAL invalid = (HLOCAL)(UINT_PTR)0xabcd0;
    if (HeapValidate(heap, 0, invalid) || LocalFree(invalid) != invalid ||
        GetLastError() != ERROR_INVALID_HANDLE || GlobalUnlock(invalid) ||
        GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(22);
    ExitProcess(42);
}
