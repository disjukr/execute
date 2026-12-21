/* Package full-name parsing uses Wine kernelbase/version.c. */
#include <appmodel.h>
#include "kernelbase-state.h"

HRESULT WINAPI CheckIsMSIXPackage(PCWSTR full_name,BOOL *is_msix)
{
    if (!full_name || !*full_name) return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
    if (!is_msix) return E_INVALIDARG;
    struct { PCWSTR name; BOOL is_msix; } request={full_name,FALSE};
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,13,(unsigned *)&request);
    if (!status) *is_msix=request.is_msix;
    return HRESULT_FROM_WIN32(status);
}

/* Resource contexts are borrowed from the immutable launch registration. */
static const DWORD resource_contexts[]={10,11};

static LONG current_resources_context(unsigned slot,UINT32 index,const void **context)
{
    if (!context) return ERROR_INVALID_PARAMETER;
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,resource_contexts[slot],NULL);
    if (status) return status;
    if (index) return ERROR_NOT_FOUND;
    *context=&resource_contexts[slot];
    return ERROR_SUCCESS;
}

LONG WINAPI GetCurrentPackageResourcesContext(UINT32 index,const void *reserved,const void **context)
{
    return current_resources_context(0,index,context);
}

LONG WINAPI GetCurrentPackageApplicationResourcesContext(UINT32 index,const void *reserved,const void **context)
{
    return current_resources_context(1,index,context);
}

LONG WINAPI GetPackageResourcesProperty(const void *context,UINT32 id,UINT32 *size,void *data,UINT32 *kind)
{
    if ((context!=&resource_contexts[0] && context!=&resource_contexts[1]) ||
        !size || (*size && !data) || !id || id>6) return ERROR_INVALID_PARAMETER;
    struct { void *data; UINT32 id,size,kind; } request={data,id,*size,0};
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,*(const DWORD *)context,(unsigned *)&request);
    if (!status || status==ERROR_INSUFFICIENT_BUFFER) {
        *size=request.size;
        if (kind) *kind=request.kind;
    }
    return status;
}

#include "kernelbase-package-query.h"

LONG WINAPI GetCurrentPackageId(UINT32 *length,BYTE *buffer)
{
    return query_current_package(0,0,length,buffer,NULL);
}

LONG WINAPI GetCurrentPackageInfo(UINT32 flags,UINT32 *length,BYTE *buffer,UINT32 *count)
{
    return query_current_package(1,flags,length,buffer,count);
}

LONG WINAPI GetCurrentPackageInfo2(UINT32 flags,PackagePathType type,UINT32 *length,BYTE *buffer,UINT32 *count)
{
    if ((UINT32)type>5 || (buffer && !count)) return ERROR_INVALID_PARAMETER;
    return query_current_package(2+(UINT32)type,flags,length,buffer,count);
}

HRESULT WINAPI GetCurrentPackageInfo3(UINT32 flags,UINT32 type,UINT32 *length,void *buffer,UINT32 *count)
{
    enum { PackageInfoGeneration=16, PackageInfoNameAliases=17 };
    if (type==PackageInfoNameAliases) {
        if (buffer && !count) return E_INVALIDARG;
        LONG status=query_current_package(8,flags,length,buffer,count);
        return HRESULT_FROM_WIN32(status);
    }
    if (type!=PackageInfoGeneration) {
        LONG status=GetCurrentPackageInfo2(flags,(PackagePathType)type,length,buffer,count);
        return HRESULT_FROM_WIN32(status);
    }
    if (!length || (*length && !buffer)) return E_INVALIDARG;
    if (count) *count=0;
    if (*length<sizeof(UINT32)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    /* This process has an immutable launch-time package graph. Its
       generation remains at the initial value for the process lifetime. */
    *(UINT32 *)buffer=0;
    *length=sizeof(UINT32);
    return S_OK;
}

static volatile LONG package_globalization_flags;
static void package_fill(void *,int,SIZE_T);

LONG WINAPI GetCurrentPackageGlobalizationContext(UINT32 index,const void *reserved,const void **context)
{
    if (!context) return ERROR_INVALID_PARAMETER;
    DWORD flags=0;
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,9,(unsigned *)&flags);
    if (status) return status;
    if (index) return ERROR_NOT_FOUND;
    _InterlockedExchange(&package_globalization_flags,(LONG)flags);
    *context=(const void *)&package_globalization_flags;
    return ERROR_SUCCESS;
}

