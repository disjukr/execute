static void check_known_dll_section(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *open)(HANDLE *,ACCESS_MASK,OBJECT_ATTRIBUTES *)=
        (void *)GetProcAddress(nt,"ZwOpenSection");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,SIZE_T,SIZE_T *)=
        (void *)GetProcAddress(nt,"NtQuerySection");
    WCHAR path[]=L"\\KnownDlls\\ntdll.dll";
    UNICODE_STRING name={.Buffer=path,.Length=sizeof(path)-2,.MaximumLength=sizeof(path)};
    OBJECT_ATTRIBUTES attr={.Length=sizeof(attr),.ObjectName=&name};
    HANDLE first,second;
    const DWORD access=SECTION_QUERY|SECTION_MAP_READ;
    if (!open || !query || open(&first,access,&attr)) ExitProcess(460);
    path[11]='N';
    if (open(&second,access,&attr)!=(LONG)0xc0000034) ExitProcess(461);
    path[1]='k';
    if (open(&second,access,&attr)!=(LONG)0xc000003a) ExitProcess(462);
    attr.Attributes=OBJ_CASE_INSENSITIVE;
    if (open(&second,access,&attr) || first==second) ExitProcess(463);
    struct { void *base; ULONG flags; LARGE_INTEGER size; } info;
    SIZE_T length=0;
    const IMAGE_NT_HEADERS *headers=(void *)((BYTE *)nt+((IMAGE_DOS_HEADER *)nt)->e_lfanew);
    if (query(second,0,&info,sizeof(info),&length) || length!=sizeof(info) || info.base ||
        info.flags!=(SEC_FILE|SEC_IMAGE) || info.size.QuadPart!=headers->OptionalHeader.SizeOfImage)
        ExitProcess(464);
    BYTE *view=MapViewOfFile(first,FILE_MAP_READ,0,0,0);
    MEMORY_BASIC_INFORMATION region;
    if (!view || view==(BYTE *)nt || !CloseHandle(first) || !CloseHandle(second) ||
        !VirtualQuery(view,&region,sizeof(region)) || region.Type!=MEM_IMAGE ||
        region.Protect!=PAGE_READONLY || *(WORD *)view!=IMAGE_DOS_SIGNATURE ||
        !UnmapViewOfFile(view)) ExitProcess(465);
    path[11]='x';
    if (open(&first,access,&attr)!=(LONG)0xc0000034) ExitProcess(466);
}

static void check_named_section(void)
{
    check_known_dll_section();
    static const WCHAR name[]=L"ExecuteGuestNamedSection";
    static const WCHAR local[]=L"Local\\ExecuteGuestNamedSection";
    HANDLE first=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,4096,local);
    if (!first || GetLastError()!=ERROR_SUCCESS) ExitProcess(455);
    HANDLE second=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    HANDLE collision=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,8192,name);
    if (!second || second==first || !collision || collision==first ||
        GetLastError()!=ERROR_ALREADY_EXISTS) ExitProcess(456);
    static const WCHAR absolute[]=L"\\BaseNamedObjects\\executeguestnamedsection";
    struct section_string { USHORT length, capacity; const WCHAR *text; } nt_name={
        sizeof(absolute)-sizeof(WCHAR), sizeof(absolute), absolute
    };
    struct section_attributes {
        ULONG size;
        HANDLE root;
        struct section_string *name;
        ULONG flags;
        void *security, *qos;
    } attributes={sizeof(attributes),NULL,&nt_name,0x40,NULL,NULL};
    LONG (WINAPI *nt_open)(HANDLE *,ACCESS_MASK,void *)=(void *)GetProcAddress(
        LoadLibraryW(L"ntdll.dll"),"NtOpenSection");
    HANDLE native;
    if (!nt_open || nt_open(&native,FILE_MAP_READ,&attributes) || !native || !CloseHandle(native))
        ExitProcess(456);

    HANDLE process=GetCurrentProcess(), writable=NULL, readable=NULL;
    if (!DuplicateHandle(process,first,process,&writable,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !DuplicateHandle(process,second,process,&readable,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        writable==first || readable==second || !CloseHandle(first) || !CloseHandle(second))
        ExitProcess(454);
    DWORD *write_view=MapViewOfFile(writable,FILE_MAP_WRITE,0,0,0);
    const DWORD *read_view=MapViewOfFile(readable,FILE_MAP_READ,0,0,0);
    if (!write_view || !read_view || MapViewOfFile(readable,FILE_MAP_WRITE,0,0,0) ||
        GetLastError()!=ERROR_ACCESS_DENIED || MapViewOfFile(collision,FILE_MAP_READ,0,0,8192))
        ExitProcess(457);
    *write_view=0x8795adca;
    if (*read_view!=0x8795adca || !CloseHandle(writable) || !CloseHandle(readable) ||
        !CloseHandle(collision) || OpenFileMappingW(FILE_MAP_READ,FALSE,name) ||
        GetLastError()!=ERROR_FILE_NOT_FOUND || *read_view!=0x8795adca)
        ExitProcess(458);

    HANDLE fresh=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READONLY,0,4096,name);
    HANDLE fresh_write=OpenFileMappingW(FILE_MAP_WRITE,FALSE,name);
    const DWORD *fresh_view=fresh ? MapViewOfFile(fresh,FILE_MAP_READ,0,0,0) : NULL;
    if (!fresh_write || !fresh_view || *fresh_view || *write_view!=0x8795adca ||
        MapViewOfFile(fresh_write,FILE_MAP_WRITE,0,0,0) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !UnmapViewOfFile(fresh_view) || !UnmapViewOfFile(read_view) || !UnmapViewOfFile(write_view) ||
        !CloseHandle(fresh_write) || !CloseHandle(fresh))
        ExitProcess(459);
}
