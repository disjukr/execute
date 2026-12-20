#include <windows.h>
#include <shellapi.h>

static const WCHAR child_path[] = L"C:\\Guest Apps\\child payload.exe";
static const WCHAR arguments[] = L"\"one two\" a\\b \"embedded\\\"quote\" \"\" &literal";
static BOOL same(LPCWSTR a,LPCWSTR b)
{
    do { if (*a != *b++) return FALSE; } while (*a++);
    return TRUE;
}

#ifdef SHELL_EXEC_CHILD
__declspec(dllimport) int __cdecl _cputs(const char *);

void start(void)
{
    int argc;
    LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (argv && argc==1) {
        static WCHAR path[4096];
        DWORD length=GetModuleFileNameW(NULL,path,ARRAYSIZE(path));
        if (length<=2048 || length>=ARRAYSIZE(path) || !same(argv[0],path)) ExitProcess(57);
        if (LocalFree(argv)) ExitProcess(58);
        ExitProcess(42);
    }
    if (argv && argc==2) {
        const int length=32766-(ARRAYSIZE(child_path)-1)-3;
        if (!same(argv[0],child_path) || GetCommandLineW()[32766] ||
            argv[1][length-1]!=L'한' || argv[1][length]) ExitProcess(54);
        for (int i=0;i<length-1;i++) if (argv[1][i]!='x') ExitProcess(55);
        if (LocalFree(argv)) ExitProcess(56);
        ExitProcess(42);
    }
    if (!argv || argc!=6 || !same(argv[0],child_path) || !same(argv[1],L"one two") ||
        !same(argv[2],L"a\\b") || !same(argv[3],L"embedded\"quote") || *argv[4] || !same(argv[5],L"&literal")) ExitProcess(51);
    if (LocalFree(argv)) ExitProcess(52);
    HANDLE marker = CreateFileW(L"context marker.txt",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    BYTE byte;
    DWORD n;
    if (marker == INVALID_HANDLE_VALUE || !ReadFile(marker,&byte,1,&n,NULL) || n!=1 || byte!=42)
        ExitProcess(53);
    CloseHandle(marker);
    _cputs("Guest shell child verified\n");
    ExitProcess(42);
}
#else
static BOOL rejected(LPCWSTR file,LPCWSTR verb,LPCWSTR dir,DWORD mask,int show,
                     DWORD error, UINT_PTR hinst)
{
    SHELLEXECUTEINFOW info = {
        .cbSize = sizeof(info), .fMask = mask, .lpFile = file, .lpVerb = verb,
        .lpDirectory = dir, .nShow = show, .hProcess = (HANDLE)(UINT_PTR)1,
    };
    return !ShellExecuteExW(&info) && GetLastError()==error &&
           (UINT_PTR)info.hInstApp==hinst && info.hProcess==NULL;
}

void start(void)
{
    if (ShellExecuteExW(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(1);
    SHELLEXECUTEINFOW info = {.cbSize = sizeof(info)-1, .hProcess = (HANDLE)(UINT_PTR)1,
                              .hInstApp = (HINSTANCE)(UINT_PTR)999};
    if (ShellExecuteExW(&info) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        info.hProcess!=(HANDLE)(UINT_PTR)1 || info.hInstApp!=(HINSTANCE)(UINT_PTR)999) ExitProcess(2);

    if (!rejected(L"ms-calculator:",NULL,NULL,0,SW_SHOWDEFAULT,ERROR_NO_ASSOCIATION,SE_ERR_NOASSOC) ||
        !rejected(L"https://example.invalid/app.exe",NULL,NULL,0,SW_SHOWDEFAULT,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"\\\\server\\shares\\app.exe",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"\\\\?\\C:\\app.exe",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"C:\\Guest Apps\\..\\else.exe",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"C:\\Guest Apps\\CON   .exe",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"C:\\Guest Apps\\child payload.exe:alt",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"child payload.exe",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF) ||
        !rejected(L"\"C:\\Guest Apps\\child payload.exe\" & echo no",NULL,NULL,0,SW_SHOWNORMAL,ERROR_INVALID_NAME,SE_ERR_FNF))
        ExitProcess(3);
    if (!rejected(L"C:\\Guest Apps\\data.txt",NULL,NULL,0,SW_SHOWDEFAULT,ERROR_NO_ASSOCIATION,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"runas",NULL,0,SW_SHOWDEFAULT,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"print",NULL,0,SW_SHOWDEFAULT,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"open",L"D:\\Different",0,SW_SHOWDEFAULT,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"open",NULL,SEE_MASK_INVOKEIDLIST,SW_SHOWDEFAULT,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"open",NULL,SEE_MASK_WAITFORINPUTIDLE,SW_SHOWDEFAULT,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC) ||
        !rejected(child_path,L"open",NULL,0,SW_HIDE,ERROR_NOT_SUPPORTED,SE_ERR_NOASSOC)) ExitProcess(4);

    static WCHAR too_long[32768];
    for (unsigned i=0;i<ARRAYSIZE(too_long)-1;++i) too_long[i]=L'x';
    info.cbSize=sizeof(info);
    info.fMask=SEE_MASK_NOCLOSEPROCESS;
    info.lpFile=child_path;
    info.lpParameters=too_long;
    info.nShow=SW_SHOWDEFAULT;
    if (ShellExecuteExW(&info) || GetLastError()!=ERROR_FILENAME_EXCED_RANGE || info.hProcess) ExitProcess(5);
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION process;
    if (CreateProcessW(child_path,too_long,NULL,NULL,FALSE,0,NULL,NULL,&si,&process) ||
        GetLastError()!=ERROR_FILENAME_EXCED_RANGE) ExitProcess(10);

    if ((UINT_PTR)ShellExecuteW(NULL,NULL,L"C:\\Guest Apps\\missing.exe",NULL,NULL,SW_SHOWNORMAL)!=SE_ERR_FNF ||
        GetLastError()!=ERROR_FILE_NOT_FOUND) ExitProcess(6);
    SHELLEXECUTEINFOA ansi={.cbSize=sizeof(ansi)-1,.fMask=SEE_MASK_NOCLOSEPROCESS,
        .lpVerb="Open",.lpFile="C:\\Guest Apps\\child payload.exe",.lpDirectory="C:\\Guest Apps",
        .lpParameters="\"one two\" a\\b \"embedded\\\"quote\" \"\" &literal",.nShow=SW_SHOWNORMAL,
        .hProcess=(HANDLE)(UINT_PTR)1};
    if (ShellExecuteExA(&ansi) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        ansi.hProcess!=(HANDLE)(UINT_PTR)1) ExitProcess(12);
    if ((UINT_PTR)ShellExecuteA(NULL,"print",ansi.lpFile,NULL,NULL,SW_SHOWNORMAL)!=SE_ERR_NOASSOC ||
        GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(13);

    LPCWSTR mode = GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1] == L'0') ExitProcess(42);

    const int length=32766-(ARRAYSIZE(child_path)-1)-3;
    too_long[length-1]=L'한';
    too_long[length]=0;
    DWORD code;
    if (!ShellExecuteExW(&info) || !info.hProcess ||
        WaitForSingleObject(info.hProcess,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(info.hProcess,&code) || code!=42 || !CloseHandle(info.hProcess))
        ExitProcess(11);

    info.lpFile=L"\"C:\\Guest Apps\\child payload.exe\"";
    info.lpParameters=arguments;
    info.lpVerb=L"OpEn";
    info.lpDirectory=L"c:\\GUEST APPS\\";
    info.fMask=SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_UNICODE | SEE_MASK_NO_CONSOLE;
    SetLastError(0x4321);
    if (!ShellExecuteExW(&info) || GetLastError()!=0x4321 || !info.hProcess ||
        (UINT_PTR)info.hInstApp!=33 || WaitForSingleObject(info.hProcess,INFINITE)!=WAIT_OBJECT_0) ExitProcess(7);
    if (!GetExitCodeProcess(info.hProcess,&code) || code!=42 || !CloseHandle(info.hProcess)) ExitProcess(8);
    ansi.cbSize=sizeof(ansi);
    SetLastError(0x1234);
    if (!ShellExecuteExA(&ansi) || GetLastError()!=0x1234 || (UINT_PTR)ansi.hInstApp!=33 ||
        !ansi.hProcess || WaitForSingleObject(ansi.hProcess,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(ansi.hProcess,&code) || code!=42 || !CloseHandle(ansi.hProcess))
        ExitProcess(14);
    if ((UINT_PTR)ShellExecuteW(NULL,NULL,child_path,arguments,NULL,SW_SHOWNORMAL)!=33) ExitProcess(9);
    ExitProcess(42);
}
#endif
