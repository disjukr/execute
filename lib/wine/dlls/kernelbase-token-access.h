/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Guest tokens are immutable and never carry TOKEN_ADJUST_* rights.
 * Preserve invalid-handle errors before returning access denied. */
static BOOL deny_token_adjustment(HANDLE token)
{
    TOKEN_TYPE type;
    DWORD size;
    if (execute_GetTokenInformation(token,TokenType,&type,sizeof(type),&size))
        SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

BOOL WINAPI execute_SetTokenInformation(HANDLE token,TOKEN_INFORMATION_CLASS cls,void *info,DWORD length)
{
    return deny_token_adjustment(token);
}

BOOL WINAPI execute_AdjustTokenPrivileges(HANDLE token,BOOL disable,TOKEN_PRIVILEGES *new_state,
                                         DWORD size,TOKEN_PRIVILEGES *previous,DWORD *needed)
{
    return deny_token_adjustment(token);
}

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
    if (!execute_GetTokenInformation(token,TokenUser,&identity,sizeof(identity),&n) ||
        !execute_GetTokenInformation(token,TokenGroups,&members,sizeof(members),&n)) return FALSE;
    DWORD permit=RtlEqualSid(owner,identity.user.User.Sid) ? READ_CONTROL|WRITE_DAC : 0,deny=0;
    if (!present || !acl) permit|=mapping->GenericAll|access;
    else {
        if (!RtlValidAcl(acl)) { SetLastError(ERROR_INVALID_ACL); return FALSE; }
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
            BOOL match=RtlEqualSid(sid,identity.user.User.Sid);
            for (UINT j=0;!match && j<members.groups.GroupCount;j++) {
                SID_AND_ATTRIBUTES entry=members.groups.Groups[j];
                if ((entry.Attributes&SE_GROUP_ENABLED) && RtlEqualSid(sid,entry.Sid)) match=TRUE;
            }
            if (!match) continue;
            if (ace->Header.AceType==ACCESS_DENIED_ACE_TYPE) deny|=ace->Mask&~permit;
            else permit|=ace->Mask&~deny;
        }
    }
    permit&=~(ACCESS_SYSTEM_SECURITY|MAXIMUM_ALLOWED);
    privileges->PrivilegeCount=privileges->Control=0;
    *size=sizeof(*privileges);
    *allowed=access && !(access&~(permit|MAXIMUM_ALLOWED)) && permit;
    *granted=!*allowed ? 0 : (access&MAXIMUM_ALLOWED) ? permit : permit&access;
    if (!*allowed) SetLastError(ERROR_ACCESS_DENIED);
    return TRUE;
}
