#include <windows.h>
#include <evntprov.h>

static void tokens(void)
{
    struct { HANDLE token; DWORD sentinel; } process={NULL,42}, copy={NULL,43}, current={NULL,44};
    if (OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&current.token) ||
        GetLastError()!=ERROR_NO_TOKEN || current.token || current.sentinel!=44) ExitProcess(21);
    if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&process.token) ||
        process.sentinel!=42 || !DuplicateTokenEx(process.token,TOKEN_QUERY|TOKEN_IMPERSONATE,NULL,
        SecurityImpersonation,TokenImpersonation,&copy.token) || copy.sentinel!=43) ExitProcess(22);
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
    const GUID id={0xf5e3188,0xac92,0x49b6,{0xbf,0x89,0xf9,0xac,0xff,0x0a,0x27,0xe4}};
    EVENT_DESCRIPTOR event={.Id=7};
    struct { REGHANDLE handle; DWORD end; } provider={0,42};
    if (EventRegister(&id,NULL,NULL,&provider.handle) || !provider.handle || provider.end!=42)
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
    if (!DeleteAce(acl,0) || acl->AceCount || FreeSid(user.sid)) ExitProcess(7);
    ExitProcess(42);
}
