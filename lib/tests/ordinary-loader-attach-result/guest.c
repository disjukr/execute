/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);

static void report_error(DWORD error)
{
    static const char digits[]="0123456789abcdef";
    char line[]="last-error:00000000\n";
    for (unsigned i=0;i<8;i++) line[11+i]=digits[(error>>(28-4*i))&15];
    _cputs(line);
}

void Start(void)
{
    const BOOL rejecting=*GetCommandLineW()==L'R';
    const WCHAR *name=rejecting ? L"attach-reject.dll" : L"attach-control.dll";
    const WCHAR *path=rejecting ? L"C:\\Fixture\\attach-reject.dll" : L"C:\\Fixture\\attach-control.dll";
    if (GetModuleHandleW(name) || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(10);

    SetLastError(0);
    const HMODULE loaded=LoadLibraryW(path);
    const DWORD load_error=GetLastError();
    _cputs(loaded ? "load:returned-handle\n" : "load:returned-null\n");
    report_error(load_error);

    SetLastError(0);
    const HMODULE visible=GetModuleHandleW(name);
    const DWORD lookup_error=GetLastError();
    /* Compare only NULL/identity; do not dereference or otherwise use a handle. */
    _cputs(visible ? "lookup:returned-handle\n" : "lookup:returned-null\n");
    report_error(lookup_error);
    if (rejecting) {
        if (loaded || load_error!=ERROR_DLL_INIT_FAILED) ExitProcess(11);
        if (visible || lookup_error!=ERROR_MOD_NOT_FOUND) ExitProcess(12);
    } else if (!loaded || loaded!=visible) ExitProcess(13);
    ExitProcess(42);
}
