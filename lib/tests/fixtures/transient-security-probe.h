static void check_transient_object_security(void)
{
    HMODULE sechost=LoadLibraryW(L"sechost.dll");
    LONG (WINAPI *query)(ULONG,const WCHAR *,PSECURITY_DESCRIPTOR *)=
        (void *)GetProcAddress(sechost,"QueryTransientObjectSecurityDescriptor");
    void (WINAPI *release)(PSECURITY_DESCRIPTOR)=
        (void *)GetProcAddress(sechost,"FreeTransientObjectSecurityDescriptor");
    if (!query || !release) ExitProcess(560);
    PSECURITY_DESCRIPTOR marker=(PSECURITY_DESCRIPTOR)(ULONG_PTR)0x12345678;
    PSECURITY_DESCRIPTOR found=marker;
    SetLastError(139);
    if (query(9,L"ExecuteNoSuchTransientPolicy",&found)!=(LONG)0xc0000034 || found!=marker ||
        query(7,L"ExecuteNoSuchTransientPolicy",&found)!=(LONG)0xc000000d ||
        query(9,NULL,&found)!=(LONG)0xc000000d ||
        query(9,L"ExecuteNoSuchTransientPolicy",NULL)!=(LONG)0xc000000d ||
        found!=marker || GetLastError()!=139)
        ExitProcess(561);
    release(NULL);
    if (GetLastError()!=139) ExitProcess(562);
}
