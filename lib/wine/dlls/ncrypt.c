/* Guest software storage provider. Wine's NCrypt property model gives
 * every provider its own object and private property values.
 * No host key files or native provider handles cross the guest boundary.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ncrypt.h>
#include <stdint.h>

struct property {
    struct property *next;
    DWORD size;
    BYTE *value;
    WCHAR name[1];
};

struct provider {
    struct provider *next;
    struct property *properties;
};

static CRITICAL_SECTION provider_lock={.LockCount=-1};
static struct provider *providers;

static struct provider **find_provider(NCRYPT_HANDLE handle)
{
    struct provider **slot=&providers;
    while (*slot && (NCRYPT_HANDLE)*slot!=handle) slot=&(*slot)->next;
    return slot;
}
static BOOL equal_string(LPCWSTR left,LPCWSTR right)
{
    return CompareStringOrdinal(left,-1,right,-1,FALSE)==CSTR_EQUAL;
}
static void copy_bytes(BYTE *dest,const BYTE *src,DWORD bytes)
{
    for (DWORD i=0;i<bytes;++i) dest[i]=src[i];
}
static struct property **property_slot(struct provider *object,LPCWSTR name)
{
    struct property **slot=&object->properties;
    while (*slot && !equal_string((*slot)->name,name)) slot=&(*slot)->next;
    return slot;
}

SECURITY_STATUS WINAPI NCryptOpenStorageProvider(NCRYPT_PROV_HANDLE *out,LPCWSTR name,DWORD flags)
{
    if (!out) return NTE_INVALID_PARAMETER;
    if (flags) return NTE_BAD_FLAGS;
    if (name && CompareStringOrdinal(name,-1,MS_KEY_STORAGE_PROVIDER,-1,TRUE)!=CSTR_EQUAL)
        return NTE_BAD_PROVIDER;
    struct provider *provider=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*provider));
    if (!provider) return NTE_NO_MEMORY;
    EnterCriticalSection(&provider_lock);
    provider->next=providers;
    providers=provider;
    *out=(NCRYPT_PROV_HANDLE)provider;
    LeaveCriticalSection(&provider_lock);
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptFreeObject(NCRYPT_HANDLE handle)
{
    EnterCriticalSection(&provider_lock);
    struct provider **link=find_provider(handle),*object=*link;
    if (object) *link=object->next;
    LeaveCriticalSection(&provider_lock);
    if (!object) return NTE_INVALID_HANDLE;
    while (object->properties) {
        struct property *p=object->properties;
        object->properties=p->next;
        if (p->value) HeapFree(GetProcessHeap(),0,p->value);
        HeapFree(GetProcessHeap(),0,p);
    }
    HeapFree(GetProcessHeap(),0,object);
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptSetProperty(NCRYPT_HANDLE handle,LPCWSTR name,BYTE *input,DWORD size,DWORD flags)
{
    if (!name || (!input && size)) return NTE_INVALID_PARAMETER;
    if (flags&~NCRYPT_SILENT_FLAG) return NTE_NOT_SUPPORTED;
    if (equal_string(name,NCRYPT_PROVIDER_HANDLE_PROPERTY) || equal_string(name,NCRYPT_NAME_PROPERTY) ||
        equal_string(name,NCRYPT_IMPL_TYPE_PROPERTY)) return NTE_NOT_SUPPORTED;
    EnterCriticalSection(&provider_lock);
    struct provider *object=*find_provider(handle);
    SECURITY_STATUS status=NTE_INVALID_HANDLE;
    if (object) {
        struct property **link=property_slot(object,name);
        struct property *p=*link;
        status=NTE_NO_MEMORY;
        BYTE *value=size ? HeapAlloc(GetProcessHeap(),0,size) : NULL;
        if (!size || value) {
            if (!p) {
                SIZE_T chars=lstrlenW(name)+1;
                p=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*p)+(chars-1)*sizeof(WCHAR));
                if (p) {
                    lstrcpynW(p->name,name,(int)chars);
                    *link=p;
                }
            }
            if (p) {
                copy_bytes(value,input,size);
                if (p->value) HeapFree(GetProcessHeap(),0,p->value);
                p->size=size;
                p->value=value;
                status=ERROR_SUCCESS;
            } else if (value) HeapFree(GetProcessHeap(),0,value);
        }
    }
    LeaveCriticalSection(&provider_lock);
    return status;
}

SECURITY_STATUS WINAPI NCryptGetProperty(NCRYPT_HANDLE handle,LPCWSTR name,BYTE *output,DWORD capacity,
                                        DWORD *needed,DWORD flags)
{
    if (!needed || !name) return NTE_INVALID_PARAMETER;
    if (flags&~NCRYPT_SILENT_FLAG) return NTE_NOT_SUPPORTED;
    SECURITY_STATUS status=NTE_INVALID_HANDLE;
    EnterCriticalSection(&provider_lock);
    struct provider *object=*find_provider(handle);
    if (object) {
        struct property *p=*property_slot(object,name);
        const DWORD implementation=NCRYPT_IMPL_SOFTWARE_FLAG;
        const BYTE *data=NULL;
        DWORD bytes=0;
        if (equal_string(name,NCRYPT_NAME_PROPERTY)) {
            data=(const BYTE *)MS_KEY_STORAGE_PROVIDER;
            bytes=sizeof(MS_KEY_STORAGE_PROVIDER);
        } else if (equal_string(name,NCRYPT_IMPL_TYPE_PROPERTY)) {
            data=(const BYTE *)&implementation;
            bytes=sizeof(implementation);
        } else if (p) {
            data=p->value;
            bytes=p->size;
        }
        if (!data && !p) status=NTE_INVALID_PARAMETER;
        else {
            *needed=bytes;
            status=output && capacity<bytes ? NTE_BUFFER_TOO_SMALL : ERROR_SUCCESS;
            if (!status && output) copy_bytes(output,data,bytes);
        }
    }
    LeaveCriticalSection(&provider_lock);
    return status;
}
