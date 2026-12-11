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
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    BOOL (WINAPI *initialize)(PACL,DWORD,DWORD)=(void *)required(base,"InitializeAcl");
    BOOL (WINAPI *add)(PACL,DWORD,DWORD,PSID)=(void *)required(base,"AddAccessAllowedAce");
    BOOLEAN (WINAPI *valid)(PACL)=(void *)required(GetModuleHandleW(L"ntdll.dll"),"RtlValidAcl");
    struct { ACL acl; ACE_HEADER header; DWORD mask,sid[8]; } entry;
    if (!initialize(&entry.acl,sizeof(entry),ACL_REVISION) || !valid(&entry.acl) ||
        !add(&entry.acl,ACL_REVISION,GENERIC_READ,storage) || !valid(&entry.acl) ||
        entry.acl.AceCount!=1 || entry.header.AceType!=ACCESS_ALLOWED_ACE_TYPE ||
        entry.header.AceSize!=sizeof(entry)-sizeof(ACL) || entry.mask!=GENERIC_READ)
        ExitProcess(585);
    for (unsigned i=0;i<ARRAYSIZE(storage);i++) if (entry.sid[i]!=storage[i]) ExitProcess(586);
    if (add(&entry.acl,ACL_REVISION,GENERIC_WRITE,storage) ||
        GetLastError()!=ERROR_ALLOTTED_SPACE_EXCEEDED || entry.acl.AceCount!=1) ExitProcess(587);
    entry.header.AceSize=0;
    if (valid(&entry.acl) || add(&entry.acl,ACL_REVISION,GENERIC_WRITE,storage) ||
        GetLastError()!=ERROR_INVALID_ACL) ExitProcess(588);
}
