/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);
static volatile unsigned break_count;

static LONG WINAPI breakpoint_filter(EXCEPTION_POINTERS *p)
{
    if (!p || !p->ExceptionRecord || !p->ContextRecord || ++break_count!=1 ||
        p->ExceptionRecord->ExceptionCode!=EXCEPTION_BREAKPOINT ||
        p->ExceptionRecord->ExceptionFlags || p->ExceptionRecord->NumberParameters!=1 ||
        p->ExceptionRecord->ExceptionInformation[0] ||
        (ULONG_PTR)p->ExceptionRecord->ExceptionAddress!=p->ContextRecord->Rip ||
        *(const BYTE *)p->ContextRecord->Rip!=0xcc) ExitProcess(81);
    ++p->ContextRecord->Rip;
    return EXCEPTION_CONTINUE_EXECUTION;
}

__declspec(noinline) static void check_debug_apis(HMODULE kernelbase)
{
    BOOL (WINAPI *mitigation)(HANDLE,PROCESS_MITIGATION_POLICY,void *,SIZE_T)=(void *)
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetProcessMitigationPolicy");
    void (WINAPI *output)(LPCWSTR)=(void *)GetProcAddress(kernelbase,"OutputDebugStringW");
    void (WINAPI *debug_break)(void)=(void *)GetProcAddress(kernelbase,"DebugBreak");
    LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *set_filter)(LPTOP_LEVEL_EXCEPTION_FILTER)=(void *)
        GetProcAddress(kernelbase,"SetUnhandledExceptionFilter");
    PROCESS_MITIGATION_DEP_POLICY dep;
    if (!mitigation || !output || !debug_break || !set_filter ||
        !mitigation((HANDLE)-1,ProcessDEPPolicy,&dep,sizeof(dep)) ||
        !dep.Enable || !dep.DisableAtlThunkEmulation || !dep.Permanent) ExitProcess(77);
    if (mitigation((HANDLE)-1,ProcessDEPPolicy,&dep,0) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(78);
    SetLastError(4312);
    output(L"KernelBase diagnostic probe");
    if (GetLastError()!=4312) ExitProcess(79);
    LPTOP_LEVEL_EXCEPTION_FILTER old=set_filter(breakpoint_filter);
    debug_break();
    __asm__ volatile("nop");
    if (set_filter(old)!=breakpoint_filter || break_count!=1) ExitProcess(80);
}

void Start(void)
{
    const WCHAR mode=*GetCommandLineW();
    if (mode==L'B') {
        HMODULE kernelbase=LoadLibraryW(L"kernelbase.dll");
        void (WINAPI *debug_break)(void)=(void *)GetProcAddress(kernelbase,"DebugBreak");
        if (!debug_break) ExitProcess(82);
        debug_break();
        ExitProcess(83);
    }
    check_debug_apis(LoadLibraryW(L"kernelbase.dll"));
    __asm__ volatile("nop");
    _cputs("breakpoint:filter-resumed-and-debug-state-verified\n");
    ExitProcess(42);
}
