#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) void WINAPI OrdinalShellSettings(LPSHELLSTATE,DWORD,BOOL);

static union { SHELLSTATE state; BYTE bytes[sizeof(SHELLSTATE)+8]; } dest;
static UINT call(const BYTE initial,BOOL show,DWORD mask,BOOL set,BOOL named)
{
    for (UINT i=0;i<sizeof(dest.bytes);++i) dest.bytes[i]=initial;
    BYTE first=(initial&~2)|(show ? 2 : 0);
    SetLastError(0x135796);
    if (named) SHGetSetSettings(&dest.state,mask,set);
    else OrdinalShellSettings(&dest.state,mask,set);
    if (GetLastError()!=0x135796 || dest.bytes[0]!=first) return 1;
    for (UINT i=1;i<sizeof(dest.bytes);++i) if (dest.bytes[i]!=initial) return 2;
    return 0;
}
void start(void)
{
    LPCWSTR cmd=GetCommandLineW(),end=cmd;
    while (*end) ++end;
    BOOL provider=end>cmd && end[-1]==L'1';
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC name=GetProcAddress(shell,"SHGetSetSettings");
    if (!name || GetProcAddress(shell,(LPCSTR)(UINT_PTR)68)!=name) ExitProcess(1);

    SetLastError(0x246813);
    OrdinalShellSettings(NULL,SSF_SHOWEXTENSIONS,FALSE);
    if (GetLastError()!=0x246813 ||
        call(0xa5,FALSE,0,FALSE,FALSE) ||
        call(0xa7,TRUE,0x80000000u|SSF_SHOWALLOBJECTS,FALSE,TRUE) ||
        call(0xa7,TRUE,SSF_SHOWEXTENSIONS,TRUE,FALSE) ||
        call(0xa5,FALSE,SSF_SHOWEXTENSIONS|0x80000000u,TRUE,TRUE)) ExitProcess(2);

    if (!provider) {
        if (call(0,FALSE,SSF_SHOWEXTENSIONS,FALSE,FALSE) ||
            call(0xa7,TRUE,SSF_SHOWEXTENSIONS,FALSE,TRUE)) ExitProcess(3);
        ExitProcess(42);
    }
    /* Direct real COMDLG caller model: zeroed 32-byte struct, read mask #2. */
    if (call(0,TRUE,SSF_SHOWEXTENSIONS,FALSE,FALSE)) ExitProcess(10);
    if (call(0xa7,FALSE,SSF_SHOWEXTENSIONS|SSF_SHOWALLOBJECTS,FALSE,TRUE)) ExitProcess(11);
    if (call(0xa7,FALSE,SSF_SHOWEXTENSIONS,FALSE,FALSE)) ExitProcess(12); /* nonzero DWORD */
    if (call(0xa5,FALSE,SSF_SHOWEXTENSIONS,FALSE,TRUE)) ExitProcess(13);  /* wrong type */
    if (call(0xa7,TRUE,SSF_SHOWEXTENSIONS,FALSE,FALSE)) ExitProcess(14); /* short DWORD */
    if (call(0xa7,TRUE,SSF_SHOWEXTENSIONS,FALSE,TRUE)) ExitProcess(15);  /* oversized DWORD */
    if (call(0xa7,TRUE,SSF_SHOWEXTENSIONS,FALSE,FALSE)) ExitProcess(16); /* missing value */
    if (call(0xa5,FALSE,SSF_SHOWEXTENSIONS,FALSE,TRUE)) ExitProcess(17);  /* denied value */
    if (call(0xa7,TRUE,SSF_SHOWEXTENSIONS,FALSE,FALSE)) ExitProcess(18); /* denied key */
    ExitProcess(42);
}
