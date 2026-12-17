/* Process-local ADVAPI handles. Never dereference a value supplied by a
 * caller as a pointer, including after a close or across handle types.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "winsafer.h"
#include "advapi-handle.h"

enum advapi_kind { ADVAPI_LEVEL, ADVAPI_SOURCE };
struct advapi_object {
    struct advapi_object *next;
    HANDLE id;
    enum advapi_kind kind;
    DWORD value,scope;
    WCHAR name[];
};

static RTL_SRWLOCK advapi_lock;
static struct advapi_object *advapi_objects;
static DWORD advapi_serial;

static BOOL advapi_error(DWORD error)
{
    SetLastError(error);
    return FALSE;
}

static HANDLE advapi_open(enum advapi_kind kind,DWORD value,DWORD scope,LPCWSTR name)
{
    SIZE_T size=name ? (value+1)*sizeof(WCHAR) : 0;
    struct advapi_object *object=HeapAlloc(GetProcessHeap(),0,sizeof(*object)+size);
    if (!object) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    object->kind=kind;
    object->value=value;
    object->scope=scope;
    if (size) registry_copy(object->name,name,size);
    RtlAcquireSRWLockExclusive(&advapi_lock);
    if (advapi_serial==MAXDWORD) {
        RtlReleaseSRWLockExclusive(&advapi_lock);
        HeapFree(GetProcessHeap(),0,object);
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return NULL;
    }
    HANDLE id=object->id=advapi_handle(++advapi_serial);
    object->next=advapi_objects;
    advapi_objects=object;
    RtlReleaseSRWLockExclusive(&advapi_lock);
    return id;
}

/* Caller holds advapi_lock while inspecting the result. */
static struct advapi_object **advapi_find(HANDLE id,enum advapi_kind kind)
{
    struct advapi_object **entry=&advapi_objects;
    while (*entry && ((*entry)->id!=id || (*entry)->kind!=kind)) entry=&(*entry)->next;
    return entry;
}

static BOOL advapi_close(HANDLE id,enum advapi_kind kind)
{
    RtlAcquireSRWLockExclusive(&advapi_lock);
    struct advapi_object **entry=advapi_find(id,kind);
    struct advapi_object *object=*entry;
    if (object) *entry=object->next;
    RtlReleaseSRWLockExclusive(&advapi_lock);
    if (!object) return advapi_error(ERROR_INVALID_HANDLE);
    HeapFree(GetProcessHeap(),0,object);
    return TRUE;
}

BOOL WINAPI execute_SaferCreateLevel(DWORD scope,DWORD level,DWORD flags,SAFER_LEVEL_HANDLE *out,void *reserved)
{
    if (!out || reserved || (scope!=SAFER_SCOPEID_MACHINE && scope!=SAFER_SCOPEID_USER) ||
        (flags & ~SAFER_LEVEL_OPEN)) return advapi_error(ERROR_INVALID_PARAMETER);
    switch (level) {
    case SAFER_LEVELID_DISALLOWED:
    case SAFER_LEVELID_UNTRUSTED:
    case SAFER_LEVELID_CONSTRAINED:
    case SAFER_LEVELID_NORMALUSER:
    case SAFER_LEVELID_FULLYTRUSTED:
        *out=(SAFER_LEVEL_HANDLE)advapi_open(ADVAPI_LEVEL,level,scope,NULL);
        return *out!=NULL;
    default:
        return advapi_error(ERROR_INVALID_PARAMETER);
    }
}

/* The registry belongs to the guest. A configured default applies to
 * every input if there are no rule trees. Never turn an unreadable key
 * or an unsupported path, hash, zone or certificate rule into a grant. */
