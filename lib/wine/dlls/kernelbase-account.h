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

BOOL WINAPI execute_MakeSelfRelativeSD(PSECURITY_DESCRIPTOR input,PSECURITY_DESCRIPTOR output,DWORD *size)
{
    return set_ntstatus(guest_RtlMakeSelfRelativeSD(input,output,size));
}

struct security_display_request {
    DWORD access,attrs,length,result;
    void *data;
    LPCWSTR name;
};

/* Private desktops retain the self-relative descriptor supplied by the
 * creator. The interactive station and desktop use the default guest ACL. */
static DWORD display_security_info(HANDLE handle,SECURITY_INFORMATION info,SECURITY_DESCRIPTOR_RELATIVE *sd)
{
    unsigned result[4];
    if (!GuiRequest((HWND)handle,GUI_USER_OBJECT,READ_CONTROL,result)) return ERROR_INVALID_HANDLE;
    if (result[0]) return result[0];
    if (info&SACL_SECURITY_INFORMATION) return ERROR_ACCESS_DENIED;
    if (info&~(OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|
               LABEL_SECURITY_INFORMATION)) return ERROR_NOT_SUPPORTED;
    if (result[3]) {
        struct security_display_request request={.length=DISPLAY_SECURITY_LIMIT,.data=sd};
        DWORD error=GuiRequest((HWND)handle,GUI_DISPLAY_OBJECT,DISPLAY_QUERY_SECURITY,(unsigned *)&request);
        if (error) return error;
        if (request.result) {
            if (request.result<sizeof(*sd) || !(sd->Control&SE_SELF_RELATIVE) ||
                !RtlValidSecurityDescriptor(sd)) return ERROR_INVALID_SECURITY_DESCR;
            if (!(info&OWNER_SECURITY_INFORMATION)) sd->Owner=0;
            if (!(info&GROUP_SECURITY_INFORMATION)) sd->Group=0;
            if (!(info&DACL_SECURITY_INFORMATION)) { sd->Dacl=0; sd->Control&=~SE_DACL_PRESENT; }
            if (!(info&LABEL_SECURITY_INFORMATION)) { sd->Sacl=0; sd->Control&=~SE_SACL_PRESENT; }
            return ERROR_SUCCESS;
        }
    }
    union guest_user_info owner;
    ULONG size;
    NTSTATUS status=guest_effective_user(&owner,sizeof(owner),&size);
    if (status) return RtlNtStatusToDosError(status);
    PSID user=owner.user.User.Sid;
    const DWORD length=RtlLengthSid(user);
    BYTE *base=(BYTE *)sd;
    DWORD pos=sizeof(*sd);
    *sd=(SECURITY_DESCRIPTOR_RELATIVE){SECURITY_DESCRIPTOR_REVISION,0,SE_SELF_RELATIVE};
    if (info&OWNER_SECURITY_INFORMATION) {
        sd->Owner=pos;
        memcpy(base+pos,user,length);
        pos+=length;
    }
    if (info&GROUP_SECURITY_INFORMATION) {
        struct {SID sid; DWORD users;} group={
            {SID_REVISION,2,SECURITY_NT_AUTHORITY,{SECURITY_BUILTIN_DOMAIN_RID}},DOMAIN_ALIAS_RID_USERS
        };
        sd->Group=pos;
        memcpy(base+pos,&group,sizeof(group));
        pos+=sizeof(group);
    }
    if (info&DACL_SECURITY_INFORMATION) {
        /* The session's logon SID, not just its account SID, participates in
         * both display DACLs. Copies of the station DACL also carry an
         * inherit-only ACE for desktops created on that station. */
        union { TOKEN_GROUPS groups; BYTE data[sizeof(TOKEN_GROUPS)+SECURITY_MAX_SID_SIZE]; } logon;
        status=NtQueryInformationToken((HANDLE)(LONG_PTR)-4,TokenLogonSid,&logon,sizeof(logon),&size);
        if (status) return RtlNtStatusToDosError(status);
        if (logon.groups.GroupCount!=1) return ERROR_INVALID_SID;
        PSID session=logon.groups.Groups[0].Sid;
        const DWORD header=offsetof(ACCESS_ALLOWED_ACE,SidStart);
        DWORD bytes=sizeof(ACL)+header+RtlLengthSid(session);
        if (result[1]) bytes+=header+RtlLengthSid(session)+header+length;
        ACL *acl=(ACL *)(base+pos);
        if (!execute_InitializeAcl(acl,bytes,ACL_REVISION)) return GetLastError();
        if (result[1]) {
            if (!execute_AddAccessAllowedAceEx(acl,ACL_REVISION,OBJECT_INHERIT_ACE|CONTAINER_INHERIT_ACE|
                    INHERIT_ONLY_ACE,GENERIC_ALL|GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE,session) ||
                !execute_AddAccessAllowedAceEx(acl,ACL_REVISION,NO_PROPAGATE_INHERIT_ACE,
                    STANDARD_RIGHTS_REQUIRED|WINSTA_ALL_ACCESS,session) ||
                !execute_AddAccessAllowedAce(acl,ACL_REVISION,WINSTA_ACCESSCLIPBOARD|WINSTA_ACCESSGLOBALATOMS,user))
                return GetLastError();
        } else if (!execute_AddAccessAllowedAce(acl,ACL_REVISION,STANDARD_RIGHTS_REQUIRED|0x1ff,session))
            return GetLastError();
        sd->Control|=SE_DACL_PRESENT;
        sd->Dacl=pos;
    }
    return ERROR_SUCCESS;
}

