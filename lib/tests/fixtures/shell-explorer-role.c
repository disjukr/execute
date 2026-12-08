#include <windows.h>
#ifdef BUILD_ROLE_PROVIDER

static volatile LONG server_mode;

#if ROLE_PROVIDER_KIND == 1
__declspec(dllexport) const volatile LONG *WINAPI Global_WindowsStorage_esServerMode(void)
{ return &server_mode; }
#elif ROLE_PROVIDER_KIND == 3
__declspec(dllexport) const volatile LONG *WINAPI Global_WindowsStorage_esServerMode(void)
{ return (const LONG *)(UINT_PTR)0x1234; } /* Not a readable word in this guest module. */
#endif

__declspec(dllexport) LONG WINAPI SetExplorerServerMode(LONG mode)
{
    server_mode=mode;
    return 0;
}

#else

__declspec(dllimport) BOOL WINAPI OrdinalDesktopExplorerRole(void);

static void expect_role(BOOL expected,UINT code)
{
    SetLastError(0x1234);
    if (OrdinalDesktopExplorerRole()!=expected || GetLastError()!=0x1234)
        ExitProcess(code);
}

void start(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC named=GetProcAddress(shell,"IsDesktopExplorerProcess");
    if (!named || GetProcAddress(shell,(LPCSTR)(UINT_PTR)942)!=named) ExitProcess(1);

    expect_role(FALSE,2);
    if (GetModuleHandleW(L"Windows.Storage.dll")) ExitProcess(3);
    const WCHAR *arg=GetCommandLineW();
    while (*arg) ++arg;
    UINT mode=arg[-1]-L'0';
    if (!mode) ExitProcess(42);

    HMODULE storage=LoadLibraryW(L"Windows.Storage.dll");
    typedef LONG (WINAPI *setter)(LONG);
    setter set=(setter)GetProcAddress(storage,"SetExplorerServerMode");
    if (!set) ExitProcess(4);
    expect_role(FALSE,5);
    if (set(1)!=0) ExitProcess(6);
    expect_role(FALSE,7);
    if (set(3)!=0) ExitProcess(8);
    expect_role(mode==1,9);
    expect_role(mode==1,10); /* stable snapshot until the explicit value changes */
    if (set(0)!=0) ExitProcess(11);
    expect_role(FALSE,12);
    if (GetModuleHandleW(L"NeverLoadGuestRole.dll")) ExitProcess(13);
    ExitProcess(42);
}
#endif
