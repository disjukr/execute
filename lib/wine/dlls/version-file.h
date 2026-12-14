/* PE resource lookup for the raw-file path in Wine's version APIs. */
struct version_resource_directory {
    HANDLE file;
    ULONGLONG offset;
    DWORD size;
};

static BOOL version_read_file(HANDLE file,ULONGLONG offset,DWORD size,void *output)
{
    LARGE_INTEGER position={.QuadPart=offset};
    DWORD count=0;
    return SetFilePointerEx(file,position,NULL,FILE_BEGIN) &&
        ReadFile(file,output,size,&count,NULL) && count==size;
}

static BOOL version_resource_entry(const struct version_resource_directory *root,
                                   DWORD offset,int id,BOOL is_directory,DWORD *child)
{
    IMAGE_RESOURCE_DIRECTORY header;
    IMAGE_RESOURCE_DIRECTORY_ENTRY entry;
    if (offset>root->size || root->size-offset<sizeof(header) ||
        !version_read_file(root->file,root->offset+offset,sizeof(header),&header)) return FALSE;
    offset+=sizeof(header);
    unsigned count=header.NumberOfNamedEntries+header.NumberOfIdEntries;
    if (!count || count>(root->size-offset)/sizeof(entry)) return FALSE;
    unsigned low=id<0 ? 0 : header.NumberOfNamedEntries;
    unsigned high=id<0 ? 1 : count;
    while (low<high) {
        unsigned index=low+(high-low)/2;
        if (!version_read_file(root->file,root->offset+offset+index*sizeof(entry),sizeof(entry),&entry))
            return FALSE;
        if (id>=0 && entry.Id!=id) {
            if (entry.Id<id) low=index+1;
            else high=index;
            continue;
        }
        if (entry.DataIsDirectory!=is_directory || entry.OffsetToDirectory>root->size ||
            root->size-entry.OffsetToDirectory<sizeof(IMAGE_RESOURCE_DATA_ENTRY)) return FALSE;
        *child=entry.OffsetToDirectory;
        return TRUE;
    }
    return FALSE;
}

static BOOL version_raw_offset(const IMAGE_SECTION_HEADER *sections,unsigned count,
                               DWORD rva,DWORD size,ULONGLONG file_size,ULONGLONG *offset)
{
    for (unsigned i=0;i<count;++i) {
        if (rva<sections[i].VirtualAddress) continue;
        DWORD delta=rva-sections[i].VirtualAddress;
        if (delta>sections[i].SizeOfRawData || size>sections[i].SizeOfRawData-delta) continue;
        *offset=(ULONGLONG)sections[i].PointerToRawData+delta;
        return *offset<=file_size && size<=file_size-*offset;
    }
    return FALSE;
}

