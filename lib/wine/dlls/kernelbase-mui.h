/* The guest loads the satellite as file data. No image loading, code, or
 * DLL lifetime changes are needed to serve its localized PE resources. */
#include "wine-kernelbase-mui.inc"

struct mui_satellite {
    struct mui_satellite *next;
    HMODULE owner;
    WCHAR path[MAX_PATH],fallback_for[MAX_PATH];
    const struct mui_resource *metadata;
    BYTE *file;
    DWORD file_size;
    const IMAGE_SECTION_HEADER *sections;
    UINT section_count;
    const BYTE *directory;
    DWORD directory_size;
    BOOL image_layout;
};

static struct mui_satellite *mui_satellites;
static struct mui_satellite *datafiles;
static RTL_CRITICAL_SECTION mui_lock={.LockCount=-1};
BOOL kernelbase_mui_locale_name(LANGID,WCHAR *,INT);

static const WCHAR mui_type[]=L"MUI";

static const void *mui_rva(const struct mui_satellite *view, DWORD rva, DWORD length)
{
    for (UINT i=0;i<view->section_count;++i) {
        const IMAGE_SECTION_HEADER *section=&view->sections[i];
        if (rva<section->VirtualAddress) continue;
        DWORD delta=rva-section->VirtualAddress;
        DWORD size=section->SizeOfRawData;
        DWORD file_offset=view->image_layout ? section->VirtualAddress : section->PointerToRawData;
        if (delta>=size) continue;
        if (size>MAXDWORD-section->VirtualAddress || length>size-delta ||
            file_offset>view->file_size || size>view->file_size-file_offset) return NULL;
        return view->file+file_offset+delta;
    }
    return NULL;
}

static const void *mui_directory_span(const struct mui_satellite *view, DWORD offset, DWORD size)
{
    return offset<=view->directory_size && size<=view->directory_size-offset ?
        view->directory+offset : NULL;
}

static BOOL mui_validate_directory(const struct mui_satellite *view, DWORD offset, UINT level, UINT *budget)
{
    const IMAGE_RESOURCE_DIRECTORY *dir=mui_directory_span(view,offset,sizeof(*dir));
    if (!dir || (offset&3)) return FALSE;
    UINT count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    if (count>*budget) return FALSE;
    *budget-=count;
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *entries=mui_directory_span(view,offset+sizeof(*dir),count*sizeof(*entries));
    if (!entries || (level==2 && dir->NumberOfNamedEntries)) return FALSE;
    for (UINT i=0;i<count;++i) {
        const IMAGE_RESOURCE_DIRECTORY_ENTRY *current=&entries[i];
        if (current->NameIsString!=(i<dir->NumberOfNamedEntries) || !!current->DataIsDirectory!=(level<2))
            return FALSE;
        if (current->NameIsString) {
            DWORD name=current->NameOffset;
            const WORD *length=mui_directory_span(view,name,sizeof(*length));
            if (!length || (name&1) ||
                !mui_directory_span(view,name+sizeof(*length),(DWORD)*length*sizeof(WCHAR))) return FALSE;
        }
        if (level<2) {
            if (!mui_validate_directory(view,current->OffsetToDirectory,level+1,budget)) return FALSE;
        } else {
            const IMAGE_RESOURCE_DATA_ENTRY *entry=mui_directory_span(view,current->OffsetToData,sizeof(*entry));
            if (!entry || (current->OffsetToData&3) || !mui_rva(view,entry->OffsetToData,entry->Size))
                return FALSE;
        }
    }
    return TRUE;
}

