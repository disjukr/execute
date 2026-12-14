/* Translate the guest token and Wine well-known accounts without querying
 * a host authority. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "lmcons.h"
#include "wine-advapi-accounts.inc"

union guest_user_info {
    TOKEN_USER user;
    BYTE storage[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE];
};

static const WCHAR *account_user(WCHAR *buffer)
{
    DWORD length=GetEnvironmentVariableW(L"USERNAME",buffer,UNLEN+1);
    if (length && length<=UNLEN) return buffer;
    length=GetEnvironmentVariableW(L"USERPROFILE",buffer,UNLEN+1);
    if (length && length<=UNLEN) {
        while (length && buffer[length-1]!='\\' && buffer[length-1]!='/') length--;
        if (buffer[length]) return buffer+length;
    }
    return L"User";
}

static const WCHAR *account_domain(WCHAR *buffer)
{
    DWORD length=GetEnvironmentVariableW(L"COMPUTERNAME",buffer,MAX_COMPUTERNAME_LENGTH+1);
    return length && length<=MAX_COMPUTERNAME_LENGTH ? buffer : L"EXECUTE";
}

static BOOL account_is_local(LPCWSTR server,LPCWSTR computer)
{
    if (!server || !*server) return TRUE;
    if (server[0]=='\\' && server[1]=='\\') server+=2;
    return !lstrcmpiW(server,L".") || !lstrcmpiW(server,L"localhost") || !lstrcmpiW(server,computer);
}

static DWORD account_length(LPCWSTR text)
{
    DWORD n=0;
    while (text[n]) n++;
    return n;
}

BOOL WINAPI execute_GetUserNameW(WCHAR *out,DWORD *count)
{
    if (!count) return advapi_error(ERROR_INVALID_PARAMETER);
    WCHAR buffer[UNLEN+1];
    LPCWSTR user=account_user(buffer);
    DWORD size=account_length(user)+1,capacity=*count;
    *count=size;
    if (!out || capacity<size) return advapi_error(ERROR_INSUFFICIENT_BUFFER);
    registry_copy(out,user,size*sizeof(WCHAR));
    return TRUE;
}

BOOL WINAPI execute_LookupAccountSidW(LPCWSTR server,PSID sid,LPWSTR name,DWORD *name_size,
                                      LPWSTR domain,DWORD *domain_size,SID_NAME_USE *use)
{
    if (!name_size || !domain_size || !use) return advapi_error(ERROR_INVALID_PARAMETER);
    if (!execute_IsValidSid(sid)) return advapi_error(ERROR_INVALID_SID);
    WCHAR computer[MAX_COMPUTERNAME_LENGTH+1],user[UNLEN+1];
    LPCWSTR host=account_domain(computer);
    if (!account_is_local(server,host)) return advapi_error(RPC_S_SERVER_UNAVAILABLE);
    union guest_user_info current;
    ULONG length;
    LPCWSTR account=NULL,authority=NULL;
    SID_NAME_USE kind=SidTypeUnknown;
    if (!guest_effective_user(&current,sizeof(current),&length) && execute_EqualSid(sid,current.user.User.Sid)) {
        account=account_user(user);
        authority=host;
        kind=SidTypeUser;
    } else {
        for (unsigned i=0;i<ARRAY_SIZE(ACCOUNT_SIDS);i++) {
            const AccountSid *entry=&ACCOUNT_SIDS[i];
            if (!execute_IsWellKnownSid(sid,entry->type)) continue;
            account=entry->account;
            authority=entry->domain;
            kind=entry->name_use;
            break;
        }
    }
    if (!account) return advapi_error(ERROR_NONE_MAPPED);
    DWORD n=account_length(account),d=account_length(authority);
    if (!name || !domain || *name_size<=n || *domain_size<=d) {
        *name_size=n+1;
        *domain_size=d+1;
        return advapi_error(ERROR_INSUFFICIENT_BUFFER);
    }
    registry_copy(name,account,(n+1)*sizeof(WCHAR));
    registry_copy(domain,authority,(d+1)*sizeof(WCHAR));
    *name_size=n;
    *domain_size=d;
    *use=kind;
    return TRUE;
}

BOOL WINAPI execute_LookupAccountNameW(LPCWSTR server,LPCWSTR name,PSID sid,DWORD *size,
                                       LPWSTR domain,DWORD *domain_size,SID_NAME_USE *use)
{
    if (!name || !size || !domain_size || !use) return advapi_error(ERROR_INVALID_PARAMETER);
    WCHAR computer[MAX_COMPUTERNAME_LENGTH+1],user[UNLEN+1];
    LPCWSTR host=account_domain(computer);
    if (!account_is_local(server,host)) return advapi_error(RPC_S_SERVER_UNAVAILABLE);
    LPCWSTR local=name;
    while (*local && *local!='\\') local++;
    DWORD prefix=*local ? (DWORD)(local-name) : 0;
    local=*local ? local+1 : name;
    LPCWSTR authority=NULL;
    SID_NAME_USE kind=SidTypeUnknown;
    union guest_user_info current;
    PSID found=NULL;
    MAX_SID well_known;
    ULONG bytes;
    if ((!prefix || (prefix==1 && *name=='.') ||
         !RtlCompareUnicodeStrings(name,prefix,host,account_length(host),TRUE)) &&
        (!lstrcmpiW(local,account_user(user)) || !lstrcmpiW(local,L"CURRENT_USER"))) {
        NTSTATUS status=guest_effective_user(&current,sizeof(current),&bytes);
        if (status) return advapi_error(RtlNtStatusToDosError(status));
        found=current.user.User.Sid;
        authority=host;
        kind=SidTypeUser;
    } else {
        for (unsigned i=0;i<ARRAY_SIZE(ACCOUNT_SIDS);i++) {
            const AccountSid *entry=&ACCOUNT_SIDS[i];
            if (prefix && RtlCompareUnicodeStrings(name,prefix,entry->domain,account_length(entry->domain),TRUE))
                continue;
            if (lstrcmpiW(local,entry->account) && (!entry->alias || lstrcmpiW(local,entry->alias))) continue;
            bytes=sizeof(well_known);
            if (!execute_CreateWellKnownSid(entry->type,NULL,&well_known,&bytes)) return FALSE;
            found=&well_known;
            authority=entry->domain;
            kind=entry->name_use;
            break;
        }
    }
    if (!found) return advapi_error(ERROR_NONE_MAPPED);
    bytes=execute_GetLengthSid(found);
    DWORD d=account_length(authority);
    if (!sid || *size<bytes || *domain_size<=d) {
        *size=bytes;
        *domain_size=d+1;
        return advapi_error(ERROR_INSUFFICIENT_BUFFER);
    }
    registry_copy(sid,found,bytes);
    if (domain) registry_copy(domain,authority,(d+1)*sizeof(WCHAR));
    *size=bytes;
    *domain_size=d;
    *use=kind;
    return TRUE;
}

#include "wine-advapi-acl.inc"

/* Return pointers into the same LocalAlloc block, so caller ownership
 * matches GetNamedSecurityInfoW even when only the owner is requested. */
