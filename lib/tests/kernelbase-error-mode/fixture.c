#include <windows.h>

static DWORD WINAPI observer(void *main_tid)
{
    if (GetCurrentThreadId() == (ULONG_PTR)main_tid) return 1;
    SetLastError(0xdecaf001);
    if (GetErrorMode() != 0x12348001 || SetErrorMode(0x80000004) != 0x12348001 ||
        GetErrorMode() != 0x80000004 || GetLastError() != 0xdecaf001) return 2;
    return 42;
}

void start(void)
{
    const WCHAR action = GetCommandLineW()[0];
    SetLastError(0xdecaf002);
    if (GetErrorMode() || SetErrorMode(0x80008007) || GetErrorMode() != 0x80008007 ||
        SetErrorMode(0) != 0x80008007 || GetErrorMode() ||
        GetLastError() != 0xdecaf002) ExitProcess(10);

    /* The named exports and the bound direct/API-set IAT share one state. */
    HMODULE mod = GetModuleHandleW(L"kernelbase.dll");
    typedef UINT (WINAPI *setter)(UINT);
    typedef UINT (WINAPI *getter)(void);
    setter set = (setter)GetProcAddress(mod, "SetErrorMode");
    getter get = (getter)GetProcAddress(mod, "GetErrorMode");
    if (!set || !get || set(0x12348001) || GetErrorMode() != 0x12348001 ||
        get() != 0x12348001) ExitProcess(11);
    if (action != L'P') ExitProcess(42);

    DWORD code;
    HANDLE thread = CreateThread(NULL, 0, observer, (void *)(ULONG_PTR)GetCurrentThreadId(), 0, NULL);
    if (!thread || WaitForSingleObject(thread, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &code) || code != 42 || !CloseHandle(thread)) ExitProcess(12);
    if (get() != 0x80000004 || GetLastError() != 0xdecaf002) ExitProcess(13);
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION child;
    WCHAR command[] = L"C";
    if (!CreateProcessW(L"api-set-error-mode.exe", command, NULL, NULL, FALSE, 0,
                        NULL, NULL, &si, &child)) ExitProcess(14);
    if (!CloseHandle(child.hThread) ||
        WaitForSingleObject(child.hProcess, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.hProcess, &code) || code != 42 ||
        !CloseHandle(child.hProcess)) ExitProcess(15);
    if (SetErrorMode(0) != 0x80000004 || get()) ExitProcess(16);
    ExitProcess(42);
}
