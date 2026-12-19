/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Check ordinary allow/deny ACEs in their stored order. No host identity
 * or privilege elevation is available to the guest. */
BOOL WINAPI execute_AccessCheck(PSECURITY_DESCRIPTOR sd,HANDLE token,DWORD access,GENERIC_MAPPING *mapping,
                                 PRIVILEGE_SET *privileges,DWORD *size,DWORD *granted,BOOL *allowed)
{
    if (!sd || !mapping || !privileges || !size || !granted || !allowed) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (access&(GENERIC_ALL|GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE)) {
        SetLastError(ERROR_GENERIC_NOT_MAPPED);
        return FALSE;
    }
    TOKEN_TYPE type;
    DWORD n;
    if (!execute_GetTokenInformation(token,TokenType,&type,sizeof(type),&n)) return FALSE;
    if (type!=TokenImpersonation) { SetLastError(ERROR_NO_IMPERSONATION_TOKEN); return FALSE; }
    if (*size<sizeof(*privileges)) {
        *size=sizeof(*privileges);
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    BOOLEAN present,defaulted;
    PSID owner,group;
    PACL acl=NULL;
    if (RtlGetOwnerSecurityDescriptor(sd,&owner,&defaulted) || !owner ||
        RtlGetGroupSecurityDescriptor(sd,&group,&defaulted) || !group ||
        RtlGetDaclSecurityDescriptor(sd,&present,&acl,&defaulted)) {
        SetLastError(ERROR_INVALID_SECURITY_DESCR);
        return FALSE;
    }
    union { TOKEN_USER user; BYTE data[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]; } identity;
    union { TOKEN_GROUPS groups; BYTE data[512]; } members;
    union { TOKEN_GROUPS groups; BYTE data[2048]; } restricted;
    if (!execute_GetTokenInformation(token,TokenUser,&identity,sizeof(identity),&n) ||
        !execute_GetTokenInformation(token,TokenGroups,&members,sizeof(members),&n) ||
        !execute_GetTokenInformation(token,TokenRestrictedSids,&restricted,sizeof(restricted),&n)) return FALSE;
    DWORD permit=mapping->GenericAll|access;
    if (present && acl && !RtlValidAcl(acl)) { SetLastError(ERROR_INVALID_ACL); return FALSE; }
    /* A restricting SID must independently authorize each granted right.
     * A deny-only SID remains eligible for deny ACEs on the first pass. */
    for (unsigned pass=0;present && acl && pass<(restricted.groups.GroupCount ? 2u : 1u);pass++) {
        TOKEN_GROUPS *groups=pass ? &restricted.groups : &members.groups;
        DWORD allow=(!pass && !(identity.user.User.Attributes&SE_GROUP_USE_FOR_DENY_ONLY) &&
                     RtlEqualSid(owner,identity.user.User.Sid)) ? READ_CONTROL|WRITE_DAC : 0,deny=0;
        BYTE *next=(BYTE *)(acl+1);
        for (UINT i=0;i<acl->AceCount;++i) {
            ACCESS_ALLOWED_ACE *ace=(ACCESS_ALLOWED_ACE *)next;
            next+=ace->Header.AceSize;
            if (ace->Header.AceFlags&INHERIT_ONLY_ACE) continue;
            if (ace->Header.AceType!=ACCESS_ALLOWED_ACE_TYPE && ace->Header.AceType!=ACCESS_DENIED_ACE_TYPE) {
                SetLastError(ERROR_NOT_SUPPORTED);
                return FALSE;
            }
            PSID sid=&ace->SidStart;
            if (ace->Header.AceSize<16 || RtlLengthSid(sid)>ace->Header.AceSize-8 || !RtlValidSid(sid)) {
                SetLastError(ERROR_INVALID_ACL);
                return FALSE;
            }
            BOOL denying=ace->Header.AceType==ACCESS_DENIED_ACE_TYPE;
            BOOL match=!pass && (denying || !(identity.user.User.Attributes&SE_GROUP_USE_FOR_DENY_ONLY)) &&
                       RtlEqualSid(sid,identity.user.User.Sid);
            for (UINT j=0;!match && j<groups->GroupCount;j++) {
                SID_AND_ATTRIBUTES entry=groups->Groups[j];
                if ((entry.Attributes&(SE_GROUP_ENABLED|(denying ? SE_GROUP_USE_FOR_DENY_ONLY : 0))) &&
                    RtlEqualSid(sid,entry.Sid)) match=TRUE;
            }
            if (!match) continue;
            DWORD mask=ace->Mask;
            execute_MapGenericMask(&mask,mapping);
            if (denying) deny|=mask&~allow;
            else allow|=mask&~deny;
        }
        permit=pass ? permit&allow : allow;
    }
    permit&=~(ACCESS_SYSTEM_SECURITY|MAXIMUM_ALLOWED);
    privileges->PrivilegeCount=privileges->Control=0;
    *size=sizeof(*privileges);
    *allowed=access && !(access&~(permit|MAXIMUM_ALLOWED)) && permit;
    *granted=!*allowed ? 0 : (access&MAXIMUM_ALLOWED) ? permit : permit&access;
    if (!*allowed) SetLastError(ERROR_ACCESS_DENIED);
    return TRUE;
}