static BOOL parse_resource_file(struct mui_satellite *view, BOOL satellite)
{
    const DWORD length=view->file_size;
    if (length<sizeof(IMAGE_DOS_HEADER)) return FALSE;
    const IMAGE_DOS_HEADER *dos=(const void *)view->file;
    if (dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<(LONG)sizeof(*dos) || (dos->e_lfanew&3))
        return FALSE;
    const DWORD head=dos->e_lfanew, opt_len=sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER);
    if (head>length || length-head<opt_len) return FALSE;
    const IMAGE_NT_HEADERS *nt=(const void *)(view->file+head);
    if (nt->Signature!=IMAGE_NT_SIGNATURE) return FALSE;
    const DWORD opt=head+opt_len, size=nt->FileHeader.SizeOfOptionalHeader;
    if (size<sizeof(WORD) || size>length-opt) return FALSE;
    const IMAGE_DATA_DIRECTORY *resource;
    if (nt->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC && size>=sizeof(IMAGE_OPTIONAL_HEADER32)) {
        const IMAGE_OPTIONAL_HEADER32 *header=(const void *)&nt->OptionalHeader;
        if ((satellite && header->AddressOfEntryPoint) || header->NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_RESOURCE)
            return FALSE;
        resource=&header->DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
        if (resource->VirtualAddress<header->SizeOfHeaders) return FALSE;
    } else if (nt->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC && size>=sizeof(IMAGE_OPTIONAL_HEADER64)) {
        const IMAGE_OPTIONAL_HEADER64 *header=&nt->OptionalHeader;
        if ((satellite && header->AddressOfEntryPoint) || header->NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_RESOURCE)
            return FALSE;
        resource=&header->DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
        if (resource->VirtualAddress<header->SizeOfHeaders) return FALSE;
    } else return FALSE;
    const DWORD section_offset=opt+size;
    const UINT count=nt->FileHeader.NumberOfSections;
    if (!count || count>(length-section_offset)/sizeof(IMAGE_SECTION_HEADER) || !resource->VirtualAddress)
        return FALSE;
    view->sections=(const void *)(view->file+section_offset);
    view->section_count=count;
    view->directory=mui_rva(view,resource->VirtualAddress,resource->Size);
    view->directory_size=resource->Size;
    UINT budget=view->directory_size/sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY);
    return view->directory && mui_validate_directory(view,0,0,&budget);
}

static const struct mui_resource *mui_metadata(HMODULE module, const struct mui_satellite *view)
{
    LDR_RESOURCE_INFO info={(ULONG_PTR)mui_type,1,0};
    const void *found;
    if (find_entry(module,&info,3,&found,FALSE)) return NULL;
    const IMAGE_RESOURCE_DATA_ENTRY *entry=found;
    if (entry->Size<sizeof(struct mui_resource)) return NULL;
    const struct mui_resource *metadata=view ? mui_rva(view,entry->OffsetToData,entry->Size) :
                                                (const void *)((const BYTE *)module+entry->OffsetToData);
    return metadata && validate_mui_resource((struct mui_resource *)metadata,entry->Size) ? metadata : NULL;
}

static const WCHAR *mui_language(const struct mui_resource *metadata, BOOL fallback)
{
    DWORD offset=fallback ? metadata->fallback_lang_off : metadata->lang_off;
    DWORD bytes=fallback ? metadata->fallback_lang_size : metadata->lang_size;
    if (!bytes || (offset&1) || (bytes&1) || bytes>LOCALE_NAME_MAX_LENGTH*sizeof(WCHAR)) return NULL;
    const WCHAR *language=(const void *)((const BYTE *)metadata+offset);
    UINT count=bytes/sizeof(WCHAR);
    if (count<2 || language[count-1]) return NULL;
    for (UINT i=0;i<count-1;++i) {
        const WCHAR ch=language[i];
        if ((ch<L'a'||ch>L'z') && (ch<L'A'||ch>L'Z') && (ch<L'0'||ch>L'9') && ch!=L'-') return NULL;
    }
    return language;
}

static BOOL mui_same_checksums(const struct mui_resource *neutral, const struct mui_resource *satellite)
{
    for (UINT i=0;i<sizeof(neutral->checksum);++i) {
        if (neutral->checksum[i]!=satellite->checksum[i] ||
            neutral->service_checksum[i]!=satellite->service_checksum[i]) return FALSE;
    }
    return TRUE;
}

static BOOL mui_satellite_path(HMODULE module, const WCHAR *locale, WCHAR path[MAX_PATH])
{
    DWORD actual=GetModuleFileNameW(module,path,MAX_PATH);
    if (actual<3 || actual>=MAX_PATH || path[1]!=L':' || path[2]!=L'\\') return FALSE;
    DWORD base=actual;
    while (base && path[base-1]!=L'\\') --base;
    UINT chars=wide_length(locale);
    if (!chars || actual+chars+6>=MAX_PATH) return FALSE;
    for (DWORD i=actual+1;i>base;--i) path[i+chars]=path[i-1];
    for (UINT i=0;i<chars;++i) path[base+i]=locale[i];
    path[base+chars]=L'\\';
    WCHAR extension[]=L".mui";
    for (UINT i=0;i<ARRAY_SIZE(extension);++i) path[actual+chars+1+i]=extension[i];
    return TRUE;
}

