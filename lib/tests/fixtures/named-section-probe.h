static void check_named_section(void)
{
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