LONG WINAPI GetPackageGlobalizationProperty(const void *context,UINT32 property,UINT32 *length,void *buffer)
{
    if (context!=(const void *)&package_globalization_flags || !length || (*length && !buffer) ||
        (property!=1 && property!=2)) return ERROR_INVALID_PARAMETER;
    const UINT32 capacity=*length;
    *length=sizeof(DWORD);
    if (capacity<sizeof(DWORD)) return ERROR_INSUFFICIENT_BUFFER;
    const DWORD flags=(DWORD)_InterlockedCompareExchange(&package_globalization_flags,0,0);
    package_fill(buffer,0,capacity);
    *(DWORD *)buffer=property==1 ? flags : (flags>>1)&1;
    return ERROR_SUCCESS;
}

static const WCHAR *package_find(const WCHAR *text,WCHAR separator)
{
    while (*text && *text!=separator) ++text;
    return *text==separator ? text : NULL;
}

static int package_compare_insensitive(const WCHAR *left,const WCHAR *right,SIZE_T count)
{
    for (SIZE_T i=0;i<count;++i) {
        int result=full_path_ascii_lower(left[i])-full_path_ascii_lower(right[i]);
        if (result || !left[i]) return result;
    }
    return 0;
}

static USHORT package_parse_version_part(const WCHAR *text,void *end,int base)
{
    unsigned value=0;
    while (*text>=L'0' && *text<=L'9') {
        value=value*10+(*text++-L'0');
        if (value>65535) return 0;
    }
    return value;
}

static void package_copy(void *dst,const void *src,SIZE_T length)
{
    for (SIZE_T i=0;i<length;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
}

static void package_fill(void *dst,int value,SIZE_T length)
{
    for (SIZE_T i=0;i<length;++i) ((BYTE *)dst)[i]=value;
}

static BOOL valid_package_component(const WCHAR *text,SIZE_T length,BOOL name)
{
    if (name ? (length<3 || length>50) : length>30) return FALSE;
    if (!length) return TRUE;
    if (text[length-1]==L'.' || full_path_legacy_device(text,length)) return FALSE;
    for (SIZE_T i=0;i<length;++i)
        if (!package_ascii_alphanumeric(text[i]) && text[i]!=L'.' && text[i]!=L'-') return FALSE;
    return TRUE;
}

static BOOL valid_package_version(const WCHAR *start,const WCHAR *end)
{
    for (unsigned part=0;part<4;++part) {
        const WCHAR *number=start;
        unsigned value=0;
        while (start<end && *start>=L'0' && *start<=L'9') {
            value=value*10+(*start++-L'0');
            if (value>65535 || start-number>5) return FALSE;
        }
        if (start==number) return FALSE;
        if (part==3) return start==end;
        if (start==end || *start++!=L'.') return FALSE;
    }
    return FALSE;
}

static BOOL valid_package_publisher_id(const WCHAR *publisher)
{
    if (!publisher) return FALSE;
    for (unsigned i=0;i<13;++i) {
        WCHAR ch=full_path_ascii_lower(publisher[i]);
        if (!package_ascii_alphanumeric(ch) || ch==L'i' || ch==L'l' || ch==L'o' || ch==L'u') return FALSE;
    }
    return publisher[13]==0;
}

static BOOL valid_full_package_name(const WCHAR *full_name,BOOL allow_bundle_resource)
{
    if (!full_name) return FALSE;
    const WCHAR *version=package_find(full_name,L'_');
    if (!version || !valid_package_component(full_name,version-full_name,TRUE)) return FALSE;
    const WCHAR *arch=package_find(version+1,L'_');
    if (!arch || !valid_package_version(version+1,arch)) return FALSE;
    const WCHAR *resource=package_find(arch+1,L'_');
    if (!resource || resource==arch+1) return FALSE;
    const WCHAR *publisher=package_find(resource+1,L'_');
    if (!publisher) return FALSE;
    if (!(allow_bundle_resource && publisher==resource+2 && resource[1]==L'~') &&
        !valid_package_component(resource+1,publisher-resource-1,FALSE)) return FALSE;
    return valid_package_publisher_id(publisher+1);
}

BOOL WINAPI execute_GetTokenInformation(HANDLE,TOKEN_INFORMATION_CLASS,void *,DWORD,DWORD *);

LONG WINAPI GetPackageStatusForUser(HANDLE token,PCWSTR full_name,DWORD *flags)
{
    if (!full_name || !flags) return ERROR_INVALID_PARAMETER;
    if (token && token!=(HANDLE)(LONG_PTR)-4) {
        /* A live query token in the only guest session refers to this
           desktop user. The native token service checks its access. */
        DWORD session,size;
        const DWORD last_error=GetLastError();
        const BOOL known=execute_GetTokenInformation(token,TokenSessionId,&session,sizeof(session),&size);
        const DWORD error=GetLastError();
        SetLastError(last_error);
        if (!known) return error;
    }
    if (!valid_full_package_name(full_name,TRUE)) return ERROR_INVALID_PARAMETER;
    struct { PCWSTR name; DWORD flags; } request={full_name,0};
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,12,(unsigned *)&request);
    if (!status) *flags=request.flags;
    return status;
}

