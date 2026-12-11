#include <windows.h>
__declspec(dllimport) int _cputs(const char *);

static void check_process_primary_token(void)
{
    HMODULE advapi=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *open_token)(HANDLE,DWORD,HANDLE *)=(void *)GetProcAddress(advapi,"OpenProcessToken");
    BOOL (WINAPI *create)(HANDLE,LPCWSTR,LPWSTR,SECURITY_ATTRIBUTES *,SECURITY_ATTRIBUTES *,
        BOOL,DWORD,void *,LPCWSTR,STARTUPINFOW *,PROCESS_INFORMATION *)=
        (void *)GetProcAddress(advapi,"CreateProcessAsUserW");
    HANDLE query,primary;
    WCHAR command[]=L"@";
    STARTUPINFOW startup={sizeof(startup)};
    PROCESS_INFORMATION child;
    if (!open_token || !create || !open_token(GetCurrentProcess(),TOKEN_QUERY,&query) ||
        !open_token(GetCurrentProcess(),MAXIMUM_ALLOWED,&primary)) ExitProcess(13);
    if (create(query,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(query)) ExitProcess(14);
    if (create(query,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(15);
    if (!create(primary,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        !CloseHandle(primary) || WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0) ExitProcess(16);
    DWORD id=0;
    if (!GetExitCodeProcess(child.hProcess,&id) || !id || id==GetCurrentProcessId() ||
        id!=child.dwProcessId || !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(17);
}

void start(void)
{
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION child;
    DWORD code;
    if (GetCommandLineW()[0] == L'@') ExitProcess(GetCurrentProcessId());
    if (GetCommandLineW()[0] == L'"') ExitProcess(GetCurrentThreadId());
    if (GetCommandLineW()[0] == L'!') {
        if (!GetCurrentProcessId() || !GetCurrentThreadId() ||
            GetCurrentProcessId() == GetCurrentThreadId()) ExitProcess(9);
        _cputs("child running\n");
        ExitProcess(42);
    }
    if (CreateProcessW(L"missing.exe",0,0,0,FALSE,0,0,0,&si,&child) || GetLastError() != ERROR_FILE_NOT_FOUND) ExitProcess(1);
    if (CreateProcessW(L"broken.exe",0,0,0,FALSE,0,0,0,&si,&child) || GetLastError() != ERROR_BAD_EXE_FORMAT) ExitProcess(2);
    if (!CreateProcessW(L"family.exe",L"!",0,0,FALSE,CREATE_SUSPENDED,0,0,&si,&child)) ExitProcess(3);
    if (!GetExitCodeProcess(child.hProcess,&code) || code != STILL_ACTIVE ||
        WaitForSingleObject(child.hProcess,5) != WAIT_TIMEOUT) ExitProcess(4);
    _cputs("parent resuming\n");
    if (ResumeThread(child.hThread) != 1 || !CloseHandle(child.hThread)) ExitProcess(5);
    if (WaitForSingleObject(child.hProcess,INFINITE) || !GetExitCodeProcess(child.hProcess,&code) || code != 42) ExitProcess(6);
    if (!CloseHandle(child.hProcess) || CloseHandle(child.hProcess) || GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(7);
    if (!CreateProcessW(L"family.exe",L"!",0,0,FALSE,0,0,0,&si,&child)) ExitProcess(8);
    if (WaitForSingleObject(child.hThread,INFINITE) || !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(9);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    PROCESS_INFORMATION other;
    WCHAR command[] = L"\"family.exe\"";
    if (!CreateProcessW(NULL,command,0,0,FALSE,CREATE_SUSPENDED,0,0,&si,&child) ||
        !CreateProcessW(L"family.exe",L"@",0,0,FALSE,0,0,0,&si,&other)) ExitProcess(10);
    DWORD identity;
    if (child.dwProcessId == other.dwProcessId || other.dwProcessId == GetCurrentProcessId() ||
        WaitForSingleObject(other.hThread,INFINITE) ||
        !GetExitCodeProcess(other.hProcess,&identity) || identity != other.dwProcessId) ExitProcess(11);
    CloseHandle(other.hThread);
    CloseHandle(other.hProcess);
    if (ResumeThread(child.hThread) != 1 || WaitForSingleObject(child.hProcess,INFINITE) ||
        !GetExitCodeProcess(child.hProcess,&identity) || identity != child.dwThreadId) ExitProcess(12);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    check_process_primary_token();
    _cputs("parent done\n");
    ExitProcess(code);
}
