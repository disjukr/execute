static void check_dxgi_rtl_helpers(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    BOOL (NTAPI *own)(RTL_CRITICAL_SECTION *)=
        (void *)GetProcAddress(ntdll,"RtlIsCriticalSectionLockedByThread");
    DWORD (NTAPI *ansi_size)(const STRING *)=(void *)GetProcAddress(ntdll,"RtlxAnsiStringToUnicodeSize");
    ULONGLONG (WINAPI *mask)(ULONGLONG,DWORD,BYTE)=(void *)GetProcAddress(ntdll,"VerSetConditionMask");
    if (!own || !ansi_size || !mask || (mask(0,VER_MAJORVERSION,VER_EQUAL)&0x3f)!=(1ull<<3))
        ExitProcess(14);

    CHAR input[]={'a',0,'b','c'};
    STRING counted={sizeof(input),sizeof(input),input};
    if (ansi_size(&counted)!=(sizeof(input)+1)*sizeof(WCHAR)) ExitProcess(15);
    CRITICAL_SECTION section;
    InitializeCriticalSection(&section);
    if (own(&section)) ExitProcess(16);
    EnterCriticalSection(&section);
    EnterCriticalSection(&section);
    if (!own(&section)) ExitProcess(17);
    LeaveCriticalSection(&section);
    LeaveCriticalSection(&section);
    if (own(&section)) ExitProcess(18);
    DeleteCriticalSection(&section);
}
