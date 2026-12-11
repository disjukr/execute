/* Known service SID from Wine dlls/ntdll/tests/rtl.c. */
static void check_service_sid(void)
{
    struct service_name { USHORT length,capacity; WCHAR *data; };
    LONG (WINAPI *create)(struct service_name *,PSID,DWORD *)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"RtlCreateServiceSid");
    const DWORD expected[]={80,3892056402u,659729507u,4115993473u,1921682939u,1565901394u};
    WCHAR name[]=L"TestService";
    struct service_name text={sizeof(name)-sizeof(WCHAR),sizeof(name),name};
    DWORD storage[8],size=0;
    if (create(NULL,NULL,&size)!=(LONG)0xc000000d ||
        create(&text,NULL,&size)!=(LONG)0xc0000023 || size!=sizeof(storage)) ExitProcess(579);
    for (unsigned round=0;round<2;round++) {
        if (create(&text,storage,&size) || size!=sizeof(storage) ||
            storage[0]!=0x0601 || storage[1]!=0x05000000) ExitProcess(580);
        for (unsigned i=0;i<ARRAYSIZE(expected);i++)
            if (storage[i+2]!=expected[i]) ExitProcess(581);
        name[0]=L't';
    }
}
