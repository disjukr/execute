#include <windows.h>
#include <aclapi.h>
#include <evntprov.h>
#include <sddl.h>

static void tokens(void)
{
    struct { HANDLE token; DWORD sentinel; } process={NULL,42}, copy={NULL,43}, current={NULL,44};
    if (OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&current.token) ||
        GetLastError()!=ERROR_NO_TOKEN || current.token || current.sentinel!=44) ExitProcess(21);
    if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&process.token) ||
        process.sentinel!=42 || !DuplicateTokenEx(process.token,TOKEN_QUERY|TOKEN_IMPERSONATE,NULL,
        SecurityImpersonation,TokenImpersonation,&copy.token) || copy.sentinel!=43) ExitProcess(22);
    LUID privilege;
    WCHAR name[32];
    DWORD length=ARRAYSIZE(name);
    if (!LookupPrivilegeValueA(NULL,"SeChangeNotifyPrivilege",&privilege) ||
        privilege.LowPart!=23 || privilege.HighPart ||
        !LookupPrivilegeNameW(NULL,&privilege,name,&length) || lstrcmpW(name,L"SeChangeNotifyPrivilege") ||
        LookupPrivilegeValueW(NULL,L"UnknownPrivilege",&privilege) || GetLastError()!=ERROR_NO_SUCH_PRIVILEGE ||
        AdjustTokenPrivileges(process.token,TRUE,NULL,0,NULL,NULL) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(36);
    struct { DWORD bytes[96]; DWORD after; } storage;
    storage.after=42;
    DWORD size=0;
    HMODULE security=LoadLibraryW(L"api-ms-win-security-base-l1-1-0.dll");
    BOOL (WINAPI *token_info)(HANDLE,TOKEN_INFORMATION_CLASS,void *,DWORD,DWORD *)=
        (void *)GetProcAddress(security,"GetTokenInformation");
    HMODULE base=LoadLibraryW(L"api-ms-win-core-processthreads-l1-1-0.dll");
    if (!security || !token_info || !base || !GetProcAddress(base,"OpenProcessToken")) ExitProcess(48);
    if (token_info(process.token,TokenUser,NULL,0,&size) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || size<=sizeof(TOKEN_USER) ||
        size>sizeof(storage.bytes)) ExitProcess(26);
    storage.bytes[size/4]=43;
    TOKEN_USER *user=(TOKEN_USER *)storage.bytes;
    if (!GetTokenInformation(process.token,TokenUser,user,size,&size) ||
        user->User.Sid!=user+1 || !IsValidSid(user->User.Sid) ||
        size!=sizeof(*user)+GetLengthSid(user->User.Sid) ||
        storage.bytes[size/4]!=43) ExitProcess(27);
    struct { void *value; DWORD sentinel; } sidbuf={NULL,42}, text={NULL,43}, sd={NULL,44};
    if (!ConvertStringSidToSidW(L"S-1-5-32-544",&sidbuf.value) || !IsValidSid(sidbuf.value) ||
        !ConvertSidToStringSidW(sidbuf.value,(WCHAR **)&text.value) ||
        lstrcmpW(text.value,L"S-1-5-32-544") || sidbuf.sentinel!=42 || text.sentinel!=43 ||
        LocalFree(text.value) || LocalFree(sidbuf.value)) ExitProcess(34);
    DWORD sd_size;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)",SDDL_REVISION_1,
            &sd.value,&sd_size) || sd_size<=sizeof(SECURITY_DESCRIPTOR_RELATIVE) ||
        !(((SECURITY_DESCRIPTOR_RELATIVE *)sd.value)->Control&SE_SELF_RELATIVE) ||
        sd.sentinel!=44 || LocalFree(sd.value)) ExitProcess(35);
    TOKEN_GROUPS *groups=(TOKEN_GROUPS *)storage.bytes;
    if (!GetTokenInformation(process.token,TokenGroups,groups,sizeof(storage.bytes),&size) ||
        !groups->GroupCount || size>sizeof(storage.bytes)) ExitProcess(28);
    BYTE *sid=(BYTE *)&groups->Groups[groups->GroupCount];
    for (DWORD i=0;i<groups->GroupCount;i++) {
        if (groups->Groups[i].Sid!=sid || !IsValidSid(sid)) ExitProcess(29);
        sid+=GetLengthSid(sid);
    }
    if (sid!=(BYTE *)groups+size || storage.after!=42) ExitProcess(30);
    BOOL (WINAPI *check)(HANDLE,PSID,DWORD,BOOL *)=
        (void *)GetProcAddress(security,"CheckTokenMembershipEx");
    PSID group=groups->Groups[0].Sid;
    BOOL expected,member;
    if (!check || !CheckTokenMembership(copy.token,group,&expected) ||
        !check(copy.token,group,1,&member) || member!=expected ||
        check(copy.token,group,2,&member) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(49);
    if (!GetTokenInformation(process.token,TokenRestrictedSids,groups,sizeof(storage.bytes),&size) ||
        groups->GroupCount || size!=sizeof(DWORD)) ExitProcess(31);
    TOKEN_TYPE type;
    if (!GetTokenInformation(copy.token,TokenType,&type,sizeof(type),&size) ||
        size!=sizeof(type) || type!=TokenImpersonation) ExitProcess(32);
    TOKEN_PRIMARY_GROUP *primary=(TOKEN_PRIMARY_GROUP *)storage.bytes;
    if (!GetTokenInformation(copy.token,TokenPrimaryGroup,primary,sizeof(storage.bytes),&size) ||
        primary->PrimaryGroup!=primary+1 || !IsValidSid(primary->PrimaryGroup) ||
        size!=sizeof(*primary)+GetLengthSid(primary->PrimaryGroup) || storage.after!=42) ExitProcess(49);
    if (!ImpersonateSelf(SecurityImpersonation) || !RevertToSelf() ||
        GetFileSecurityW(NULL,OWNER_SECURITY_INFORMATION,NULL,0,&size) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(50);
    WCHAR path[MAX_PATH];
    struct { PACL acl; DWORD after; PSECURITY_DESCRIPTOR descriptor; DWORD end; } named={NULL,42,NULL,43};
    if (!GetModuleFileNameW(NULL,path,MAX_PATH) ||
        GetNamedSecurityInfoW(path,SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,NULL,NULL,&named.acl,NULL,&named.descriptor) ||
        named.after!=42 || named.end!=43 || !named.descriptor || !named.acl || !named.acl->AceCount ||
        SetNamedSecurityInfoW(path,SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,NULL,NULL,named.acl,NULL)!=ERROR_NOT_SUPPORTED ||
        LocalFree(named.descriptor)) ExitProcess(52);
    if (!SetThreadToken(NULL,copy.token) ||
        !OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,FALSE,&current.token) ||
        current.sentinel!=44 || !RevertToSelf()) ExitProcess(23);
    if (!CloseHandle(current.token) || !CloseHandle(copy.token) ||
        !DuplicateToken(process.token,SecurityIdentification,&copy.token) ||
        copy.sentinel!=43 || !CloseHandle(copy.token) || !CloseHandle(process.token)) ExitProcess(24);
    if (OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&current.token) ||
        GetLastError()!=ERROR_NO_TOKEN) ExitProcess(25);
}