static NTSTATUS package_claim_token(HANDLE token);
static LONG check_policy_token(HANDLE token,void *policy)
{
    if (!token || !policy) return ERROR_INVALID_PARAMETER;
    NTSTATUS status=package_claim_token(token);
    if (status) *(DWORD *)policy=0;
    return status;
}

#define lstrlenW wide_length
#define wcsnicmp package_compare_insensitive
#define wcschr package_find
#define wcstol package_parse_version_part
#define memcpy package_copy
#define memset package_fill
#define FIXME(...) ((void)0)
#include "wine-package-full-name.inc"
#undef FIXME
#undef memset
#undef memcpy
#undef wcstol
#undef wcschr
#undef wcsnicmp
#undef lstrlenW

LONG WINAPI PackageFamilyNameFromId(const PACKAGE_ID *id,UINT32 *length,WCHAR *output)
{
    if (!id || !id->name || !length || (*length && !output) ||
        !valid_package_publisher_id(id->publisherId)) return ERROR_INVALID_PARAMETER;
    SIZE_T name=wide_length(id->name);
    if (!valid_package_component(id->name,name,TRUE)) return ERROR_INVALID_PARAMETER;
    WCHAR family[50+1+13+1];
    package_copy(family,id->name,name*sizeof(WCHAR));
    family[name++]=L'_';
    package_copy(family+name,id->publisherId,14*sizeof(WCHAR));
    return copy_package_string(family,length,output);
}

LONG WINAPI PackageNameAndPublisherIdFromFamilyName(const WCHAR *family,UINT32 *name_length,WCHAR *name,
                                                   UINT32 *publisher_length,WCHAR *publisher)
{
    if (!family || !name_length || !publisher_length || (*name_length && !name) ||
        (*publisher_length && !publisher)) return ERROR_INVALID_PARAMETER;
    const WCHAR *separator=package_find(family,L'_');
    if (!separator || !valid_package_component(family,separator-family,TRUE) ||
        !valid_package_publisher_id(separator+1)) return ERROR_INVALID_PARAMETER;
    UINT32 needed=separator-family+1;
    BOOL fits=*name_length>=needed && *publisher_length>=14;
    *name_length=needed;
    *publisher_length=14;
    if (!fits) return ERROR_INSUFFICIENT_BUFFER;
    WCHAR identity[50+1+13+1];
    package_copy(identity,family,(needed+14)*sizeof(WCHAR));
    identity[needed-1]=0;
    package_copy(name,identity,needed*sizeof(WCHAR));
    package_copy(publisher,identity+needed,14*sizeof(WCHAR));
    return ERROR_SUCCESS;
}

LONG WINAPI PackageFamilyNameFromFullName(const WCHAR *full_name,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output)) return ERROR_INVALID_PARAMETER;
    union {
        PACKAGE_ID id;
        BYTE bytes[sizeof(PACKAGE_ID)+(50+1+30+1+13+1)*sizeof(WCHAR)];
    } parsed;
    UINT32 size=sizeof(parsed.bytes);
    LONG error=PackageIdFromFullName(full_name,PACKAGE_INFORMATION_BASIC,&size,parsed.bytes);
    if (error) return error;
    return PackageFamilyNameFromId(&parsed.id,length,output);
}

