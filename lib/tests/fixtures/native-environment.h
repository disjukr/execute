/* The same block layout and ownership rules apply on both PE widths. */
static void check_native_environment(void)
{
    HMODULE nt=LoadLibraryW(L"ntdll.dll");
    LONG (WINAPI *create)(BOOLEAN,WCHAR **)=(void *)GetProcAddress(nt,"RtlCreateEnvironment");
    LONG (WINAPI *clone)(const void *,WCHAR **,ULONG)=(void *)GetProcAddress(nt,"RtlCreateEnvironmentEx");
    LONG (WINAPI *destroy)(WCHAR *)=(void *)GetProcAddress(nt,"RtlDestroyEnvironment");
    struct { WCHAR *env; DWORD guard; } result={NULL,0x12345678};
    if (!create || !clone || !destroy) ExitProcess(2590);
    if (create(FALSE,&result.env) || !result.env || *result.env || destroy(result.env) ||
        clone(NULL,&result.env,4) || !result.env || *result.env || destroy(result.env)) ExitProcess(2591);
    if (!SetEnvironmentVariableW(L"EXECUTE_ENV_TEST",L"first") || clone(NULL,&result.env,0) ||
        !result.env || !SetEnvironmentVariableW(L"EXECUTE_ENV_TEST",NULL)) ExitProcess(2592);
    BOOL found=FALSE;
    for (WCHAR *p=result.env;*p;p+=lstrlenW(p)+1)
        if (!lstrcmpW(p,L"EXECUTE_ENV_TEST=first")) found=TRUE;
    if (!found || destroy(result.env)) ExitProcess(2593);

    WCHAR wide[]=L"Y=2\0Z=3\0";
    char narrow[]="Y=2\0Z=3\0";
    const ULONG modes[]={0,1,3};
    for (UINT mode=0;mode<ARRAYSIZE(modes);mode++) {
        ULONG flags=modes[mode];
        const void *source=flags ? (void *)narrow : (void *)wide;
        if (clone(source,&result.env,flags) || !result.env || result.env==source) ExitProcess(2594);
        for (UINT i=0;i<ARRAYSIZE(wide);++i)
            if (result.env[i]!=wide[i]) ExitProcess(2595);
        if (destroy(result.env)) ExitProcess(2596);
    }
    result.env=wide;
    if (clone(NULL,&result.env,1)!=(LONG)0xc0000030 || clone(wide,&result.env,4)!=(LONG)0xc0000030 ||
        clone(wide,&result.env,2)!=(LONG)0xc00000f1 || clone(NULL,&result.env,8)!=(LONG)0xc00000f1 ||
        result.env!=wide || result.guard!=0x12345678) ExitProcess(2597);
    if (!FreeLibrary(nt)) ExitProcess(2598);
}