static struct mui_satellite *mui_read_satellite(const WCHAR *path, const WCHAR *locale,
                                                const struct mui_resource *neutral, WCHAR *missing)
{
    enum { limit=4*1024*1024 };
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) {
        DWORD error=GetLastError();
        if (missing && !*missing && (error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND))
            memcpy(missing,path,(wide_length(path)+1)*sizeof(WCHAR));
        return NULL;
    }
    DWORD capacity=16384, total=0;
    struct mui_satellite *view=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*view)+capacity);
    BOOL complete=FALSE;
    while (view) {
        DWORD received=0;
        BYTE *bytes=(BYTE *)(view+1);
        if (!ReadFile(file,bytes+total,capacity-total,&received,NULL)) break;
        total+=received;
        if (total<capacity) { complete=TRUE; break; }
        if (capacity==limit) {
            BYTE extra;
            complete=ReadFile(file,&extra,1,&received,NULL) && !received;
            break;
        }
        struct mui_satellite *next=HeapReAlloc(GetProcessHeap(),0,view,sizeof(*view)+2*capacity);
        if (!next) break;
        view=next;
        capacity*=2;
    }
    CloseHandle(file);
    if (!view) return NULL;
    view->file=(BYTE *)(view+1);
    view->file_size=total;
    if (!complete || !parse_resource_file(view,TRUE)) {
        HeapFree(GetProcessHeap(),0,view);
        return NULL;
    }
    HMODULE tagged=(HMODULE)((ULONG_PTR)view->file|1);
    const struct mui_resource *metadata=mui_metadata(tagged,view);
    const WCHAR *language=metadata ? mui_language(metadata,FALSE) : NULL;
    if (!metadata || metadata->file_type!=0x12 || !language ||
        CompareStringOrdinal(locale,-1,language,-1,TRUE)!=CSTR_EQUAL || !mui_same_checksums(neutral,metadata)) {
        HeapFree(GetProcessHeap(),0,view);
        return NULL;
    }
    view->metadata=metadata;
    for (UINT i=0;(view->path[i]=path[i]);++i) {}
    return view;
}

static struct mui_satellite *mui_find_satellite(HMODULE module, const WCHAR *path,
                                                const struct mui_resource *neutral, const WCHAR *missing)
{
    struct mui_satellite *fallback=NULL;
    /* A DLL base can be reused after unload. Check the file and version too. */
    for (struct mui_satellite *view=mui_satellites;view;view=view->next) {
        if (view->owner!=module || !mui_same_checksums(neutral,view->metadata)) continue;
        if (CompareStringOrdinal(path,-1,view->path,-1,TRUE)==CSTR_EQUAL) return view;
        if (missing && !*missing && *view->fallback_for &&
            CompareStringOrdinal(path,-1,view->fallback_for,-1,TRUE)==CSTR_EQUAL) fallback=view;
    }
    return fallback;
}

static struct mui_satellite *mui_get_satellite(HMODULE module, const WCHAR *locale,
                                               const struct mui_resource *neutral, WCHAR *missing)
{
    WCHAR path[MAX_PATH];
    if (!mui_satellite_path(module,locale,path)) return NULL;
    EnterCriticalSection(&mui_lock);
    struct mui_satellite *loaded=NULL, *view=mui_find_satellite(module,path,neutral,missing);
    if (!view) {
        LeaveCriticalSection(&mui_lock);
        loaded=mui_read_satellite(path,locale,neutral,missing);
        if (!loaded) return NULL;
        loaded->owner=module;
        EnterCriticalSection(&mui_lock);
        view=mui_find_satellite(module,path,neutral,missing);
        if (!view) {
            view=loaded;
            loaded=NULL;
            view->next=mui_satellites;
            mui_satellites=view;
        }
    }
    /* Remember an absent preferred path only on a validated fallback.
     * Explicit language requests still probe the requested satellite. */
    if (missing && *missing)
        memcpy(view->fallback_for,missing,(wide_length(missing)+1)*sizeof(WCHAR));
    LeaveCriticalSection(&mui_lock);
    if (loaded) HeapFree(GetProcessHeap(),0,loaded);
    return view;
}

