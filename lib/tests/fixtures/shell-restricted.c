#include <windows.h>
#include <shlobj.h>

/* Resolve through Shell32's ordinal table, as native comdlg32.dll does. */
__declspec(dllimport) DWORD WINAPI OrdinalRestricted(RESTRICTIONS restriction);

int start(void)
{
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    BOOL configured=command[-1]==L'1';
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!shell || GetProcAddress(shell,"SHRestricted")!=(FARPROC)OrdinalRestricted ||
        GetProcAddress(shell,MAKEINTRESOURCEA(100))!=(FARPROC)OrdinalRestricted ||
        GetProcAddress(shell,MAKEINTRESOURCEA(99)) || GetProcAddress(shell,MAKEINTRESOURCEA(101)))
        ExitProcess(1);
    if (OrdinalRestricted((RESTRICTIONS)0x4000004c)!=(configured ? 0x80420001u : 0))
        ExitProcess(2);
    if (OrdinalRestricted(REST_NONETCONNECTDISCONNECT)!=(configured ? 7u : 0))
        ExitProcess(3);
    if (OrdinalRestricted(REST_NOPRINTERADD))
        ExitProcess(4);
    if (OrdinalRestricted(REST_NONE) || OrdinalRestricted((RESTRICTIONS)0xffffffffu))
        ExitProcess(5);
    ExitProcess(42);
}