static LSTATUS safer_default_level(HKEY hive,DWORD *level)
{
    static const WCHAR key[]=L"Software\\Policies\\Microsoft\\Windows\\Safer\\CodeIdentifiers";
    HKEY policy;
    LSTATUS status=RegOpenKeyExW(hive,key,0,KEY_QUERY_VALUE|KEY_ENUMERATE_SUB_KEYS,&policy);
    if (status==ERROR_FILE_NOT_FOUND || status==ERROR_PATH_NOT_FOUND) return ERROR_SUCCESS;
    if (status) return status;
    DWORD children=0,type,value,bytes=sizeof(value);
    status=execute_RegQueryInfoKeyW(policy,NULL,NULL,NULL,&children,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
    if (!status && children) status=ERROR_NOT_SUPPORTED;
    if (!status) {
        status=RegQueryValueExW(policy,L"DefaultLevel",NULL,&type,(BYTE *)&value,&bytes);
        if (status==ERROR_FILE_NOT_FOUND) status=ERROR_SUCCESS;
        else if (!status) {
            if (type!=REG_DWORD || bytes!=sizeof(value)) status=ERROR_INVALID_DATA;
            else if (value!=SAFER_LEVELID_DISALLOWED && value!=SAFER_LEVELID_UNTRUSTED &&
                     value!=SAFER_LEVELID_CONSTRAINED && value!=SAFER_LEVELID_NORMALUSER &&
                     value!=SAFER_LEVELID_FULLYTRUSTED) status=ERROR_NOT_SUPPORTED;
            else *level=value;
        }
    }
    RegCloseKey(policy);
    return status;
}

BOOL WINAPI execute_SaferIdentifyLevel(DWORD count,SAFER_CODE_PROPERTIES *properties,
                                       SAFER_LEVEL_HANDLE *out,void *reserved)
{
    /* Windows accepts a non-null reserved argument from PowerShell.
     * Default levels do not discriminate by caller. */
    if (!out || !count || !properties) return advapi_error(ERROR_INVALID_PARAMETER);
    *out=NULL;
    /* Wine's public headers do not yet name the SAFER_CRITERIA flags. */
    enum { path=1, no_signed_hash=2, hash=4, authenticode=8, zone=16, nt_path=0x1000 };
    for (DWORD i=0;i<count;i++) {
        DWORD size=properties->cbSize;
        if (size!=offsetof(SAFER_CODE_PROPERTIES,PackageMoniker) && size!=sizeof(*properties))
            return advapi_error(ERROR_INVALID_PARAMETER);
        if (properties->dwCheckFlags&~(path|no_signed_hash|hash|authenticode|zone|nt_path)) return advapi_error(ERROR_NOT_SUPPORTED);
        if ((properties->dwCheckFlags&(path|nt_path|authenticode)) && !properties->ImagePath && !properties->hImageFileHandle)
            return advapi_error(ERROR_INVALID_PARAMETER);
        properties=(SAFER_CODE_PROPERTIES *)((BYTE *)properties+size);
    }
    DWORD machine=SAFER_LEVELID_FULLYTRUSTED,user=SAFER_LEVELID_FULLYTRUSTED;
    LSTATUS status=safer_default_level(HKEY_LOCAL_MACHINE,&machine);
    if (!status) status=safer_default_level(HKEY_CURRENT_USER,&user);
    if (status) return advapi_error(status);
    if (user<machine) return execute_SaferCreateLevel(SAFER_SCOPEID_USER,user,0,out,NULL);
    return execute_SaferCreateLevel(SAFER_SCOPEID_MACHINE,machine,0,out,NULL);
}

BOOL WINAPI execute_SaferGetLevelInformation(SAFER_LEVEL_HANDLE id,SAFER_OBJECT_INFO_CLASS kind,
                                              void *out,DWORD bytes,DWORD *needed)
{
    if (!needed) return advapi_error(ERROR_INVALID_PARAMETER);
    RtlAcquireSRWLockExclusive(&advapi_lock);
    struct advapi_object *entry=*advapi_find(id,ADVAPI_LEVEL);
    DWORD level=entry ? entry->value : MAXDWORD;
    DWORD scope=entry ? entry->scope : 0;
    RtlReleaseSRWLockExclusive(&advapi_lock);
    if (!scope) return advapi_error(ERROR_INVALID_HANDLE);
    DWORD value;
    switch (kind) {
    case SaferObjectLevelId: value=level; break;
    case SaferObjectScopeId: value=scope; break;
    case SaferObjectBuiltin: value=TRUE; break;
    case SaferObjectDisallowed: value=level==SAFER_LEVELID_DISALLOWED; break;
    default: return advapi_error(ERROR_NOT_SUPPORTED);
    }
    *needed=sizeof(value);
    if (!out || bytes<sizeof(value)) return advapi_error(ERROR_INSUFFICIENT_BUFFER);
    registry_copy(out,&value,sizeof(value));
    return TRUE;
}

BOOL WINAPI execute_SaferCloseLevel(SAFER_LEVEL_HANDLE id)
{
    return advapi_close(id,ADVAPI_LEVEL);
}

BOOL WINAPI execute_SaferComputeTokenFromLevel(SAFER_LEVEL_HANDLE id,HANDLE input,HANDLE *out,DWORD flags,void *reserved)
{
    const DWORD extra=flags&(SAFER_TOKEN_COMPARE_ONLY|SAFER_TOKEN_WANT_FLAGS);
    if ((!out && !(flags&SAFER_TOKEN_COMPARE_ONLY)) || (extra && !reserved) ||
        (flags&~(SAFER_TOKEN_NULL_IF_EQUAL|SAFER_TOKEN_COMPARE_ONLY|SAFER_TOKEN_WANT_FLAGS)))
        return advapi_error(ERROR_INVALID_PARAMETER);
    if (out) *out=NULL;
    RtlAcquireSRWLockExclusive(&advapi_lock);
    struct advapi_object *entry=*advapi_find(id,ADVAPI_LEVEL);
    DWORD level=entry ? entry->value : MAXDWORD;
    RtlReleaseSRWLockExclusive(&advapi_lock);
    if (level==MAXDWORD) return advapi_error(ERROR_INVALID_HANDLE);
    if (level==SAFER_LEVELID_DISALLOWED) return advapi_error(ERROR_ACCESS_DISABLED_BY_POLICY);
    if (level==SAFER_LEVELID_FULLYTRUSTED && !(flags&SAFER_TOKEN_NULL_IF_EQUAL))
        return advapi_error(ERROR_INVALID_PARAMETER);

    /* All guest tokens are immutable, nonadministrative and lack elevated
     * privileges. A normal-user restriction is therefore an identity
     * operation. Do not return such a token for a stricter policy. */
    HANDLE opened=NULL;
    if (!input) {
        if (!execute_OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&opened)) return FALSE;
        input=opened;
    }
    TOKEN_TYPE type;
    DWORD needed;
    BOOL result=execute_GetTokenInformation(input,TokenType,&type,sizeof(type),&needed);
    if (result) {
        BOOL equal=level==SAFER_LEVELID_NORMALUSER || level==SAFER_LEVELID_FULLYTRUSTED;
        if (flags&SAFER_TOKEN_COMPARE_ONLY) *(DWORD *)reserved=equal ? 0 : MAXDWORD;
        else if (!equal) result=advapi_error(ERROR_NOT_SUPPORTED);
        else {
            if (flags&SAFER_TOKEN_WANT_FLAGS) *(DWORD *)reserved=0;
            if (!(flags&SAFER_TOKEN_NULL_IF_EQUAL))
                result=execute_DuplicateTokenEx(input,0,NULL,SecurityImpersonation,type,out);
        }
    }
    if (opened) NtClose(opened);
    return result;
}