static const void *mui_find_resource(HMODULE module, const LDR_RESOURCE_INFO *info)
{
    if (!IS_INTRESOURCE(info->Type)) return NULL;
    if (info->Type!=(ULONG_PTR)RT_MENU && info->Type!=(ULONG_PTR)RT_DIALOG &&
        info->Type!=(ULONG_PTR)RT_STRING && info->Type!=(ULONG_PTR)RT_ACCELERATOR &&
        info->Type!=(ULONG_PTR)RT_MESSAGETABLE) return NULL;
    const struct mui_resource *neutral=mui_metadata(module,NULL);
    if (!neutral || neutral->file_type!=0x11) return NULL;
    WCHAR locale[LOCALE_NAME_MAX_LENGTH];
    const BOOL explicit_language=PRIMARYLANGID(info->Language)!=LANG_NEUTRAL;
    const BOOL named=kernelbase_mui_locale_name(info->Language,locale,ARRAY_SIZE(locale));
    const WCHAR *fallback=neutral->fallback_location==2 ? mui_language(neutral,TRUE) : NULL;
    WCHAR missing[MAX_PATH]={0};
    const WCHAR *paths[]={named ? locale : NULL,explicit_language ? NULL : fallback};
    for (UINT i=0;i<ARRAY_SIZE(paths);++i) {
        if (!paths[i] || (i && paths[0] &&
            CompareStringOrdinal(paths[0],-1,paths[i],-1,TRUE)==CSTR_EQUAL)) continue;
        const struct mui_satellite *view=mui_get_satellite(module,paths[i],neutral,
            paths[0] && paths[1] ? missing : NULL);
        if (!view) continue;
        /* Metadata already associates the fallback file with its locale. */
        LDR_RESOURCE_INFO query=*info;
        if (i || !explicit_language) query.Language=0;
        HMODULE tagged=(HMODULE)((ULONG_PTR)view->file|1);
        const void *entry=NULL;
        if (!find_entry(tagged,&query,3,&entry,FALSE)) return entry;
    }
    return NULL;
}

/* Wine's load_library_as_datafile uses a read-only file view with bit zero
 * set. Keep these mappings out of the executable loader and its import graph. */
static BOOL map_resource_image(struct mui_satellite *view)
{
    /* Wine's SEC_IMAGE path uses virtual section addresses. Reproduce
     * the layout without resolving imports or executing an entry point. */
    const IMAGE_DOS_HEADER *dos=(const void *)view->file;
    const IMAGE_NT_HEADERS *nt=(const void *)(view->file+dos->e_lfanew);
    const SIZE_T table=(const BYTE *)view->sections-view->file;
    /* SizeOfImage and SizeOfHeaders have identical offsets in PE32 and PE32+. */
    DWORD size=nt->OptionalHeader.SizeOfImage,headers=nt->OptionalHeader.SizeOfHeaders;
    if (headers<table+view->section_count*sizeof(IMAGE_SECTION_HEADER) ||
        headers>view->file_size || size<headers) return FALSE;
    DWORD end=headers;
    for (UINT i=0;i<view->section_count;i++) {
        const IMAGE_SECTION_HEADER *section=view->sections+i;
        DWORD start=section->VirtualAddress,raw=section->SizeOfRawData;
        if (start<end || start>size || raw>size-start || section->Misc.VirtualSize>size-start ||
            (raw && (section->PointerToRawData>view->file_size ||
                raw>view->file_size-section->PointerToRawData))) return FALSE;
        end=start+max(raw,section->Misc.VirtualSize);
    }
    BYTE *image=VirtualAlloc(NULL,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!image) return FALSE;
    memcpy(image,view->file,headers);
    for (UINT i=0;i<view->section_count;i++) {
        const IMAGE_SECTION_HEADER *section=view->sections+i;
        if (section->SizeOfRawData)
            memcpy(image+section->VirtualAddress,view->file+section->PointerToRawData,section->SizeOfRawData);
    }
    DWORD previous;
    if (!VirtualProtect(image,size,PAGE_READONLY,&previous)) {
        VirtualFree(image,0,MEM_RELEASE);
        return FALSE;
    }
    struct mui_satellite mapped={.file=image,.file_size=size,.image_layout=TRUE};
    if (!parse_resource_file(&mapped,FALSE)) {
        VirtualFree(image,0,MEM_RELEASE);
        return FALSE;
    }
    UnmapViewOfFile(view->file);
    *view=mapped;
    return TRUE;
}

