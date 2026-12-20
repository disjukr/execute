/* SPDX-License-Identifier: MIT */
/* A self-relative SECURITY_DESCRIPTOR carries offsets on both architectures.
 * The four other fields in an absolute descriptor are guest pointers. */
static PSECURITY_DESCRIPTOR descriptor32(SECURITY_DESCRIPTOR *sd,SECURITY_DESCRIPTOR_RELATIVE *src)
{
    if (!src || (src->Control&SE_SELF_RELATIVE)) return src;
    *sd=(SECURITY_DESCRIPTOR){src->Revision,src->Sbz1,src->Control,ULongToPtr(src->Owner),
        ULongToPtr(src->Group),ULongToPtr(src->Sacl),ULongToPtr(src->Dacl)};
    return sd;
}
static void put_descriptor32(SECURITY_DESCRIPTOR_RELATIVE *dest,const SECURITY_DESCRIPTOR *sd)
{
    *dest=(SECURITY_DESCRIPTOR_RELATIVE){sd->Revision,sd->Sbz1,sd->Control,
        ptr32(sd->Owner),ptr32(sd->Group),ptr32(sd->Sacl),ptr32(sd->Dacl)};
}
struct attributes32 {
    SECURITY_ATTRIBUTES attributes;
    SECURITY_DESCRIPTOR descriptor;
};
static BOOL convert_attributes(struct attributes32 *sa,const ULONG *src)
{
    if (src[0]!=12) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    sa->attributes=(SECURITY_ATTRIBUTES){sizeof(sa->attributes),
        descriptor32(&sa->descriptor,ULongToPtr(src[1])),src[2]};
    return TRUE;
}
S(InitializeSecurityDescriptor) {
    SECURITY_DESCRIPTOR sd;
    if (!InitializeSecurityDescriptor(&sd,a[1])) return FALSE;
    put_descriptor32(P(0),&sd);
    return TRUE;
}
S(SetSecurityDescriptorDacl) {
    SECURITY_DESCRIPTOR sd;
    if (!SetSecurityDescriptorDacl(descriptor32(&sd,P(0)),a[1],P(2),a[3])) return FALSE;
    put_descriptor32(P(0),&sd);
    return TRUE;
}
S(GetSecurityDescriptorDacl) {
    SECURITY_DESCRIPTOR sd;
    PACL dacl;
    if (!GetSecurityDescriptorDacl(descriptor32(&sd,P(0)),P(1),&dacl,P(3))) return FALSE;
    if (*(BOOL *)P(1)) *(DWORD *)P(2)=ptr32(dacl);
    return TRUE;
}
S(InitializeAcl) { return InitializeAcl(P(0),a[1],a[2]); }
S(AddAccessAllowedAce) { return AddAccessAllowedAce(P(0),a[1],a[2],P(3)); }
S(AddAccessAllowedAceEx) { return AddAccessAllowedAceEx(P(0),a[1],a[2],a[3],P(4)); }
S(DeleteAce) { return DeleteAce(P(0),a[1]); }
S(GetAce) {
    void *ace;
    if (!GetAce(P(0),a[1],&ace)) return FALSE;
    *(DWORD *)P(2)=ptr32(ace);
    return TRUE;
}
/* The parsed SID and self-relative descriptor have no native pointers.
 * Only the caller's output slot needs to be narrowed. */
