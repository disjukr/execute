/* The guest has one local account, a workgroup and no directory service.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../wow64/netutils.c"
#include "../wow64/wkscli.c"
#include <dsrole.h>

NET_API_STATUS WINAPI NetGetJoinInformation(LPCWSTR server,LPWSTR *name,PNETSETUP_JOIN_STATUS type)
{
    static const WCHAR workgroup[]=L"Workgroup";
    if (!name || !type) return ERROR_INVALID_PARAMETER;
    *name=NULL;
    if (!NETAPI_IsLocalComputer(server)) return ERROR_BAD_NETPATH;
    DWORD status=NetApiBufferAllocate(sizeof(workgroup),(void **)name);
    if (status) return status;
    memcpy(*name,workgroup,sizeof(workgroup));
    *type=NetSetupWorkgroupName;
    return NERR_Success;
}

HRESULT WINAPI NetGetAadJoinInformation(LPCWSTR tenant,void **info)
{
    if (!info) return E_INVALIDARG;
    *info=NULL;
    return S_OK;
}

void WINAPI NetFreeAadJoinInformation(void *info)
{
    if (info) NetApiBufferFree(info);
}

DWORD WINAPI DsRoleGetPrimaryDomainInformation(LPCWSTR server,DSROLE_PRIMARY_DOMAIN_INFO_LEVEL level,BYTE **buffer)
{
    if (!buffer) return ERROR_INVALID_PARAMETER;
    *buffer=NULL;
    if (!NETAPI_IsLocalComputer(server)) return ERROR_BAD_NETPATH;
    if (level!=DsRolePrimaryDomainInfoBasic) return ERROR_INVALID_PARAMETER;
    WCHAR machine[MAX_COMPUTERNAME_LENGTH+1];
    DWORD n=ARRAY_SIZE(machine);
    if (!GetComputerNameW(machine,&n)) return GetLastError();
    DSROLE_PRIMARY_DOMAIN_INFO_BASIC *basic;
    DWORD size=sizeof(*basic)+(n+1)*sizeof(WCHAR);
    DWORD status=NetApiBufferAllocate(size,(void **)&basic);
    if (status) return status;
    memset(basic,0,size);
    basic->MachineRole=DsRole_RoleStandaloneWorkstation;
    basic->DomainNameFlat=(WCHAR *)(basic+1);
    memcpy(basic->DomainNameFlat,machine,(n+1)*sizeof(WCHAR));
    *buffer=(BYTE *)basic;
    return ERROR_SUCCESS;
}

void WINAPI DsRoleFreeMemory(void *buffer)
{
    NetApiBufferFree(buffer);
}

NET_API_STATUS WINAPI NetUserGetInfo(LPCWSTR server,LPCWSTR user,DWORD level,BYTE **buffer)
{
    if (!buffer || !user) return ERROR_INVALID_PARAMETER;
    *buffer=NULL;
    if (!NETAPI_IsLocalComputer(server)) return NERR_InvalidComputer;
    WCHAR name[UNLEN+1];
    DWORD n=ARRAY_SIZE(name);
    if (!GetUserNameW(name,&n)) return GetLastError();
    if (lstrcmpiW(name,user)) return NERR_UserNotFound;
    if (level!=0 && level!=1 && level!=10) return ERROR_INVALID_LEVEL;
    DWORD size=level==0 ? sizeof(USER_INFO_0) : level==1 ? sizeof(USER_INFO_1) : sizeof(USER_INFO_10);
    DWORD status=NetApiBufferAllocate(size+(n+1)*sizeof(WCHAR),(void **)buffer);
    if (status) return status;
    memset(*buffer,0,size+(n+1)*sizeof(WCHAR));
    WCHAR *copy=(WCHAR *)(*buffer+size), *empty=copy+n;
    memcpy(copy,name,n*sizeof(WCHAR));
    if (!level) ((USER_INFO_0 *)*buffer)->usri0_name=copy;
    else if (level==1)
        *(USER_INFO_1 *)*buffer=(USER_INFO_1){copy,NULL,0,USER_PRIV_USER,empty,empty,UF_NORMAL_ACCOUNT,empty};
    else *(USER_INFO_10 *)*buffer=(USER_INFO_10){copy,empty,empty,copy};
    return NERR_Success;
}