static HMODULE datafile_handle(const struct mui_satellite *view)
{
    return (HMODULE)((ULONG_PTR)view->file|(view->image_layout ? 2 : 1));
}

static HMODULE load_datafile(LPCWSTR name,BOOL image)
{
    HMODULE loaded;
    if (GetModuleHandleExW(0,name,&loaded)) return loaded;
    WCHAR path[MAX_PATH];
    DWORD length=SearchPathW(NULL,name,L".dll",ARRAY_SIZE(path),path,NULL);
    if (!length || length>=ARRAY_SIZE(path)) { SetLastError(ERROR_MOD_NOT_FOUND); return NULL; }
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    HANDLE mapping=NULL;
    if (GetFileSizeEx(file,&size) && size.QuadPart>0 && size.QuadPart<=MAXDWORD)
        mapping=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    CloseHandle(file);
    if (!mapping) return NULL;
    BYTE *bytes=MapViewOfFile(mapping,FILE_MAP_READ,0,0,0);
    CloseHandle(mapping);
    if (!bytes) return NULL;
    struct mui_satellite *view=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*view));
    if (!view) { UnmapViewOfFile(bytes); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    view->file=bytes;
    view->file_size=size.LowPart;
    if (!parse_resource_file(view,FALSE) || (image && !map_resource_image(view))) {
        UnmapViewOfFile(bytes);
        HeapFree(GetProcessHeap(),0,view);
        SetLastError(ERROR_BAD_EXE_FORMAT);
        return NULL;
    }
    EnterCriticalSection(&mui_lock);
    view->next=datafiles;
    datafiles=view;
    LeaveCriticalSection(&mui_lock);
    return datafile_handle(view);
}

static struct mui_satellite **datafile_slot(HMODULE module)
{
    struct mui_satellite **slot=&datafiles;
    while (*slot && datafile_handle(*slot)!=module) slot=&(*slot)->next;
    return slot;
}

static BOOL free_datafile(HMODULE module)
{
    EnterCriticalSection(&mui_lock);
    struct mui_satellite **slot=datafile_slot(module);
    struct mui_satellite *view=*slot;
    if (view) *slot=view->next;
    LeaveCriticalSection(&mui_lock);
    if (!view) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    BOOL result=view->image_layout ? VirtualFree(view->file,0,MEM_RELEASE) : UnmapViewOfFile(view->file);
    HeapFree(GetProcessHeap(),0,view);
    return result;
}

static NTSTATUS find_datafile_resource(HMODULE module,const LDR_RESOURCE_INFO *info,const void **entry)
{
    EnterCriticalSection(&mui_lock);
    struct mui_satellite *view=*datafile_slot(module);
    NTSTATUS status=view ? find_entry(view->image_layout ? (HMODULE)view->file : module,info,3,entry,FALSE) : STATUS_INVALID_HANDLE;
    LeaveCriticalSection(&mui_lock);
    return status;
}

static NTSTATUS mui_access_resource(HMODULE module, const IMAGE_RESOURCE_DATA_ENTRY *entry, void **data, ULONG *size)
{
    const ULONG_PTR address=(ULONG_PTR)entry;
    EnterCriticalSection(&mui_lock);
    BOOL tagged=(ULONG_PTR)module&3;
    NTSTATUS status=tagged ? STATUS_RESOURCE_DATA_NOT_FOUND : STATUS_NOT_FOUND;
    for (const struct mui_satellite *view=tagged ? *datafile_slot(module) : mui_satellites;
         view;view=tagged ? NULL : view->next) {
        const ULONG_PTR base=(ULONG_PTR)view->directory;
        if (view->directory_size<sizeof(*entry) || address<base ||
            address-base>view->directory_size-sizeof(*entry)) continue;
        status=STATUS_RESOURCE_DATA_NOT_FOUND;
        const void *bytes=(tagged || module==view->owner) ? mui_rva(view,entry->OffsetToData,entry->Size) : NULL;
        if (bytes) {
            if (data) *data=(void *)bytes;
            if (size) *size=entry->Size;
            status=STATUS_SUCCESS;
        }
        break;
    }
    LeaveCriticalSection(&mui_lock);
    return status;
}