/* Return pointers into the same LocalAlloc block, so caller ownership
 * matches GetNamedSecurityInfoW even when only the owner is requested. */
static DWORD guest_security_info(LPCWSTR name,HANDLE handle,SE_OBJECT_TYPE type,SECURITY_INFORMATION info,
                                 PSID *owner,PSID *group,PACL *dacl,PACL *sacl,PSECURITY_DESCRIPTOR *descriptor)
{
    if (!descriptor && ((!owner && !group && !dacl && !sacl) ||
        ((info&OWNER_SECURITY_INFORMATION) && !owner) || ((info&GROUP_SECURITY_INFORMATION) && !group) ||
        ((info&DACL_SECURITY_INFORMATION) && !dacl) || ((info&SACL_SECURITY_INFORMATION) && !sacl)))
        return ERROR_INVALID_PARAMETER;
    if (type!=SE_FILE_OBJECT && (name || (type!=SE_KERNEL_OBJECT && type!=SE_WINDOW_OBJECT)))
        return ERROR_NOT_SUPPORTED;
    DWORD size=type==SE_FILE_OBJECT ? GUEST_FILE_SD_SIZE : sizeof(SECURITY_DESCRIPTOR_RELATIVE)+SECURITY_MAX_SID_SIZE;
    if (type==SE_WINDOW_OBJECT) size=DISPLAY_SECURITY_LIMIT;
    SECURITY_DESCRIPTOR_RELATIVE *sd=LocalAlloc(0,size);
    if (!sd) return ERROR_OUTOFMEMORY;
    DWORD error=ERROR_SUCCESS;
    if (name) {
        if (!execute_GetFileSecurityW(name,info,sd,size,&size)) error=GetLastError();
    } else if (type==SE_WINDOW_OBJECT) error=display_security_info(handle,info,sd);
    else if (type==SE_KERNEL_OBJECT && info==LABEL_SECURITY_INFORMATION) {
        unsigned label[2];
        NTSTATUS status=GuiRequest((HWND)handle,GUI_TOKEN_LABEL,0,label);
        if (status) error=RtlNtStatusToDosError(status);
        else {
            *sd=(SECURITY_DESCRIPTOR_RELATIVE){SECURITY_DESCRIPTOR_REVISION,0,SE_SELF_RELATIVE|SE_SACL_PRESENT};
            sd->Sacl=sizeof(*sd);
            ACL *acl=(ACL *)(sd+1);
            SID sid={SID_REVISION,1,SECURITY_MANDATORY_LABEL_AUTHORITY,{label[0]}};
            if (!execute_InitializeAcl(acl,size-sizeof(*sd),ACL_REVISION) ||
                !execute_AddMandatoryAce(acl,ACL_REVISION,0,label[1],&sid)) error=GetLastError();
        }
    }
    else error=RtlNtStatusToDosError(execute_NtQuerySecurityObject(handle,info,sd,size,&size));
    if (error) {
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

DWORD WINAPI execute_GetNamedSecurityInfoW(LPCWSTR name,SE_OBJECT_TYPE type,SECURITY_INFORMATION info,
                                          PSID *owner,PSID *group,PACL *dacl,PACL *sacl,
                                          PSECURITY_DESCRIPTOR *descriptor)
{
    if (!name) return ERROR_INVALID_PARAMETER;
    return guest_security_info(name,NULL,type,info,owner,group,dacl,sacl,descriptor);
}

DWORD WINAPI execute_GetSecurityInfo(HANDLE handle,SE_OBJECT_TYPE type,SECURITY_INFORMATION info,
                                    PSID *owner,PSID *group,PACL *dacl,PACL *sacl,
                                    PSECURITY_DESCRIPTOR *descriptor)
{
    if (!handle) return ERROR_INVALID_HANDLE;
    return guest_security_info(NULL,handle,type,info,owner,group,dacl,sacl,descriptor);
}

static DWORD mandatory_label(PACL acl,unsigned label[2])
{
    if (!acl || !RtlValidAcl(acl) || acl->AceCount!=1) return ERROR_INVALID_ACL;
    SYSTEM_MANDATORY_LABEL_ACE *ace=(SYSTEM_MANDATORY_LABEL_ACE *)(acl+1);
    SID *sid=(SID *)&ace->SidStart;
    if (ace->Header.AceType!=SYSTEM_MANDATORY_LABEL_ACE_TYPE ||
        ace->Header.AceSize!=offsetof(SYSTEM_MANDATORY_LABEL_ACE,SidStart)+sizeof(*sid) ||
        (ace->Mask&~SYSTEM_MANDATORY_LABEL_VALID_MASK) || !RtlValidSid(sid) ||
        sid->SubAuthorityCount!=1)
        return ERROR_INVALID_ACL;
    SID expected={SID_REVISION,1,SECURITY_MANDATORY_LABEL_AUTHORITY,{sid->SubAuthority[0]}};
    if (!RtlEqualSid(sid,&expected)) return ERROR_INVALID_SID;
    label[0]=sid->SubAuthority[0];
    label[1]=ace->Mask;
    return ERROR_SUCCESS;
}

DWORD WINAPI execute_SetSecurityInfo(HANDLE handle,SE_OBJECT_TYPE type,SECURITY_INFORMATION info,
                                    PSID owner,PSID group,PACL dacl,PACL sacl)
{
    unsigned label[2];
    if (!handle) return ERROR_INVALID_HANDLE;
    if (info&SACL_SECURITY_INFORMATION) return ERROR_ACCESS_DENIED;
    if (type==SE_FILE_OBJECT) {
        SECURITY_DESCRIPTOR sd={SECURITY_DESCRIPTOR_REVISION,0,0};
        if (info&OWNER_SECURITY_INFORMATION) sd.Owner=owner;
        if (info&GROUP_SECURITY_INFORMATION) sd.Group=group;
        if (info&DACL_SECURITY_INFORMATION) {
            if (dacl && !RtlValidAcl(dacl)) return ERROR_INVALID_ACL;
            sd.Control|=SE_DACL_PRESENT;
            sd.Dacl=dacl;
        }
        return RtlNtStatusToDosError(guest_set_object_security(handle,info,&sd));
    }
    if (info&LABEL_SECURITY_INFORMATION) {
        DWORD error=mandatory_label(sacl,label);
        if (error) return error;
        if (type==SE_KERNEL_OBJECT && info==LABEL_SECURITY_INFORMATION)
            return RtlNtStatusToDosError(GuiRequest((HWND)handle,GUI_TOKEN_LABEL,1,label));
    }
    if (type!=SE_WINDOW_OBJECT || !info || (info&~(LABEL_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION)))
        return ERROR_NOT_SUPPORTED;
    if ((info&DACL_SECURITY_INFORMATION) && dacl && !RtlValidAcl(dacl)) return ERROR_INVALID_ACL;
    SECURITY_DESCRIPTOR_RELATIVE *old=LocalAlloc(0,DISPLAY_SECURITY_LIMIT);
    if (!old) return ERROR_OUTOFMEMORY;
    DWORD error=display_security_info(handle,OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|
        DACL_SECURITY_INFORMATION|LABEL_SECURITY_INFORMATION,old);
    if (!error) {
        BYTE *base=(BYTE *)old;
        SECURITY_DESCRIPTOR sd={SECURITY_DESCRIPTOR_REVISION,0,old->Control&~SE_SELF_RELATIVE,
            old->Owner ? base+old->Owner : NULL,old->Group ? base+old->Group : NULL,
            old->Sacl ? (ACL *)(base+old->Sacl) : NULL,old->Dacl ? (ACL *)(base+old->Dacl) : NULL};
        if (info&DACL_SECURITY_INFORMATION) { sd.Dacl=dacl; sd.Control|=SE_DACL_PRESENT; }
        if (info&LABEL_SECURITY_INFORMATION) { sd.Sacl=sacl; sd.Control|=SE_SACL_PRESENT; }
        struct security_display_request request={.attrs=info,.length=DISPLAY_SECURITY_LIMIT};
        request.data=LocalAlloc(0,request.length);
        if (!request.data) error=ERROR_OUTOFMEMORY;
        else {
            if (!execute_MakeSelfRelativeSD(&sd,request.data,&request.length)) error=GetLastError();
            else error=GuiRequest((HWND)handle,GUI_DISPLAY_OBJECT,DISPLAY_SET_SECURITY,(unsigned *)&request);
            LocalFree(request.data);
        }
    }
    LocalFree(old);
    return error;
}

/* Use the same Wine file open and handle-based checks as SetFileSecurityW.
 * A provider without writable ACLs must report that to the application. */
#include "wine-set-named-security.inc"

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