/* The launch graph is the guest's set of registered packages. Keep all output
 * pointers in the caller's buffer, even when several resources share a family. */
LONG WINAPI FindPackagesByPackageFamily(PCWSTR family,UINT32 filters,UINT32 *count,PWSTR *names,
                                       UINT32 *length,WCHAR *buffer,UINT32 *properties)
{
    if (!family || !count || !length || (*count && !names) || (*length && !buffer))
        return ERROR_INVALID_PARAMETER;
    UINT32 name_size=0,publisher_size=0;
    LONG status=PackageNameAndPublisherIdFromFamilyName(family,&name_size,NULL,&publisher_size,NULL);
    if (status!=ERROR_INSUFFICIENT_BUFFER) return status;
    UINT32 size=0,entries=0;
    status=GetCurrentPackageInfo(filters,&size,NULL,&entries);
    if (status==APPMODEL_ERROR_NO_PACKAGE || (!status && !entries)) {
        *count=*length=0;
        return ERROR_SUCCESS;
    }
    if (status!=ERROR_INSUFFICIENT_BUFFER) return status;
    PACKAGE_INFO *graph=HeapAlloc(GetProcessHeap(),0,size);
    if (!graph) return ERROR_OUTOFMEMORY;
    status=GetCurrentPackageInfo(filters,&size,(BYTE *)graph,&entries);
    if (!status) {
        UINT32 matches=0,required=0;
        for (UINT32 i=0;i<entries;i++) {
            if (package_compare_insensitive(graph[i].packageFamilyName,family,name_size+publisher_size)) continue;
            required+=wide_length(graph[i].packageFullName)+1;
            graph[matches++]=graph[i];
        }
        if (*count<matches || *length<required) status=ERROR_INSUFFICIENT_BUFFER;
        else for (UINT32 i=0;i<matches;i++) {
            SIZE_T chars=wide_length(graph[i].packageFullName)+1;
            package_copy(buffer,graph[i].packageFullName,chars*sizeof(WCHAR));
            names[i]=buffer;
            if (properties) properties[i]=graph[i].flags & ~(PACKAGE_FILTER_HEAD|PACKAGE_FILTER_DIRECT);
            buffer+=chars;
        }
        *count=matches;
        *length=required;
    }
    HeapFree(GetProcessHeap(),0,graph);
    return status;
}

LONG WINAPI GetPackagesByPackageFamily(PCWSTR family,UINT32 *count,PWSTR *names,
                                      UINT32 *length,WCHAR *buffer)
{
    /* Include registered resource and optional packages, even when they
       are not direct dependencies of the process. */
    const UINT32 filters=PACKAGE_FILTER_HEAD|PACKAGE_FILTER_DIRECT|PACKAGE_FILTER_RESOURCE|
                         PACKAGE_FILTER_BUNDLE|PACKAGE_FILTER_OPTIONAL;
    return FindPackagesByPackageFamily(family,filters,count,names,length,buffer,NULL);
}

LONG WINAPI GetStagedPackagePathByFullName2(const WCHAR *full_name,UINT32 type,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output) || !valid_full_package_name(full_name,TRUE))
        return ERROR_INVALID_PARAMETER;
    const WCHAR *arch=package_find(package_find(full_name,L'_')+1,L'_')+1;
    if (processor_arch_from_string(arch,package_find(arch,L'_')-arch)==~0u) return ERROR_INVALID_PARAMETER;
    if (type==0 || type==2) return GetPackagePathByFullName(full_name,length,output);
    UINT32 required=0;
    LONG status=GetPackagePathByFullName(full_name,&required,NULL);
    if (status!=ERROR_INSUFFICIENT_BUFFER) return status;
    if (type>5) return ERROR_INVALID_PARAMETER;
    return type==1 ? APPMODEL_ERROR_NO_MUTABLE_DIRECTORY : ERROR_NOT_FOUND;
}

