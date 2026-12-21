#include <windows.h>

__declspec(dllimport) DWORD WINAPI SheChangeDirExW(LPCWSTR);
/* Deliberately not beside the parent EXE. */
static const WCHAR initial[]=L"C:\\Workspace\\Start";
static const WCHAR changed[]=L"C:\\Workspace\\Start\\build";
static const WCHAR other[]=L"C:\\Workspace\\Start\\other";
static BOOL same(const WCHAR *a,const WCHAR *b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void expect_directory(const WCHAR *directory,UINT code)
{
    WCHAR out[MAX_PATH];
    out[0]=L'!';
    DWORD needed=0;
    while (directory[needed]) ++needed;
    if (GetCurrentDirectoryW(0,NULL)!=needed+1 ||
        GetCurrentDirectoryW(needed,out)!=needed+1 || out[0]!=L'!' ||
        GetCurrentDirectoryW(ARRAYSIZE(out),out)!=needed || !same(out,directory))
        ExitProcess(code);
    char narrow[MAX_PATH];
    narrow[0]='!';
    if (GetCurrentDirectoryA(0,NULL)!=needed+1 ||
        GetCurrentDirectoryA(needed,narrow)!=needed+1 || narrow[0]!='!' ||
        GetCurrentDirectoryA(ARRAYSIZE(narrow),narrow)!=needed)
        ExitProcess(code);
    for (DWORD i=0;i<=needed;++i) if (narrow[i]!=directory[i]) ExitProcess(code);
}
static void expect_relative_file(BYTE expected,UINT code)
{
    HANDLE file=CreateFileW(L"state.dat",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) ExitProcess(code);
    DWORD count=0;
    BYTE value=0;
    if (!ReadFile(file,&value,1,&count,NULL) || count!=1 || value!=expected || !CloseHandle(file))
        ExitProcess(code+1);
}
#ifdef CWD_FIXTURE_DLL
__declspec(dllexport) DWORD WINAPI TestCwdValue(void) { return 73; }
#elif defined(CWD_FIXTURE_CHILD)
void start(void)
{
    expect_directory(changed,51);
    if (SheChangeDirExW(L"..\\other")) ExitProcess(52);
    expect_directory(other,53);
    expect_relative_file('O',54);
    ExitProcess(42);
}
#else
void start(void)
{
    expect_directory(initial,1);
    if (!SetDllDirectoryW(L"C:\\Workspace\\\x30c6\x30b9\x30c8") || !SetDllDirectoryW(NULL))
        ExitProcess(61);
    OSVERSIONINFOEXA version={.dwOSVersionInfoSize=sizeof(version),.dwMajorVersion=6};
    DWORDLONG mask=VerSetConditionMask(0,VER_MAJORVERSION,VER_GREATER_EQUAL);
    if (!VerifyVersionInfoA(&version,VER_MAJORVERSION,mask)) ExitProcess(62);
    version.dwMajorVersion=100;
    if (VerifyVersionInfoA(&version,VER_MAJORVERSION,mask) || GetLastError()!=ERROR_OLD_WIN_VERSION)
        ExitProcess(63);
    if (SheChangeDirExW(L".") || SheChangeDirExW(L"") || SheChangeDirExW(L"build"))
        ExitProcess(2);
    expect_directory(changed,3);
    if (SheChangeDirExW(L"Missing")!=ERROR_ACCESS_DENIED ||
        SheChangeDirExW(L"state.dat")!=ERROR_ACCESS_DENIED ||
        SheChangeDirExW(L"\\\\server\\share")!=ERROR_ACCESS_DENIED ||
        SheChangeDirExW(L"C:driveRelative")!=ERROR_ACCESS_DENIED ||
        SheChangeDirExW(NULL)!=ERROR_ACCESS_DENIED) ExitProcess(4);
    expect_directory(changed,5);
    expect_relative_file('B',6);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'0') ExitProcess(42);
    if (!SetCurrentDirectoryW(L"\\\\?\\C:\\Workspace\\Start\\other")) ExitProcess(63);
    expect_directory(other,64);
    expect_relative_file('O',65);
    if (!SetCurrentDirectoryW(changed)) ExitProcess(67);

    typedef DWORD (WINAPI *value_fn)(void);
    HMODULE dll=LoadLibraryW(L"cwd-test.dll");
    value_fn value=(value_fn)GetProcAddress(dll,"TestCwdValue");
    if (!value || value()!=73) ExitProcess(8);

    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION child;
    WCHAR command[]=L"shell-cwd-child.exe";
    if (!CreateProcessW(command,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child))
        ExitProcess(9);
    DWORD code=0;
    if (WaitForSingleObject(child.hProcess,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(10);
    if (code!=42) ExitProcess(100+code);
    if (!CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(11);
    expect_directory(changed,12); /* Child chdir must not reach the parent. */
    expect_relative_file('B',13);
    if (SheChangeDirExW(L"C:/Workspace/Start/other/..") ||
        SheChangeDirExW(L"\\Workspace\\Start")) ExitProcess(15);
    expect_directory(initial,16);
    expect_relative_file('I',17);
    ExitProcess(42);
}
#endif
