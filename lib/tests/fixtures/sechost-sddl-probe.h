#include <sddl.h>
#include <ntsecapi.h>

static void check_lookup_policy(HMODULE sechost)
{
    NTSTATUS (WINAPI *open)(LSA_OBJECT_ATTRIBUTES *,ACCESS_MASK,LSA_HANDLE *)=
        (void *)required(sechost,"LsaLookupOpenLocalPolicy");
    NTSTATUS (WINAPI *query)(LSA_HANDLE,POLICY_INFORMATION_CLASS,void **)=
        (void *)required(sechost,"LsaLookupGetDomainInfo");
    NTSTATUS (WINAPI *close)(LSA_HANDLE)=(void *)required(sechost,"LsaLookupClose");
    NTSTATUS (WINAPI *release)(void *)=(void *)required(sechost,"LsaLookupFreeMemory");
    LSA_OBJECT_ATTRIBUTES attributes={0};
    LSA_HANDLE policy=NULL,lookup_only=NULL;
    void *result=NULL;
    if (open(&attributes,POLICY_CREATE_SECRET,&policy)!=(NTSTATUS)0xc0000022 || policy ||
        open(&attributes,POLICY_LOOKUP_NAMES,&lookup_only) ||
        query(lookup_only,PolicyAccountDomainInformation,&result)!=(NTSTATUS)0xc0000022 ||
        close(lookup_only) ||
        open(&attributes,POLICY_VIEW_LOCAL_INFORMATION,&policy) || !policy || policy==lookup_only ||
        query(policy,PolicyDnsDomainInformation,&result)!=(NTSTATUS)0xc0000003 ||
        query(policy,PolicyAccountDomainInformation,&result) || !result) ExitProcess(102);
    POLICY_ACCOUNT_DOMAIN_INFO *domain=result;
    SID *sid=domain->DomainSid;
    if (!sid || sid->Revision!=SID_REVISION || sid->SubAuthorityCount!=4 ||
        sid->IdentifierAuthority.Value[5]!=5 || sid->SubAuthority[0]!=SECURITY_NT_NON_UNIQUE ||
        domain->DomainName.Length!=sizeof(L"EXECUTE")-sizeof(WCHAR) ||
        domain->DomainName.MaximumLength!=sizeof(L"EXECUTE") ||
        CompareStringOrdinal(domain->DomainName.Buffer,-1,L"EXECUTE",-1,FALSE)!=CSTR_EQUAL ||
        close(policy) || close(policy)!=(NTSTATUS)0xc0000008 ||
        sid->SubAuthority[0]!=SECURITY_NT_NON_UNIQUE || release(domain) || release(NULL))
        ExitProcess(103);
}