static BOOL version_find_resource(HANDLE file,DWORD flags,ULONGLONG *offset,DWORD *size)
{
    LARGE_INTEGER length;
    IMAGE_DOS_HEADER dos;
    struct { DWORD signature; IMAGE_FILE_HEADER file; } nt;
    union { IMAGE_OPTIONAL_HEADER32 pe32; IMAGE_OPTIONAL_HEADER64 pe64; WORD magic; } optional;
    const unsigned directory=IMAGE_DIRECTORY_ENTRY_RESOURCE;
    IMAGE_DATA_DIRECTORY resources;

    if (!GetFileSizeEx(file,&length) || length.QuadPart<(LONGLONG)sizeof(dos) ||
        !version_read_file(file,0,sizeof(dos),&dos) || dos.e_magic!=IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew<(LONG)sizeof(dos) || !version_read_file(file,dos.e_lfanew,sizeof(nt),&nt) ||
        nt.signature!=IMAGE_NT_SIGNATURE || !nt.file.NumberOfSections) return FALSE;
    const ULONGLONG file_size=length.QuadPart;
    const ULONGLONG optional_offset=(ULONGLONG)dos.e_lfanew+sizeof(nt);
    if (nt.file.SizeOfOptionalHeader<sizeof(optional.magic) ||
        !version_read_file(file,optional_offset,sizeof(optional.magic),&optional.magic)) return FALSE;

    switch (optional.magic) {
    case IMAGE_NT_OPTIONAL_HDR32_MAGIC: {
        DWORD required=FIELD_OFFSET(IMAGE_OPTIONAL_HEADER32,DataDirectory[directory+1]);
        if (nt.file.SizeOfOptionalHeader<required ||
            !version_read_file(file,optional_offset,required,&optional.pe32) ||
            optional.pe32.NumberOfRvaAndSizes<=directory) return FALSE;
        resources=optional.pe32.DataDirectory[directory];
        break;
    }
    case IMAGE_NT_OPTIONAL_HDR64_MAGIC: {
        DWORD required=FIELD_OFFSET(IMAGE_OPTIONAL_HEADER64,DataDirectory[directory+1]);
        if (nt.file.SizeOfOptionalHeader<required ||
            !version_read_file(file,optional_offset,required,&optional.pe64) ||
            optional.pe64.NumberOfRvaAndSizes<=directory) return FALSE;
        resources=optional.pe64.DataDirectory[directory];
        break;
    }
    default: return FALSE;
    }
    if (!resources.VirtualAddress || resources.Size<sizeof(IMAGE_RESOURCE_DIRECTORY)) return FALSE;
    const ULONGLONG section_offset=optional_offset+nt.file.SizeOfOptionalHeader;
    const DWORD table_size=nt.file.NumberOfSections*sizeof(IMAGE_SECTION_HEADER);
    if (section_offset>file_size || table_size>file_size-section_offset) return FALSE;
    IMAGE_SECTION_HEADER *sections=HeapAlloc(GetProcessHeap(),0,table_size);
    if (!sections) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    struct version_resource_directory root={.file=file,.size=resources.Size};
    DWORD type,name,lang;
    BOOL found=FALSE;
    if (!version_read_file(file,section_offset,table_size,sections) ||
        !version_raw_offset(sections,nt.file.NumberOfSections,resources.VirtualAddress,resources.Size,file_size,&root.offset) ||
        !version_resource_entry(&root,0,(ULONG_PTR)VS_FILE_INFO,TRUE,&type) ||
        !version_resource_entry(&root,type,VS_VERSION_INFO,TRUE,&name)) goto done;

    const WORD english=MAKELANGID(LANG_ENGLISH,SUBLANG_DEFAULT);
    const WORD preferred=GetUserDefaultUILanguage();
    if (!((flags&FILE_VER_GET_LOCALISED) &&
          (version_resource_entry(&root,name,0,FALSE,&lang) ||
           version_resource_entry(&root,name,preferred,FALSE,&lang) ||
           version_resource_entry(&root,name,MAKELANGID(PRIMARYLANGID(preferred),SUBLANG_NEUTRAL),FALSE,&lang))) &&
        !version_resource_entry(&root,name,english,FALSE,&lang) &&
        !version_resource_entry(&root,name,-1,FALSE,&lang)) goto done;
    IMAGE_RESOURCE_DATA_ENTRY data;
    if (!version_read_file(file,root.offset+lang,sizeof(data),&data) || data.Size<3*sizeof(WORD) ||
        !version_raw_offset(sections,nt.file.NumberOfSections,data.OffsetToData,data.Size,file_size,offset)) goto done;
    *size=data.Size;
    found=TRUE;
done:
    HeapFree(GetProcessHeap(),0,sections);
    return found;
}