void start(void)
{
    tokens();
    HANDLE source=RegisterEventSourceW(NULL,L"Test provider");
    const WCHAR *text[9]={L"hello",L"world",L"1",L"2",L"3",L"4",L"5",L"6",L"7"};
    if (!source || !ReportEventW(source,EVENTLOG_INFORMATION_TYPE,3,42,NULL,2,0,text,NULL) ||
        !ReportEventW(source,EVENTLOG_WARNING_TYPE,5,43,NULL,9,0,text,NULL) ||
        ReportEventW(source,EVENTLOG_ERROR_TYPE,5,44,NULL,2,0,NULL,NULL) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !DeregisterEventSource(source) ||
        DeregisterEventSource(source) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(33);
    const GUID id={0xf5e3188,0xac92,0x49b6,{0xbf,0x89,0xf9,0xac,0xff,0x0a,0x27,0xe4}};
    EVENT_DESCRIPTOR event={.Id=7};
    struct { REGHANDLE handle; DWORD end; } provider={0,42};
    HMODULE api=LoadLibraryW(L"api-ms-win-eventing-provider-l1-1-0.dll");
    ULONG (WINAPI *reg)(LPCGUID,PENABLECALLBACK,void *,PREGHANDLE)=(void *)GetProcAddress(api,"EventRegister");
    if (!api || !reg || reg(&id,NULL,NULL,&provider.handle) || !provider.handle || provider.end!=42)
        ExitProcess(1);
    if (EventEnabled(provider.handle,&event) ||
        EventProviderEnabled(provider.handle,5,1ULL<<40) ||
        EventWrite(provider.handle,&event,0,NULL) ||
        EventWriteTransfer(provider.handle,&event,&id,NULL,0,NULL)) ExitProcess(2);
    if (EventUnregister(provider.handle^(1ULL<<32))!=ERROR_INVALID_HANDLE ||
        EventUnregister(provider.handle) ||
        EventWrite(provider.handle,&event,0,NULL)!=ERROR_INVALID_HANDLE) ExitProcess(3);
    SID_IDENTIFIER_AUTHORITY authority=SECURITY_WORLD_SID_AUTHORITY;
    struct { PSID sid; DWORD end; } user={NULL,0xdeadbeef};
    if (!AllocateAndInitializeSid(&authority,1,SECURITY_WORLD_RID,0,0,0,0,0,0,0,&user.sid) ||
        !IsValidSid(user.sid) || GetLengthSid(user.sid)!=12 || user.end!=0xdeadbeef ||
        *GetSidSubAuthorityCount(user.sid)!=1 || *GetSidSubAuthority(user.sid,0)!=SECURITY_WORLD_RID ||
        GetSidIdentifierAuthority(user.sid)->Value[5]!=1) ExitProcess(4);
    DWORD storage[32];
    ACL *acl=(ACL *)storage;
    ACCESS_ALLOWED_ACE *ace;
    if (!InitializeAcl(acl,sizeof(storage),ACL_REVISION) ||
        !AddAccessAllowedAce(acl,ACL_REVISION,GENERIC_READ,user.sid) ||
        !GetAce(acl,0,(void **)&ace) || ace->Mask!=GENERIC_READ || acl->AceCount!=1) ExitProcess(5);
    struct { SECURITY_DESCRIPTOR desc; DWORD end; } sd;
    sd.end=0xfeedface;
    ACL *out;
    BOOL present,def;
    if (!InitializeSecurityDescriptor(&sd.desc,SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&sd.desc,TRUE,acl,FALSE) ||
        !GetSecurityDescriptorDacl(&sd.desc,&present,&out,&def) || !present || def || out!=acl ||
        sd.desc.Dacl!=acl || sd.end!=0xfeedface) ExitProcess(6);
    HANDLE token;
    PRIVILEGE_SET privileges;
    GENERIC_MAPPING mapping={1,2,4,7};
    DWORD used=sizeof(privileges),granted;
    BOOL allowed;
    sd.desc.Owner=sd.desc.Group=user.sid;
    if (!ImpersonateSelf(SecurityImpersonation) ||
        !OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,FALSE,&token) || !RevertToSelf() ||
        !AccessCheck(&sd.desc,token,1,&mapping,&privileges,&used,&granted,&allowed) ||
        !allowed || granted!=1 || !AreAllAccessesGranted(granted,1) ||
        AreAllAccessesGranted(granted,3) || !AreAnyAccessesGranted(granted,3) ||
        AreAnyAccessesGranted(granted,2) || sd.end!=0xfeedface || !CloseHandle(token)) ExitProcess(51);
    if (!DeleteAce(acl,0) || acl->AceCount || FreeSid(user.sid)) ExitProcess(7);
    ExitProcess(42);
}
