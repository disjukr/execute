/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Use Wine's enumeration and callback order for both normal and datafile
 * mappings. Check relative offsets before handing the directory to Wine so
 * the callbacks can execute outside the loader lock and guest SEH scope. */
static NTSTATUS check_resource_directory(HMODULE image,const LDR_RESOURCE_INFO *info,
        ULONG level,const IMAGE_RESOURCE_DIRECTORY **result)
{
    const void *entry;
    NTSTATUS status=find_entry(image,info,level,&entry,TRUE);
    if (status) return status;
    ULONG bytes;
    const BYTE *base=RtlImageDirectoryEntryToData(image,TRUE,IMAGE_DIRECTORY_ENTRY_RESOURCE,&bytes);
    const IMAGE_RESOURCE_DIRECTORY *dir=entry;
    ULONG_PTR offset=(ULONG_PTR)dir-(ULONG_PTR)base;
    if (!base || bytes<sizeof(*dir) || offset>bytes-sizeof(*dir)) return STATUS_RESOURCE_DATA_NOT_FOUND;
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *items=(const IMAGE_RESOURCE_DIRECTORY_ENTRY *)(dir+1);
    UINT count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    if (count>(bytes-offset-sizeof(*dir))/sizeof(*items)) return STATUS_RESOURCE_DATA_NOT_FOUND;
    for (UINT i=0;i<count;++i) {
        if (!items[i].NameIsString) continue;
        ULONG pos=items[i].NameOffset;
        if (pos>bytes-sizeof(WORD)) return STATUS_RESOURCE_DATA_NOT_FOUND;
        const IMAGE_RESOURCE_DIR_STRING_U *str=(const IMAGE_RESOURCE_DIR_STRING_U *)(base+pos);
        if (str->Length>(bytes-pos-sizeof(WORD))/sizeof(WCHAR)) return STATUS_RESOURCE_DATA_NOT_FOUND;
    }
    *result=dir;
    return STATUS_SUCCESS;
}

static NTSTATUS enum_resource_directory(HMODULE module,const LDR_RESOURCE_INFO *info,
        ULONG level,const IMAGE_RESOURCE_DIRECTORY **out)
{
    if (!((ULONG_PTR)module&3)) return check_resource_directory(module,info,level,out);
    EnterCriticalSection(&mui_lock);
    struct mui_satellite *view=*datafile_slot(module);
    NTSTATUS status=view ? check_resource_directory(view->image_layout ? (HMODULE)view->file : module,
                            info,level,out) : STATUS_INVALID_HANDLE;
    LeaveCriticalSection(&mui_lock);
    return status;
}

struct enum_resource_name { WCHAR *Buffer; };
static NTSTATUS get_res_nameW(LPCWSTR type,struct enum_resource_name *name)
{
    name->Buffer=resource_name(type,FALSE);
    if (!name->Buffer && !IS_INTRESOURCE(type) && type[0]!='#') return STATUS_NO_MEMORY;
    return STATUS_SUCCESS;
}

#define LdrFindResourceDirectory_U enum_resource_directory
#define UNICODE_STRING struct enum_resource_name
#define RtlNtStatusToDosError RtlNtStatusToDosErrorNoTeb
#define FIXME(...) ((void)0)
#define __TRY if (1)
#define __EXCEPT_PAGE_FAULT else
#define __ENDTRY
#include "wine-resource-enum.inc"
#undef __ENDTRY
#undef __EXCEPT_PAGE_FAULT
#undef __TRY
#undef FIXME
#undef RtlNtStatusToDosError
#undef UNICODE_STRING
#undef LdrFindResourceDirectory_U