static void check_sechost_sddl(void)
{
    HMODULE sechost = LoadLibraryW(L"sechost.dll");
    if (!sechost) ExitProcess(90);
    check_lookup_policy(sechost);
    BOOL (WINAPI *convert)(LPCWSTR, DWORD, PSECURITY_DESCRIPTOR *, PULONG) =
        (void *)required(sechost, "ConvertStringSecurityDescriptorToSecurityDescriptorW");
    BOOL (WINAPI *convert_sid)(LPCWSTR, PSID *) =
        (void *)required(sechost, "ConvertStringSidToSidW");
    HMODULE advapi = LoadLibraryW(L"advapi32.dll");
    static const char *exports[] = {"RegCloseKey", "RegOpenKeyExW", "RegQueryValueExW", "RegSetValueExW",
        "ConvertStringSecurityDescriptorToSecurityDescriptorW", "ConvertStringSidToSidW"};
    if (!advapi) ExitProcess(97);
    for (UINT i = 0; i < ARRAYSIZE(exports); i++)
        if (required(advapi, exports[i]) != required(advapi, MAKEINTRESOURCEA(i + 1))) ExitProcess(98);
    FARPROC forward = required(advapi, "ConvertStringSecurityDescriptorToSecurityDescriptorW");
    FARPROC sid_forward = required(advapi, "ConvertStringSidToSidW");
    if (forward != (FARPROC)convert || sid_forward != (FARPROC)convert_sid) ExitProcess(99);
    convert = (void *)forward;
    convert_sid = (void *)sid_forward;
    PSECURITY_DESCRIPTOR descriptor;
    ULONG size;
    if (!convert(L"O:SYG:BAD:P(D;;GW;;;AN)(A;;GR;;;AC)", SDDL_REVISION_1, &descriptor, &size))
        ExitProcess(91);
    const SECURITY_DESCRIPTOR_RELATIVE *sd = descriptor;
    if (sd->Revision != SECURITY_DESCRIPTOR_REVISION ||
        (sd->Control & (SE_SELF_RELATIVE | SE_DACL_PRESENT | SE_DACL_PROTECTED)) !=
        (SE_SELF_RELATIVE | SE_DACL_PRESENT | SE_DACL_PROTECTED) ||
        !sd->Owner || !sd->Group || !sd->Dacl || sd->Dacl > size - sizeof(ACL))
        ExitProcess(92);
    const BYTE *data = descriptor;
    const SID *owner = (const SID *)(data + sd->Owner);
    const SID *group = (const SID *)(data + sd->Group);
    const DWORD *group_rids = (const DWORD *)(data + sd->Group + FIELD_OFFSET(SID, SubAuthority));
    if (owner->SubAuthorityCount != 1 || owner->SubAuthority[0] != SECURITY_LOCAL_SYSTEM_RID ||
        group->SubAuthorityCount != 2 || group_rids[1] != DOMAIN_ALIAS_RID_ADMINS)
        ExitProcess(93);
    const ACL *dacl = (const ACL *)(data + sd->Dacl);
    const ACCESS_DENIED_ACE *deny = (const ACCESS_DENIED_ACE *)(dacl + 1);
    const ACCESS_ALLOWED_ACE *allow = (const ACCESS_ALLOWED_ACE *)((const BYTE *)deny + deny->Header.AceSize);
    if (dacl->AceCount != 2 || sd->Dacl + dacl->AclSize != size ||
        deny->Header.AceType != ACCESS_DENIED_ACE_TYPE || deny->Mask != GENERIC_WRITE ||
        allow->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || allow->Mask != GENERIC_READ)
        ExitProcess(94);
    LocalFree(descriptor);

    PSID numeric;
    if (!convert_sid(L"S-1-16-0x1000", &numeric) || !numeric ||
        ((SID *)numeric)->SubAuthority[0] != SECURITY_MANDATORY_LOW_RID)
        ExitProcess(95);
    PDWORD (WINAPI *sub)(PSID,DWORD)=(void *)required(advapi,"GetSidSubAuthority");
    PUCHAR (WINAPI *count)(PSID)=(void *)required(advapi,"GetSidSubAuthorityCount");
    LSTATUS (WINAPI *open)(HKEY,LPCWSTR,PHKEY)=(void *)required(advapi,"RegOpenKeyW");
    HKEY alias=NULL;
    if (sub(numeric,0)!=&((SID *)numeric)->SubAuthority[0] || *count(numeric)!=1 ||
        open(HKEY_CURRENT_USER,L"",&alias) || alias!=HKEY_CURRENT_USER) ExitProcess(100);
    BOOL (WINAPI *decrypt)(LPCWSTR,DWORD)=(void *)required(advapi,"DecryptFileW");
    DWORD (WINAPI *duplicate)(LPCWSTR,LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES)=
        (void *)required(advapi,"DuplicateEncryptionInfoFile");
    if (decrypt(NULL,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        duplicate(NULL,NULL,0,0,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(101);
    LocalFree(numeric);
    if (convert(L"D:(A;;GR;;;ZZ)", SDDL_REVISION_1, &descriptor, NULL) ||
        GetLastError() != ERROR_INVALID_ACL ||
        convert(L"O:SY", SDDL_REVISION_1 + 1, &descriptor, NULL) ||
        GetLastError() != ERROR_UNKNOWN_REVISION ||
        convert_sid(L"ZZ", &numeric) || GetLastError() != ERROR_INVALID_SID)
        ExitProcess(96);
}
