#define _ADVAPI32_
#ifndef NDEBUG
#define NDEBUG
#endif
#include <windows.h>
#include <assert.h>
#include <iads.h>
#include <ntsecapi.h>
#include <ntstatus.h>
#include <sddl.h>
#include <string.h>
#include <wchar.h>

#define __msvcrt_ulong unsigned long
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

static int sechost_iswctype(WCHAR value, WORD mask)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &value, 1, &type) && (type & mask);
}

static void *sechost_alloc(SIZE_T size) { return HeapAlloc(GetProcessHeap(), 0, size); }
static void sechost_free(void *value) { HeapFree(GetProcessHeap(), 0, value); }

#undef iswspace
#undef iswdigit
#define iswspace(value) sechost_iswctype((value), C1_SPACE)
#define iswdigit(value) sechost_iswctype((value), C1_DIGIT)
#define GetSidLengthRequired(count) FIELD_OFFSET(SID, SubAuthority[count])
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define malloc sechost_alloc
#define free sechost_free
#define _wcsnicmp sechost_wcsnicmp
#define wcsnicmp sechost_wcsnicmp
#define DECLSPEC_HOTPATCH
#include "wine-sechost-string.inc"
#include "wine-sechost-sddl.inc"

static void print_sid_decimal(DWORD value,WCHAR **out,ULONG *length)
{
    WCHAR digits[10],*end=digits+ARRAY_SIZE(digits),*start=end;
    do {
        *--start=L'0'+value%10;
        value/=10;
    } while (value);
    print_string(start,end-start,out,length);
}

#include "wine-sechost-print-sid.inc"

struct lookup_policy {
    struct lookup_policy *next;
    ULONG_PTR handle;
    ACCESS_MASK access;
};

static struct lookup_policy *lookup_policies;
static SRWLOCK lookup_policy_lock=SRWLOCK_INIT;
static ULONG_PTR lookup_policy_serial;

NTSTATUS WINAPI LsaLookupOpenLocalPolicy(LSA_OBJECT_ATTRIBUTES *attributes,ACCESS_MASK access,LSA_HANDLE *output)
{
    const ACCESS_MASK readable=POLICY_VIEW_LOCAL_INFORMATION|POLICY_LOOKUP_NAMES|READ_CONTROL;
    if (!attributes || !output) return STATUS_INVALID_PARAMETER;
    *output=NULL;
    if ((attributes->Length && attributes->Length!=sizeof(*attributes)) || attributes->ObjectName ||
        attributes->SecurityDescriptor || attributes->SecurityQualityOfService ||
        (attributes->Attributes & ~0x40u)) return STATUS_INVALID_PARAMETER;
    attributes->RootDirectory=NULL;
    if (access & ~(readable|MAXIMUM_ALLOWED)) return STATUS_ACCESS_DENIED;
    if (access & MAXIMUM_ALLOWED) access=readable;
    struct lookup_policy *policy=sechost_alloc(sizeof(*policy));
    if (!policy) return STATUS_NO_MEMORY;
    AcquireSRWLockExclusive(&lookup_policy_lock);
    if (lookup_policy_serial==~(ULONG_PTR)0) {
        ReleaseSRWLockExclusive(&lookup_policy_lock);
        sechost_free(policy);
        return STATUS_NO_MEMORY;
    }
    *policy=(struct lookup_policy){lookup_policies,++lookup_policy_serial,access};
    lookup_policies=policy;
    *output=(LSA_HANDLE)policy->handle;
    ReleaseSRWLockExclusive(&lookup_policy_lock);
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI LsaLookupClose(LSA_HANDLE handle)
{
    AcquireSRWLockExclusive(&lookup_policy_lock);
    struct lookup_policy **slot=&lookup_policies;
    while (*slot && (*slot)->handle!=(ULONG_PTR)handle) slot=&(*slot)->next;
    struct lookup_policy *policy=*slot;
    if (policy) *slot=policy->next;
    ReleaseSRWLockExclusive(&lookup_policy_lock);
    if (!policy) return STATUS_INVALID_HANDLE;
    sechost_free(policy);
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI LsaLookupGetDomainInfo(LSA_HANDLE handle,POLICY_INFORMATION_CLASS type,void **output)
{
    if (!output) return STATUS_INVALID_PARAMETER;
    AcquireSRWLockShared(&lookup_policy_lock);
    const struct lookup_policy *policy=lookup_policies;
    while (policy && policy->handle!=(ULONG_PTR)handle) policy=policy->next;
    const NTSTATUS status=!policy ? STATUS_INVALID_HANDLE :
        (policy->access & POLICY_VIEW_LOCAL_INFORMATION) ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    ReleaseSRWLockShared(&lookup_policy_lock);
    if (status) return status;
    if (type!=PolicyAccountDomainInformation) return STATUS_INVALID_INFO_CLASS;

    /* Wine represents an account-domain result as one owned allocation.
       Use the same virtual computer SID as the guest's well-known SID parser. */
    static const WCHAR domain[]=L"EXECUTE";
    struct account_domain {
        POLICY_ACCOUNT_DOMAIN_INFO info;
        BYTE sid[FIELD_OFFSET(SID,SubAuthority[4])];
        WCHAR name[ARRAY_SIZE(domain)];
    };
    struct account_domain *entry=sechost_alloc(sizeof(*entry));
    if (!entry) return STATUS_NO_MEMORY;
    memcpy(entry->name,domain,sizeof(domain));
    get_computer_sid(entry->sid);
    entry->info.DomainName=(LSA_UNICODE_STRING){sizeof(domain)-sizeof(WCHAR),sizeof(domain),entry->name};
    entry->info.DomainSid=entry->sid;
    *output=entry;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI LsaLookupFreeMemory(void *buffer)
{
    return !buffer || HeapFree(GetProcessHeap(),0,buffer) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

/* Execute's file provider exposes ordinary files, with no EFS metadata. */
BOOL WINAPI DecryptFileW(LPCWSTR path, DWORD reserved)
{
    if (!path || reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD attributes=GetFileAttributesW(path);
    if (attributes==INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(attributes & FILE_ATTRIBUTE_ENCRYPTED)) return TRUE;
    SetLastError(ERROR_NO_EFS);
    return FALSE;
}

DWORD WINAPI DuplicateEncryptionInfoFile(LPCWSTR source, LPCWSTR destination,
    DWORD creation, DWORD attributes, LPSECURITY_ATTRIBUTES security)
{
    if (!source || !destination) return ERROR_INVALID_PARAMETER;
    DWORD source_attributes=GetFileAttributesW(source);
    if (source_attributes==INVALID_FILE_ATTRIBUTES) return GetLastError();
    return source_attributes & FILE_ATTRIBUTE_ENCRYPTED ? ERROR_NO_EFS : ERROR_FILE_NOT_ENCRYPTED;
}

/* The transient policy namespace is separate from kernel-object security.
 * This guest has no configured transient security descriptors. Report the
 * missing named entry so callers can apply the ordinary object defaults. */
NTSTATUS WINAPI QueryTransientObjectSecurityDescriptor(ULONG category,const WCHAR *name,
                                                       PSECURITY_DESCRIPTOR *descriptor)
{
    if (category>12 || category==7 || !name || !descriptor) return STATUS_INVALID_PARAMETER;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

void WINAPI FreeTransientObjectSecurityDescriptor(PSECURITY_DESCRIPTOR descriptor)
{
    if (descriptor) sechost_free(descriptor);
}