static BOOL sid_string32(UINT *a,const char *name)
{
    BOOL (WINAPI *convert)(const void *,void **)=(void *)native_export(L"sechost.dll",name);
    if (!convert) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    if (!a[1]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    void *result;
    if (!convert(P(0),&result)) return FALSE;
    *(DWORD *)P(1)=ptr32(result);
    return TRUE;
}
S(ConvertSidToStringSidW) { return sid_string32(a,"ConvertSidToStringSidW"); }
S(ConvertStringSidToSidW) { return sid_string32(a,"ConvertStringSidToSidW"); }
S(ConvertStringSecurityDescriptorToSecurityDescriptorW) {
    BOOL (WINAPI *convert)(LPCWSTR,DWORD,void **,DWORD *)=
        (void *)native_export(L"sechost.dll","ConvertStringSecurityDescriptorToSecurityDescriptorW");
    if (!convert) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    if (!a[2]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    void *result;
    if (!convert(P(0),a[1],&result,P(3))) return FALSE;
    *(DWORD *)P(2)=ptr32(result);
    return TRUE;
}
S(IsValidSid) { return IsValidSid(P(0)); }
/* SIDs and BOOL outputs have the same layout in both guest ABIs. */
S(CheckTokenMembership) { return CheckTokenMembership(H(0),P(1),P(2)); }
S(CheckTokenMembershipEx)
{
    BOOL (WINAPI *check)(HANDLE,PSID,DWORD,BOOL *)=(void *)native_export(L"kernelbase.dll","CheckTokenMembershipEx");
    if (!check) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    return check(H(0),P(1),a[2],P(3));
}
S(CopySid) { return CopySid(a[0],P(1),P(2)); }
S(GetLengthSid) { return GetLengthSid(P(0)); }
S(GetSidIdentifierAuthority) { return ptr32(GetSidIdentifierAuthority(P(0))); }
/* SID has no pointers. As in RtlSubAuthoritySid, return the guest field
 * itself without requiring a native service controller for WoW64. */
S(GetSidSubAuthority) { return ptr32(&((SID *)P(0))->SubAuthority[a[1]]); }
S(GetSidSubAuthorityCount) { return ptr32(&((SID *)P(0))->SubAuthorityCount); }
S(CreateWellKnownSid) { return CreateWellKnownSid(a[0],P(1),P(2),P(3)); }
S(AllocateAndInitializeSid) {
    PSID sid;
    if (!AllocateAndInitializeSid(P(0),a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8],a[9],&sid))
        return FALSE;
    *(DWORD *)P(10)=ptr32(sid);
    return TRUE;
}
S(FreeSid) { return ptr32(FreeSid(P(0))); }
/* The native token query writes SIDs into its output buffer. Rebuild
 * pointer-bearing headers and rebase the contents into the PE32 buffer.
 * SIDs and privilege records themselves have a width-independent layout. */
static BOOL put_token_sids32(TOKEN_INFORMATION_CLASS kind,void *native,DWORD *out,DWORD size,DWORD *used)
{
    BOOL groups=kind==TokenGroups || kind==TokenRestrictedSids;
    BOOL owner=kind==TokenOwner || kind==TokenPrimaryGroup;
    DWORD count=groups ? ((TOKEN_GROUPS *)native)->GroupCount : 1;
    SID_AND_ATTRIBUTES *list=groups ? ((TOKEN_GROUPS *)native)->Groups : native;
    DWORD stride=owner ? 1 : 2;
    DWORD needed=((groups ? 1 : 0) + count*stride)*sizeof(DWORD);
    for (DWORD i=0; i<count; ++i) needed+=GetLengthSid(list[i].Sid);
    if (used) *used=needed;
    if (size<needed) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    if (!out) { SetLastError(ERROR_NOACCESS); return FALSE; }
    if (groups) *out++=count;
    BYTE *sid=(BYTE *)(out+stride*count);
    for (DWORD i=0; i<count; ++i) {
        DWORD length=GetLengthSid(list[i].Sid);
        *out++=ptr32(sid);
        if (!owner) *out++=list[i].Attributes;
        if (!CopySid(length,sid,list[i].Sid)) return FALSE;
        sid+=length;
    }
    return TRUE;
}

S(GetTokenInformation) {
    TOKEN_INFORMATION_CLASS kind=a[1];
    if (kind==TokenBnoIsolation) {
        TOKEN_BNO_ISOLATION_INFORMATION info;
        DWORD size;
        if (!GetTokenInformation(H(0),kind,&info,sizeof(info),&size)) return FALSE;
        /* The isolated process server never provides a BNO prefix. */
        if (info.IsolationPrefix) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
        if (a[4]) *(DWORD *)P(4)=8;
        if (a[3]<8) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        if (!a[2]) { SetLastError(ERROR_NOACCESS); return FALSE; }
        ((DWORD *)P(2))[0]=0;
        ((DWORD *)P(2))[1]=info.IsolationEnabled;
        return TRUE;
    }
    if (kind!=TokenGroups && kind!=TokenRestrictedSids && kind!=TokenOwner &&
        kind!=TokenUser && kind!=TokenIntegrityLevel && kind!=TokenPrimaryGroup)
        return GetTokenInformation(H(0),kind,P(2),a[3],P(4));

    ULONG_PTR local[32];
    void *data=local;
    DWORD length=0;
    if (!GetTokenInformation(H(0),kind,data,sizeof(local),&length)) {
        if (GetLastError()!=ERROR_INSUFFICIENT_BUFFER) return FALSE;
        data=HeapAlloc(GetProcessHeap(),0,length);
        if (!data) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
        if (!GetTokenInformation(H(0),kind,data,length,&length)) {
            DWORD error=GetLastError();
            HeapFree(GetProcessHeap(),0,data);
            SetLastError(error);
            return FALSE;
        }
    }
    BOOL ok=put_token_sids32(kind,data,P(2),a[3],P(4));
    if (data!=local) {
        DWORD error=GetLastError();
        HeapFree(GetProcessHeap(),0,data);
        SetLastError(error);
    }
    return ok;
}

S(OpenThreadToken) {
    HANDLE token;
    if (!a[3]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!OpenThreadToken(LongToHandle((LONG)a[0]),a[1],a[2],&token)) return FALSE;
    *(DWORD *)P(3)=HandleToLong(token);
    return TRUE;
}
S(SetThreadToken) {
    HANDLE thread=a[0] ? LongToHandle(*(LONG *)P(0)) : NULL;
    return SetThreadToken(a[0] ? &thread : NULL,H(1));
}
S(RevertToSelf) { return RevertToSelf(); }
S(ImpersonateSelf) { return ImpersonateSelf(a[0]); }
S(AreAllAccessesGranted) { return AreAllAccessesGranted(a[0],a[1]); }
S(AreAnyAccessesGranted) { return AreAnyAccessesGranted(a[0],a[1]); }
S(GetFileSecurityW) { return GetFileSecurityW(P(0),a[1],P(2),a[3],P(4)); }
S(GetNamedSecurityInfoW) {
    PSID owner=NULL,group=NULL;
    PACL dacl=NULL,sacl=NULL;
    PSECURITY_DESCRIPTOR sd=NULL;
    DWORD error=GetNamedSecurityInfoW(P(0),a[1],a[2],a[3]?&owner:NULL,a[4]?&group:NULL,
        a[5]?&dacl:NULL,a[6]?&sacl:NULL,a[7]?&sd:NULL);
    if (error) return error;
    if (a[3]) *(DWORD *)P(3)=ptr32(owner);
    if (a[4]) *(DWORD *)P(4)=ptr32(group);
    if (a[5]) *(DWORD *)P(5)=ptr32(dacl);
    if (a[6]) *(DWORD *)P(6)=ptr32(sacl);
    if (a[7]) *(DWORD *)P(7)=ptr32(sd);
    return ERROR_SUCCESS;
}
S(SetNamedSecurityInfoW) {
    return SetNamedSecurityInfoW(P(0),a[1],a[2],P(3),P(4),P(5),P(6));
}
S(AccessCheck) {
    SECURITY_DESCRIPTOR absolute;
    return AccessCheck(descriptor32(&absolute,P(0)),H(1),a[2],P(3),P(4),P(5),P(6),P(7));
}
S(DuplicateToken) {
    HANDLE token;
    if (!a[2]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!DuplicateToken(H(0),a[1],&token)) return FALSE;
    *(DWORD *)P(2)=HandleToLong(token);
    return TRUE;
}
S(DuplicateTokenEx) {
    HANDLE token;
    struct attributes32 sa;
    if (!a[5]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (a[2] && !convert_attributes(&sa,P(2))) return FALSE;
    if (!DuplicateTokenEx(H(0),a[1],a[2] ? &sa.attributes : NULL,a[3],a[4],&token)) return FALSE;
    *(DWORD *)P(5)=HandleToLong(token);
    return TRUE;
}
/* LUID, PRIVILEGE_SET and TOKEN_PRIVILEGES contain no pointers. */
S(LookupPrivilegeValueW) { return LookupPrivilegeValueW(P(0),P(1),P(2)); }
S(LookupPrivilegeValueA) { return LookupPrivilegeValueA(P(0),P(1),P(2)); }
S(LookupPrivilegeNameW) { return LookupPrivilegeNameW(P(0),P(1),P(2),P(3)); }
S(LookupPrivilegeNameA) { return LookupPrivilegeNameA(P(0),P(1),P(2),P(3)); }
S(AdjustTokenPrivileges) { return AdjustTokenPrivileges(LongToHandle(a[0]),a[1],P(2),a[3],P(4),P(5)); }
S(PrivilegeCheck) { return PrivilegeCheck(LongToHandle(a[0]),P(1),P(2)); }
S(OpenProcessToken) {
    HANDLE token;
    if (!a[2]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!OpenProcessToken(LongToHandle((LONG)a[0]),a[1],&token)) return FALSE;
    *(DWORD *)P(2)=HandleToLong(token);
    return TRUE;
}
