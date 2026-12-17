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
S(IsValidSid) { return IsValidSid(P(0)); }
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
S(OpenProcessToken) {
    HANDLE token;
    if (!a[2]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!OpenProcessToken(LongToHandle((LONG)a[0]),a[1],&token)) return FALSE;
    *(DWORD *)P(2)=HandleToLong(token);
    return TRUE;
}