LONG WINAPI GetStagedPackagePathByFullName(PCWSTR full_name,UINT32 *length,PWSTR output)
{
    return GetStagedPackagePathByFullName2(full_name,0,length,output);
}

HRESULT WINAPI AppXGetOSMaxVersionTested(const WCHAR *full_name,ULONGLONG *version)
{
    if (!full_name || !version) return E_INVALIDARG;
    if (!*full_name) return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
    struct { const WCHAR *name; ULONGLONG version; } request={full_name,0};
    LONG status=GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,8,(unsigned *)&request);
    if (!status) *version=request.version;
    return HRESULT_FROM_WIN32(status);
}

LONG WINAPI GetStagedPackageOrigin(const WCHAR *full_name,PackageOrigin *origin)
{
    if (!origin) return ERROR_INVALID_PARAMETER;
    if (!full_name || !*full_name) return ERROR_MORE_DATA;
    struct { const WCHAR *name; DWORD origin; } request={full_name,0};
    LONG status=GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,7,(unsigned *)&request);
    if (!status) *origin=(PackageOrigin)request.origin;
    return status;
}

__declspec(dllimport) NTSTATUS WINAPI NtQueryInformationToken(HANDLE,TOKEN_INFORMATION_CLASS,void *,ULONG,ULONG *);
__declspec(dllimport) NTSTATUS WINAPI NtOpenThreadToken(HANDLE,ACCESS_MASK,BOOLEAN,HANDLE *);
__declspec(dllimport) NTSTATUS WINAPI NtClose(HANDLE);

static NTSTATUS package_claim_token(HANDLE token)
{
    if (token==(HANDLE)(LONG_PTR)-4 || token==(HANDLE)(LONG_PTR)-6)
        return STATUS_SUCCESS;
    if (token==(HANDLE)(LONG_PTR)-5) {
        HANDLE thread_token;
        NTSTATUS status=NtOpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread_token);
        if (!status) NtClose(thread_token);
        return status;
    }
    TOKEN_TYPE type;
    ULONG size;
    return NtQueryInformationToken(token,TokenType,&type,sizeof(type),&size);
}

static NTSTATUS copy_package_claim_text(WCHAR *output,SIZE_T *bytes,const WCHAR *text)
{
    if (!output) return STATUS_SUCCESS;
    const SIZE_T capacity=*bytes/sizeof(WCHAR);
    if (!capacity || capacity>0x7fffffffu) return STATUS_INVALID_PARAMETER;
    const SIZE_T length=wide_length(text);
    const SIZE_T copied=length<capacity ? length : capacity-1;
    for (SIZE_T i=0;i<copied;++i) output[i]=text[i];
    output[copied]=0;
    if (copied!=length) return STATUS_BUFFER_OVERFLOW;
    *bytes=(length+1)*sizeof(WCHAR);
    return STATUS_SUCCESS;
}

typedef struct { ULONG flags,origin; } guest_package_claim;

NTSTATUS WINAPI execute_RtlQueryPackageClaims(HANDLE token,WCHAR *package_name,SIZE_T *package_bytes,
                                             WCHAR *app_id,SIZE_T *app_bytes,GUID *dynamic_id,
                                             guest_package_claim *claim,ULONGLONG *attributes)
{
    if (attributes) *attributes=0;
    NTSTATUS status=package_claim_token(token);
    if (status) return status;
    WCHAR full_name[260];
    UINT32 length=ARRAY_SIZE(full_name);
    if (GetCurrentPackageFullName(&length,full_name)) return STATUS_NOT_FOUND;
    if (!!package_name!=!!package_bytes || !!app_id!=!!app_bytes) return STATUS_INVALID_PARAMETER;

    WCHAR aumid[260];
    length=ARRAY_SIZE(aumid);
    const WCHAR *relative=NULL;
    if (!GetCurrentApplicationUserModelId(&length,aumid)) {
        const WCHAR *separator=aumid;
        while (*separator && *separator!=L'!') ++separator;
        if (*separator && separator[1]) relative=separator+1;
    }
    if (claim) {
        /* The modeled packaged desktop process runs outside an AppContainer. */
        enum { PACKAGED_APPLICATION=1, FULL_TRUST=4 };
        PackageOrigin origin=0;
        GetStagedPackageOrigin(full_name,&origin);
        claim->flags=FULL_TRUST|(relative ? PACKAGED_APPLICATION : 0);
        claim->origin=origin;
    }
    if (attributes) *attributes=3; /* WIN://SYSAPPID and WIN://PKG */
    status=copy_package_claim_text(package_name,package_bytes,full_name);
    if (status) return status;
    if (app_id && !relative) return STATUS_NOT_FOUND;
    status=copy_package_claim_text(app_id,app_bytes,relative);
    if (!status && dynamic_id) *dynamic_id=(GUID){0};
    return status;
}

