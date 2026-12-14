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

    BOOL (WINAPI *init_sid)(PSID,PSID_IDENTIFIER_AUTHORITY,BYTE)=(void *)required(base,"InitializeSid");
    BOOL (WINAPI *init_sd)(PSECURITY_DESCRIPTOR,DWORD)=(void *)required(base,"InitializeSecurityDescriptor");
    BOOL (WINAPI *dacl)(PSECURITY_DESCRIPTOR,BOOL,PACL,BOOL)=(void *)required(base,"SetSecurityDescriptorDacl");
    BOOL (WINAPI *sacl)(PSECURITY_DESCRIPTOR,BOOL,PACL,BOOL)=(void *)required(base,"SetSecurityDescriptorSacl");
    BOOL (WINAPI *label)(PACL,DWORD,DWORD,DWORD,PSID)=(void *)required(base,"AddMandatoryAce");
    SID_IDENTIFIER_AUTHORITY authority=SECURITY_MANDATORY_LABEL_AUTHORITY;
    SID sid;
    SECURITY_DESCRIPTOR sd;
    if (!init_sid(&sid,&authority,1) || sid.Revision!=SID_REVISION || sid.SubAuthorityCount!=1 ||
        sid.IdentifierAuthority.Value[5]!=16 || !initialize(&entry.acl,sizeof(entry),ACL_REVISION))
        ExitProcess(592);
    sid.SubAuthority[0]=SECURITY_MANDATORY_MEDIUM_RID;
    if (label(&entry.acl,ACL_REVISION,0,0x80,&sid) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        entry.acl.AceCount || !label(&entry.acl,ACL_REVISION,0,SYSTEM_MANDATORY_LABEL_NO_WRITE_UP,&sid) ||
        !valid(&entry.acl) || entry.acl.AceCount!=1 || entry.header.AceType!=SYSTEM_MANDATORY_LABEL_ACE_TYPE ||
        entry.mask!=SYSTEM_MANDATORY_LABEL_NO_WRITE_UP || entry.sid[2]!=SECURITY_MANDATORY_MEDIUM_RID)
        ExitProcess(593);
    if (!init_sd(&sd,SECURITY_DESCRIPTOR_REVISION) || sd.Control || sd.Sacl || sd.Dacl ||
        !sacl(&sd,TRUE,&entry.acl,FALSE) || !dacl(&sd,TRUE,NULL,TRUE) || sd.Sacl!=&entry.acl ||
        sd.Dacl || sd.Control!=(SE_SACL_PRESENT|SE_DACL_PRESENT|SE_DACL_DEFAULTED) ||
        !sacl(&sd,FALSE,NULL,FALSE) || (sd.Control&SE_SACL_PRESENT)) ExitProcess(594);
    HMODULE advapi=LoadLibraryW(L"advapi32.dll");
    PSID_IDENTIFIER_AUTHORITY (WINAPI *id)(PSID)=(void *)required(advapi,"GetSidIdentifierAuthority");
    BOOL (WINAPI *add_ex)(PACL,DWORD,DWORD,DWORD,PSID)=(void *)required(advapi,"AddAccessAllowedAceEx");
    BOOL (WINAPI *get)(PACL,DWORD,void **)=(void *)required(advapi,"GetAce");
    BOOL (WINAPI *remove_ace)(PACL,DWORD)=(void *)required(advapi,"DeleteAce");
    BOOL (WINAPI *get_dacl)(PSECURITY_DESCRIPTOR,BOOL *,PACL *,BOOL *)=
        (void *)required(advapi,"GetSecurityDescriptorDacl");
    BOOL present=FALSE,defaulted=TRUE;
    PACL acl=NULL;
    void *ace=NULL;
    if (id(&sid)!=&sid.IdentifierAuthority || !initialize(&entry.acl,sizeof(entry),ACL_REVISION) ||
        !add_ex(&entry.acl,ACL_REVISION,OBJECT_INHERIT_ACE,GENERIC_READ,&sid) ||
        !add_ex(&entry.acl,ACL_REVISION,CONTAINER_INHERIT_ACE,GENERIC_WRITE,&sid) ||
        !dacl(&sd,TRUE,&entry.acl,FALSE) || !get_dacl(&sd,&present,&acl,&defaulted) ||
        !present || defaulted || acl!=&entry.acl || !get(acl,0,&ace) || ace!=&entry.header ||
        entry.header.AceFlags!=OBJECT_INHERIT_ACE || !remove_ace(acl,0) || acl->AceCount!=1 ||
        entry.header.AceFlags!=CONTAINER_INHERIT_ACE || entry.mask!=GENERIC_WRITE ||
        get(acl,1,&ace) || GetLastError()!=ERROR_INVALID_PARAMETER || !remove_ace(acl,0) ||
        acl->AceCount || remove_ace(acl,0) || !valid(acl))
        ExitProcess(2183);
    BOOL (WINAPI *apply)(HANDLE,SECURITY_INFORMATION,PSECURITY_DESCRIPTOR)=
        (void *)required(base,"SetKernelObjectSecurity");
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!event || apply(event,OWNER_SECURITY_INFORMATION,&sd) || GetLastError()!=ERROR_INVALID_SECURITY_DESCR ||
        apply(event,DACL_SECURITY_INFORMATION,&sd) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        !SetEvent(event) || !CloseHandle(event) || apply(event,DACL_SECURITY_INFORMATION,&sd) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(602);
}
