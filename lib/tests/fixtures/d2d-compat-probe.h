/* SPDX-License-Identifier: GPL-2.0-or-later */

static void check_d2d_dependencies(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll"), ntdll=LoadLibraryW(L"ntdll.dll");
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    HGLOBAL (WINAPI *handle_for)(const void *)=(void *)required(kernel,"GlobalHandle");
    HGLOBAL (WINAPI *resize)(HGLOBAL,SIZE_T,UINT)=(void *)required(base,"GlobalReAlloc");
    if ((FARPROC)resize!=required(kernel,"GlobalReAlloc")) ExitProcess(216);
    BOOL (WINAPI *opted_in)(void)=(void *)required(ntdll,"WinSqmIsOptedIn");
    void (WINAPI *increment)(DWORD,DWORD,DWORD)=(void *)required(ntdll,"WinSqmIncrementDWORD");

    SetLastError(123);
    if ((FARPROC)increment!=required(ntdll,"WinSqmAddToStream") ||
        (FARPROC)increment!=required(ntdll,"WinSqmAddToAverageDWORD") ||
        (FARPROC)increment!=required(ntdll,"WinSqmAddToStreamEx") ||
        opted_in())
        ExitProcess(511);
    increment(1,2,3);
    if (opted_in() || GetLastError()!=123) ExitProcess(512);
    FreeLibrary(ntdll);

    HGLOBAL fixed=GlobalAlloc(GMEM_FIXED,32), movable=GlobalAlloc(GMEM_MOVEABLE,32);
    HANDLE heap=GetProcessHeap();
    BYTE *pointer=GlobalLock(movable), *heap_pointer=HeapAlloc(heap,0,32);
    SetLastError(123);
    if (!fixed || !movable || !pointer || !heap_pointer ||
        handle_for(fixed)!=fixed || handle_for(pointer)!=movable ||
        handle_for(heap_pointer)!=heap_pointer || GetLastError()!=123)
        ExitProcess(513);
    if (handle_for(NULL) || GetLastError()!=ERROR_INVALID_HANDLE ||
        handle_for(pointer+1) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(514);
    if (GlobalUnlock(movable) || GetLastError()!=ERROR_SUCCESS ||
        resize(movable,4096,GMEM_MOVEABLE)!=movable)
        ExitProcess(515);
    pointer=GlobalLock(movable);
    if (!pointer || handle_for(pointer)!=movable || GlobalUnlock(movable) ||
        GetLastError()!=ERROR_SUCCESS ||
        GlobalFree(movable) || GlobalFree(fixed) || !HeapFree(heap,0,heap_pointer))
        ExitProcess(516);
}
