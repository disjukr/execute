/* On Windows 11, SHELL32 ordinal #942 jumps to Windows.Storage's process
 * predicate. Its desktop Explorer role is mode 3. Read the same process
 * state when an in-guest provider is already loaded; Execute's browser
 * desktop owns no Explorer process, and this query never loads a DLL. */
__declspec(dllimport) IMAGE_NT_HEADERS *WINAPI RtlImageNtHeader(HMODULE);
__declspec(dllimport) void *WINAPI RtlFindExportedRoutineByName(void *,LPCSTR);

static BOOL shell_role_image_span(HMODULE module,const IMAGE_NT_HEADERS *nt,const void *address,
                                  SIZE_T size,DWORD rights)
{
    UINT_PTR value=(UINT_PTR)address, base=(UINT_PTR)module;
    if (value<base) return FALSE;
    UINT_PTR offset=value-base;
    if (offset>=nt->OptionalHeader.SizeOfImage || size>nt->OptionalHeader.SizeOfImage-offset)
        return FALSE;
    const IMAGE_SECTION_HEADER *section=IMAGE_FIRST_SECTION(nt);
    for (UINT i=0;i<nt->FileHeader.NumberOfSections;++i) {
        UINT_PTR start=section[i].VirtualAddress;
        SIZE_T span=max(section[i].Misc.VirtualSize,section[i].SizeOfRawData);
        if (offset<start || offset-start>=span || size>span-(offset-start)) continue;
        return (section[i].Characteristics&rights)==rights;
    }
    return FALSE;
}

BOOL WINAPI IsDesktopExplorerProcess(void)
{
    DWORD saved=GetLastError();
    BOOL result=FALSE;
    HMODULE storage=GetModuleHandleW(L"Windows.Storage.dll");
    if (storage) {
        const IMAGE_NT_HEADERS *nt=RtlImageNtHeader(storage);
        /* Direct PE lookup deliberately does not resolve module forwarders. */
        const void *function=RtlFindExportedRoutineByName(storage,"Global_WindowsStorage_esServerMode");
        if (nt && function && shell_role_image_span(storage,nt,function,1,IMAGE_SCN_MEM_EXECUTE)) {
            typedef const volatile LONG *(WINAPI *get_role)(void);
            const volatile LONG *role=((get_role)function)();
            if (role && !((UINT_PTR)role&(sizeof(*role)-1)) &&
                shell_role_image_span(storage,nt,(const void *)role,sizeof(*role),
                                      IMAGE_SCN_MEM_READ|IMAGE_SCN_MEM_WRITE))
                result=*role==3;
        }
    }
    RtlSetLastWin32Error(saved);
    return result;
}