static HANDLE version_open_file(LPCWSTR name)
{
    if (!name || !*name) {
        SetLastError(name ? ERROR_BAD_PATHNAME : ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    const DWORD share=FILE_SHARE_READ|FILE_SHARE_WRITE;
    HANDLE file=CreateFileW(name,GENERIC_READ,share,NULL,OPEN_EXISTING,0,NULL);
    if (file!=INVALID_HANDLE_VALUE) return file;
    DWORD error=GetLastError();
    if (error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND) return file;
    /* Wine first tries the resource-image loader. The guest can use the
     * canonical filename of a loaded image without loading executable code. */
    HMODULE module=GetModuleHandleW(name);
    WCHAR path[MAX_PATH];
    DWORD chars=module ? GetModuleFileNameW(module,path,ARRAYSIZE(path)) : 0;
    if (chars && chars<ARRAYSIZE(path))
        return CreateFileW(path,GENERIC_READ,share,NULL,OPEN_EXISTING,0,NULL);
    SetLastError(error);
    return INVALID_HANDLE_VALUE;
}

DWORD WINAPI GetFileVersionInfoSizeExW(DWORD flags,LPCWSTR name,DWORD *legacy)
{
    if (legacy) *legacy=0;
    HANDLE file=version_open_file(name);
    if (file==INVALID_HANDLE_VALUE) return 0;
    DWORD size;
    ULONGLONG offset;
    BOOL found=version_find_resource(file,flags,&offset,&size);
    CloseHandle(file);
    if (!found || size>(MAXDWORD-4)/2) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0;
    }
    SetLastError(ERROR_SUCCESS);
    /* Wine reserves two copies plus the FE2X marker for ANSI conversion. */
    return size*2+4;
}

/* Read one resource directory for both filename- and handle-based calls.
 * Handle callers own the LocalAlloc block, including the space needed for
 * Wine's VerQueryValueA string conversions. */
static BOOL version_load(HANDLE file,DWORD flags,DWORD size,void *output,void **allocated,DWORD *capacity)
{
    static const BYTE signature[]={'F','E','2','X'};
    DWORD length;
    ULONGLONG offset;
    WORD root_length;
    if (!version_find_resource(file,flags,&offset,&length) ||
        !version_read_file(file,offset,sizeof(root_length),&root_length) ||
        root_length<3*sizeof(WORD) || root_length>length || length>(MAXDWORD-4)/2) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return FALSE;
    }
    if (allocated) {
        size=length*2+4;
        output=LocalAlloc(LPTR,size);
        if (!output) return FALSE;
    }
    if (size && !version_read_file(file,offset,min(size,length),output)) {
        if (allocated) LocalFree(output);
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return FALSE;
    }
    if (size>=root_length+sizeof(signature))
        for (unsigned i=0;i<sizeof(signature);++i) ((BYTE *)output)[root_length+i]=signature[i];
    if (allocated) {
        *allocated=output;
        *capacity=size;
    }
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

BOOL WINAPI GetFileVersionInfoByHandle(DWORD flags,HANDLE file,void **data,DWORD *size)
{
    LARGE_INTEGER zero={0},saved;
    if (!data || !size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *data=NULL;
    *size=0;
    if (!SetFilePointerEx(file,zero,&saved,FILE_CURRENT)) return FALSE;
    BOOL ok=version_load(file,flags,0,NULL,data,size);
    DWORD error=GetLastError();
    if (!SetFilePointerEx(file,saved,NULL,FILE_BEGIN) && ok) {
        error=GetLastError();
        LocalFree(*data);
        *data=NULL;
        *size=0;
        ok=FALSE;
    }
    SetLastError(error);
    return ok;
}

BOOL WINAPI GetFileVersionInfoExW(DWORD flags,LPCWSTR name,DWORD legacy,DWORD size,void *output)
{
    if (!output) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
    HANDLE file=version_open_file(name);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    BOOL ok=version_load(file,flags,size,output,NULL,NULL);
    DWORD error=GetLastError();
    CloseHandle(file);
    SetLastError(error);
    return ok;
}

DWORD WINAPI GetFileVersionInfoSizeW(LPCWSTR name,DWORD *legacy)
{
    return GetFileVersionInfoSizeExW(FILE_VER_GET_LOCALISED,name,legacy);
}

BOOL WINAPI GetFileVersionInfoW(LPCWSTR name,DWORD legacy,DWORD size,void *output)
{
    return GetFileVersionInfoExW(FILE_VER_GET_LOCALISED,name,legacy,size,output);
}