LONG WINAPI GetCurrentPackageFamilyName(UINT32 *length,WCHAR *output)
{
    return current_package_name(6,length,output);
}

/* Launch identity belongs to this process. Never return it for another
 * process whose package registration the guest cannot inspect. */
static LONG process_package_name(HANDLE process,UINT operation,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output)) return ERROR_INVALID_PARAMETER;
    if (!process) return ERROR_INVALID_HANDLE;
    if (process!=GetCurrentProcess()) {
        DWORD saved=GetLastError(),id=GetProcessId(process),error=GetLastError();
        SetLastError(saved);
        if (!id) return error;
        if (id!=GetCurrentProcessId()) return ERROR_NOT_SUPPORTED;
    }
    return current_package_name(operation,length,output);
}

LONG WINAPI GetApplicationUserModelId(HANDLE process,UINT32 *length,WCHAR *output)
{
    return process_package_name(process,3,length,output);
}

LONG WINAPI GetPackageFamilyName(HANDLE process,UINT32 *length,WCHAR *output)
{
    return process_package_name(process,6,length,output);
}

LONG WINAPI GetPackageFullName(HANDLE process,UINT32 *length,WCHAR *output)
{
    return process_package_name(process,2,length,output);
}

LSTATUS WINAPI execute_RegGetValueW(HKEY,LPCWSTR,LPCWSTR,DWORD,LPDWORD,LPVOID,LPDWORD);
const WCHAR *kernelbase_system_root(void);

LONG WINAPI GetSystemMetadataPathForPackage(const WCHAR *full_name,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output) || !valid_full_package_name(full_name,TRUE))
        return ERROR_INVALID_PARAMETER;
    const WCHAR *arch=package_find(package_find(full_name,L'_')+1,L'_')+1;
    if (processor_arch_from_string(arch,package_find(arch,L'_')-arch)==~0u) return ERROR_INVALID_PARAMETER;
    WCHAR path[MAX_PATH+128];
    DWORD bytes=MAX_PATH*sizeof(WCHAR);
    LONG status=execute_RegGetValueW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",L"Common AppData",
        RRF_RT_REG_SZ,NULL,path,&bytes);
    if (status) {
        if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_INVALID_HANDLE) return status;
        const WCHAR *root=kernelbase_system_root();
        if (!full_path_is_drive(root[0]) || root[1]!=L':' || root[2]!=L'\\') return ERROR_PATH_NOT_FOUND;
        static const WCHAR program_data[]=L"\\ProgramData";
        path[0]=root[0];
        path[1]=L':';
        package_copy(path+2,program_data,sizeof(program_data));
    } else if (bytes<4*sizeof(WCHAR) || bytes>MAX_PATH*sizeof(WCHAR) || bytes%sizeof(WCHAR) ||
               path[bytes/sizeof(WCHAR)-1]) return ERROR_INVALID_DATA;
    if (!full_path_is_drive(path[0]) || path[1]!=L':' || path[2]!=L'\\') return ERROR_INVALID_DATA;
    SIZE_T used=wide_length(path);
    while (used>2 && path[used-1]==L'\\') --used;
    static const WCHAR suffix[]=L"\\Microsoft\\Windows\\AppRepository\\Packages\\";
    SIZE_T name=wide_length(full_name);
    if (used+ARRAY_SIZE(suffix)+name>ARRAY_SIZE(path)) return ERROR_FILENAME_EXCED_RANGE;
    package_copy(path+used,suffix,sizeof(suffix)-sizeof(WCHAR));
    package_copy(path+used+ARRAY_SIZE(suffix)-1,full_name,(name+1)*sizeof(WCHAR));
    return copy_package_string(path,length,output);
}
