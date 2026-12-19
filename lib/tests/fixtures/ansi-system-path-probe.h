static BOOL ansi_system_path_equal(const char *a,const char *b)
{
    for (;;++a,++b) {
        char left=*a,right=*b;
        if (left>='A' && left<='Z') left+='a'-'A';
        if (right>='A' && right<='Z') right+='a'-'A';
        if (left!=right) return FALSE;
        if (!left) return TRUE;
    }
}

static void check_ansi_system_paths(void)
{
    HMODULE k32=GetModuleHandleW(L"kernel32.dll");
    HMODULE kbase=GetModuleHandleW(L"kernelbase.dll");
    UINT (WINAPI *sysdir)(char *,UINT)=(void *)GetProcAddress(k32,"GetSystemDirectoryA");
    UINT (WINAPI *wowdir)(char *,UINT,WORD)=(void *)GetProcAddress(kbase,"GetSystemWow64Directory2A");
    DWORD (WINAPI *module_name)(HANDLE,HMODULE,char *,DWORD)=(void *)GetProcAddress(k32,"K32GetModuleFileNameExA");
    if (!sysdir || !wowdir || !module_name) ExitProcess(551);

    char path[MAX_PATH],expected[MAX_PATH],small[4]={'?','?','?','?'};
    const UINT needed=sysdir(NULL,0);
    if (!needed || sysdir(small,sizeof(small))!=needed || small[0]!='?' ||
        sysdir(path,ARRAYSIZE(path))!=needed-1 ||
        !ansi_system_path_equal(path,"C:\\windows\\system32")) ExitProcess(552);
    if (wowdir(path,ARRAYSIZE(path),1)!=needed-1 ||
        !ansi_system_path_equal(path,"C:\\windows\\system32") ||
        wowdir(path,ARRAYSIZE(path),IMAGE_FILE_MACHINE_I386)!=needed-1 ||
        !ansi_system_path_equal(path,"C:\\windows\\syswow64")) ExitProcess(553);
    if (wowdir(path,ARRAYSIZE(path),IMAGE_FILE_MACHINE_AMD64) || GetLastError()!=ERROR_BAD_ARGUMENTS)
        ExitProcess(554);
    UINT (WINAPI *wow_w)(WCHAR *,UINT,WORD)=(void *)GetProcAddress(kbase,"GetSystemWow64Directory2W");
    UINT (WINAPI *wow_default)(WCHAR *,UINT)=(void *)GetProcAddress(k32,"GetSystemWow64DirectoryW");
    WCHAR wide[MAX_PATH];
    wide[0]='!';
    if (!wow_w || !wow_default || wow_w(NULL,0,IMAGE_FILE_MACHINE_I386)!=needed ||
        wow_w(wide,needed-1,IMAGE_FILE_MACHINE_I386)!=needed || wide[0]!='!' ||
        wow_default(wide,needed)!=needed-1 || lstrcmpiW(wide,L"C:\\windows\\syswow64") ||
        wow_w(wide,needed,1)!=needed-1 || lstrcmpiW(wide,L"C:\\windows\\system32") ||
        wow_w(wide,needed,IMAGE_FILE_MACHINE_AMD64) || GetLastError()!=ERROR_BAD_ARGUMENTS)
        ExitProcess(560);

    DWORD length=module_name(GetCurrentProcess(),NULL,expected,ARRAYSIZE(expected));
    if (!length || module_name(NULL,NULL,path,ARRAYSIZE(path)) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(555);
    HANDLE real=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    if (!real || module_name(real,NULL,path,ARRAYSIZE(path))!=length ||
        !ansi_system_path_equal(path,expected)) ExitProcess(556);
    if (module_name(real,NULL,small,sizeof(small))!=sizeof(small) || small[3]) ExitProcess(557);
    CloseHandle(real);
    real=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    if (!real || module_name(real,NULL,path,ARRAYSIZE(path)) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(558);
    DWORD capacity=ARRAYSIZE(path);
    path[0]='!';
    if (QueryFullProcessImageNameA(real,0,path,&capacity) || GetLastError()!=ERROR_ACCESS_DENIED ||
        path[0]!='!' || capacity!=ARRAYSIZE(path)) ExitProcess(690);
    CloseHandle(real);
}