/* A guest session has no Windows Event Log service. Deliver local event
 * records to the same diagnostic stream as OutputDebugString, keeping
 * their source, type, category, identifier and insertion strings together. */
HANDLE WINAPI execute_RegisterEventSourceW(LPCWSTR server,LPCWSTR source)
{
    if (server && *server && !(server[0]=='.' && !server[1])) {
        SetLastError(RPC_S_SERVER_UNAVAILABLE);
        return NULL;
    }
    DWORD length=0;
    if (source) while (length<=255 && source[length]) length++;
    if (!length || length>255) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return advapi_open(ADVAPI_SOURCE,length,0,source);
}

BOOL WINAPI execute_DeregisterEventSource(HANDLE handle)
{
    return advapi_close(handle,ADVAPI_SOURCE);
}

static WCHAR *event_hex(WCHAR *out,DWORD value,DWORD digits)
{
    while (digits) *out++=L"0123456789abcdef"[(value>>(4*--digits))&15];
    return out;
}

BOOL WINAPI execute_ReportEventW(HANDLE handle,WORD type,WORD category,DWORD event,PSID sid,WORD count,
                                 DWORD bytes,LPCWSTR *strings,void *data)
{
    if ((bytes && !data) || (count && !strings) || (sid && !execute_IsValidSid(sid)))
        return advapi_error(ERROR_INVALID_PARAMETER);
    if (bytes>61440) return advapi_error(ERROR_INVALID_PARAMETER);
    WCHAR source[256];
    RtlAcquireSRWLockShared(&advapi_lock);
    struct advapi_object *entry=*advapi_find(handle,ADVAPI_SOURCE);
    DWORD length=entry ? entry->value : 0;
    if (entry) registry_copy(source,entry->name,(length+1)*sizeof(WCHAR));
    RtlReleaseSRWLockShared(&advapi_lock);
    if (!length) return advapi_error(ERROR_INVALID_HANDLE);

    DWORD sid_bytes=sid ? execute_GetLengthSid(sid) : 0;
    SIZE_T capacity=length+40+2*(bytes+sid_bytes);
    for (WORD i=0;i<count;i++) {
        if (!strings[i]) return advapi_error(ERROR_INVALID_PARAMETER);
        DWORD len=0;
        while (strings[i][len]) if (++len>31839) return advapi_error(ERROR_INVALID_PARAMETER);
        capacity+=len+1;
    }
    WCHAR *record=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(WCHAR));
    if (!record) return advapi_error(ERROR_NOT_ENOUGH_MEMORY);
    registry_copy(record,source,length*sizeof(WCHAR));
    WCHAR *p=record+length;
    *p++=' '; *p++='[';
    p=event_hex(p,type,4); *p++='/';
    p=event_hex(p,category,4); *p++='/';
    p=event_hex(p,event,8); *p++=']';
    if (sid) {
        *p++=' ';
        for (DWORD i=0;i<sid_bytes;i++) p=event_hex(p,((BYTE *)sid)[i],2);
    }
    WCHAR *limit=record+capacity-2*bytes-2;
    for (WORD i=0;i<count;i++) {
        *p++='\n';
        const WCHAR *text=strings[i];
        while (p<limit && *text) *p++=*text++;
        if (p>=limit) {
            HeapFree(GetProcessHeap(),0,record);
            return advapi_error(ERROR_INVALID_PARAMETER);
        }
    }
    if (bytes) {
        *p++='\n';
        for (DWORD i=0;i<bytes;i++) p=event_hex(p,((BYTE *)data)[i],2);
    }
    *p=0;
    WCHAR *start=record;
    for (;p-start>=32768;start+=32767) {
        WCHAR saved=start[32767];
        start[32767]=0;
        OutputDebugStringW(start);
        start[32767]=saved;
    }
    OutputDebugStringW(start);
    HeapFree(GetProcessHeap(),0,record);
    return TRUE;
}

DWORD WINAPI execute_EvtIntReportEventAndSourceAsync(void *context,LPCWSTR source,WORD type,WORD category,
                                                     DWORD event,PSID sid,WORD count,DWORD size,
                                                     LPCWSTR *strings,void *data)
{
    DWORD saved=GetLastError();
    HANDLE handle=execute_RegisterEventSourceW(NULL,source);
    BOOL ok=handle && execute_ReportEventW(handle,type,category,event,sid,count,size,strings,data);
    DWORD result=ok ? ERROR_SUCCESS : GetLastError();
    if (handle) execute_DeregisterEventSource(handle);
    SetLastError(saved);
    return result;
}

void WINAPI execute_ShipAssert(DWORD tag,DWORD flags)
{
    DWORD saved=GetLastError();
    WCHAR text[40]=L"ShipAssert ";
    WCHAR *end=event_hex(text+11,tag,8);
    *end++=L' ';
    *event_hex(end,flags,8)=0;
    OutputDebugStringW(text);
    SetLastError(saved);
}