DWORD WINAPI execute_GetNamedSecurityInfoW(LPCWSTR name,SE_OBJECT_TYPE type,SECURITY_INFORMATION info,
                                          PSID *owner,PSID *group,PACL *dacl,PACL *sacl,
                                          PSECURITY_DESCRIPTOR *descriptor)
{
    if (!name || (!descriptor && ((!owner && !group && !dacl && !sacl) ||
        ((info&OWNER_SECURITY_INFORMATION) && !owner) || ((info&GROUP_SECURITY_INFORMATION) && !group) ||
        ((info&DACL_SECURITY_INFORMATION) && !dacl) || ((info&SACL_SECURITY_INFORMATION) && !sacl))))
        return ERROR_INVALID_PARAMETER;
    if (type!=SE_FILE_OBJECT) return ERROR_NOT_SUPPORTED;
    /* One guest file lookup. The scoped provider exposes only an owner. */
    DWORD size=sizeof(SECURITY_DESCRIPTOR_RELATIVE)+SECURITY_MAX_SID_SIZE;
    SECURITY_DESCRIPTOR_RELATIVE *sd=LocalAlloc(0,size);
    if (!sd) return ERROR_OUTOFMEMORY;
    if (!execute_GetFileSecurityW(name,info,sd,size,&size)) {
        DWORD error=GetLastError();
        LocalFree(sd);
        return error;
    }
    if (descriptor) *descriptor=sd;
    if (owner) *owner=sd->Owner ? (BYTE *)sd+sd->Owner : NULL;
    if (group) *group=sd->Group ? (BYTE *)sd+sd->Group : NULL;
    if (dacl) *dacl=sd->Dacl ? (ACL *)((BYTE *)sd+sd->Dacl) : NULL;
    if (sacl) *sacl=sd->Sacl ? (ACL *)((BYTE *)sd+sd->Sacl) : NULL;
    return ERROR_SUCCESS;
}

static BOOL privilege_is_local(LPCWSTR server)
{
    WCHAR domain[MAX_COMPUTERNAME_LENGTH+1];
    return !server || !*server || account_is_local(server,account_domain(domain));
}

#include "wine-advapi-privileges.inc"

static BOOL guest_computer_name(COMPUTER_NAME_FORMAT type,WCHAR *name,DWORD *len)
{
    WCHAR domain[MAX_COMPUTERNAME_LENGTH+1];
    const WCHAR *value=(type==ComputerNameDnsDomain || type==ComputerNamePhysicalDnsDomain)
        ? L"" : account_domain(domain);
    DWORD size=lstrlenW(value);
    if (!name || *len<=size) {
        *len=size+1;
        SetLastError(ERROR_MORE_DATA);
        return FALSE;
    }
    registry_copy(name,value,(size+1)*sizeof(WCHAR));
    *len=size;
    return TRUE;
}
