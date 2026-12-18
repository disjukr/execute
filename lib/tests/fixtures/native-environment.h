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
    LONG (WINAPI *set)(WCHAR **,const WCHAR *,SIZE_T,const WCHAR *,SIZE_T)=(void *)GetProcAddress(nt,"RtlSetEnvironmentVar");
    LONG (WINAPI *query)(WCHAR *,const WCHAR *,SIZE_T,WCHAR *,SIZE_T,SIZE_T *)=(void *)GetProcAddress(nt,"RtlQueryEnvironmentVariable");
    LONG (WINAPI *expand)(WCHAR *,const WCHAR *,SIZE_T,WCHAR *,SIZE_T,SIZE_T *)=(void *)GetProcAddress(nt,"RtlExpandEnvironmentStrings");
    typedef struct { USHORT length,maximum; WCHAR *buffer; } env_string;
    LONG (WINAPI *set_u)(WCHAR **,env_string *,env_string *)=(void *)GetProcAddress(nt,"RtlSetEnvironmentVariable");
    LONG (WINAPI *query_u)(WCHAR *,env_string *,env_string *)=(void *)GetProcAddress(nt,"RtlQueryEnvironmentVariable_U");
    LONG (WINAPI *expand_u)(WCHAR *,env_string *,env_string *,ULONG *)=(void *)GetProcAddress(nt,"RtlExpandEnvironmentStrings_U");
    if (!set || !query || !expand || !set_u || !query_u || !expand_u || create(FALSE,&result.env)) ExitProcess(2600);
    const LONG small=(LONG)0xc0000023, missing=(LONG)0xc0000100, invalid=(LONG)0xc000000d;
    if (set(&result.env,L"X",0,L"abc",3)!=invalid || set(&result.env,L"X=Y",3,L"abc",3)!=invalid ||
        set(&result.env,L"X",1,NULL,0) || set(&result.env,L"X!",1,L"abc!",3)) ExitProcess(2601);

    WCHAR buf[6]={1,1,1,1,1,1};
    struct { SIZE_T n; DWORD guard; } len={0,0x98765432};
    if (query(result.env,L"x",1,NULL,0,&len.n)!=small || len.n!=4 ||
        query(result.env,L"x",1,buf,3,&len.n)!=small || len.n!=4 || *buf || buf[3]!=1 ||
        query(result.env,L"x",1,buf,4,&len.n) || len.n!=3 || lstrcmpW(buf,L"abc")) ExitProcess(2602);
    if (expand(result.env,L"%x%!!",4,buf,4,&len.n)!=small || len.n!=5 ||
        expand(result.env,L"%x%!!",4,buf,5,&len.n) || len.n!=5 || lstrcmpW(buf,L"abc!") ||
        buf[5]!=1 || len.guard!=0x98765432) ExitProcess(2603);
    if (set(&result.env,L"X",1,L"",0) || query(result.env,L"x",1,NULL,0,&len.n)!=small || len.n!=1 ||
        query(result.env,L"x",1,buf,1,&len.n) || len.n || *buf ||
        set(&result.env,L"X",1,NULL,0) || query(result.env,L"x",1,buf,1,&len.n)!=missing || len.n)
        ExitProcess(2604);

    env_string key={2,4,L"X"}, text={6,8,L"abc"}, out={0,6,buf}, expr={8,10,L"%X%!"};
    buf[3]=42;
    if (set_u(&result.env,&key,&text) || query_u(result.env,&key,&out) || out.length!=6 ||
        out.maximum!=6 || out.buffer!=buf || buf[2]!='c' || buf[3]!=42) ExitProcess(2605);
    ULONG bytes=0;
    out.maximum=sizeof(buf);
    if (expand_u(result.env,&expr,&out,&bytes) || bytes!=10 || out.length!=8 || lstrcmpW(buf,L"abc!") ||
        set_u(&result.env,&key,NULL) || query_u(result.env,&key,&out)!=missing || out.length) ExitProcess(2606);

    const DWORD chars=65537;
    WCHAR *large=HeapAlloc(GetProcessHeap(),0,(chars+1)*sizeof(WCHAR));
    if (!large) ExitProcess(2607);
    for (DWORD i=0;i<chars;++i) large[i]='q';
    if (set(&result.env,L"x",1,large,chars) || query(result.env,L"X",1,buf,6,&len.n)!=small ||
        len.n!=chars+1 || query(result.env,L"X",1,large,chars+1,&len.n) || len.n!=chars ||
        large[chars-1]!='q' || large[chars] || !HeapFree(GetProcessHeap(),0,large) ||
        destroy(result.env) || len.guard!=0x98765432 || result.guard!=0x12345678) ExitProcess(2608);
    if (!FreeLibrary(nt)) ExitProcess(2598);
}
