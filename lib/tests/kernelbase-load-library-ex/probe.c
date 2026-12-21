#define UNICODE
#include <windows.h>
#include <ntstatus.h>

__declspec(dllimport) NTSTATUS WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);

#define SENTINEL 0x6ca8f00du
typedef unsigned (* probe_fn)(void);

static void prev(void)
{
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_OBJECT_NAME_NOT_FOUND);
    SetLastError(SENTINEL);
}

static BOOL deny(LPCWSTR name,HANDLE file,DWORD flags,DWORD error,NTSTATUS status)
{
    prev();
    return !LoadLibraryExW(name,file,flags) && GetLastError() == error && RtlGetLastNtStatus() == status;
}

static BOOL path_is(HMODULE module,LPCWSTR expected)
{
    WCHAR path[MAX_PATH];
    if (!GetModuleFileNameW(module,path,ARRAYSIZE(path))) return FALSE;
    for (unsigned i=0;i<ARRAYSIZE(path);++i)
    {
        WCHAR a=path[i],b=expected[i];
        if (a>=L'A' && a<=L'Z') a+=L'a'-L'A';
        if (b>=L'A' && b<=L'Z') b+=L'a'-L'A';
        if (a!=b) return FALSE;
        if (!a) return TRUE;
    }
    return FALSE;
}

static unsigned observe(HMODULE module,const char *name)
{
    probe_fn fn=(probe_fn)GetProcAddress(module,name);
    return fn ? fn() : 0;
}

static void test_legacy_dll_directory(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *set_dir)(LPCSTR)=(void *)GetProcAddress(kernel,"SetDllDirectoryA");
    BOOL (WINAPI *power)(LPSYSTEM_POWER_STATUS)=(void *)GetProcAddress(kernel,"GetSystemPowerStatus");
    ATOM (WINAPI *atom_a)(LPCSTR)=(void *)GetProcAddress(kernel,"GlobalAddAtomA");
    SYSTEM_POWER_STATUS state;
    if (!set_dir || !power || !atom_a || !power(&state) ||
        state.ACLineStatus!=255 || state.BatteryFlag!=255 || state.BatteryLifePercent!=255 ||
        state.SystemStatusFlag!=0 || state.BatteryLifeTime!=MAXDWORD ||
        state.BatteryFullLifeTime!=MAXDWORD) ExitProcess(31);
    ATOM atom=atom_a("Guest-DXGI-Atom");
    if (!atom || atom!=GlobalFindAtomW(L"GUEST-DXGI-ATOM") ||
        GlobalDeleteAtom(atom) || atom_a((const char *)(ULONG_PTR)7)!=7) ExitProcess(32);
    if (!set_dir("") ||
        !deny(L"legacy-cwd.dll",NULL,0,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND)) ExitProcess(33);
    if (!set_dir("..\\user") ||
        !path_is(LoadLibraryExW(L"legacy-normal.dll",NULL,0),L"D:\\user\\legacy-normal.dll") ||
        !path_is(LoadLibraryExW(L"legacy-search.dll",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS),L"D:\\user\\legacy-search.dll") ||
        !path_is(LoadLibraryExW(L"legacy-both.dll",NULL,0),L"C:\\Fixture\\legacy-both.dll")) ExitProcess(34);

    if (!set_dir("D:\\user")) ExitProcess(35);
    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION process={0};
    WCHAR command[]=L"child";
    DWORD result;
    if (!CreateProcessW(L"C:\\Fixture\\probe.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process))
        ExitProcess(0x10000 | GetLastError());
    DWORD wait=WaitForSingleObject(process.hProcess,10000);
    if (wait!=WAIT_OBJECT_0) ExitProcess(0x20000 | (wait & 0xffff));
    if (!GetExitCodeProcess(process.hProcess,&result)) ExitProcess(0x30000 | GetLastError());
    if (result!=42) ExitProcess(0x40000 | (result & 0xffff));
    if (!CloseHandle(process.hThread) || !CloseHandle(process.hProcess)) ExitProcess(35);
    if (!set_dir(NULL) ||
        !path_is(LoadLibraryExW(L"legacy-cwd.dll",NULL,0),L"D:\\Working\\legacy-cwd.dll")) ExitProcess(36);
}

static void test_restricted_directories(void)
{
    if (SetDefaultDllDirectories(0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(51);
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_USER_DIRS|LOAD_LIBRARY_SEARCH_SYSTEM32))
        ExitProcess(52);
    if (LoadLibraryExW(L"cwd-only.dll",NULL,0) || GetLastError()!=ERROR_MOD_NOT_FOUND ||
        LoadLibraryExW(L"useronly.dll",NULL,0) || GetLastError()!=ERROR_MOD_NOT_FOUND) ExitProcess(53);
    if (!path_is(LoadLibraryExW(L"useronly.dll",NULL,LOAD_LIBRARY_SEARCH_APPLICATION_DIR),
                 L"C:\\Fixture\\useronly.dll")) ExitProcess(54);

    DLL_DIRECTORY_COOKIE entry=AddDllDirectory(L"D:\\Working");
    if (!entry || !path_is(LoadLibraryExW(L"added.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS),
                           L"D:\\Working\\added.dll") ||
        !path_is(LoadLibraryExW(L"shared.dll",NULL,0),L"D:\\Working\\shared.dll") ||
        !RemoveDllDirectory(entry)) ExitProcess(55);
    if (LoadLibraryExW(L"cwd-only.dll",NULL,0) || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(56);

    HMODULE dll=LoadLibraryExW(L"D:\\Altered\\altered.dll",NULL,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll || observe(dll,"Observe")!=10490) ExitProcess(57);
    if (!path_is(LoadLibraryExW(L"variant.dll",NULL,0),L"C:\\Windows\\System32\\variant.dll") ||
        !path_is(GetModuleHandleW(L"support.dll"),L"C:\\Windows\\System32\\support.dll")) ExitProcess(58);
}

void Start(void)
{
    const WCHAR *command=GetCommandLineW();
    if (command[0]==L'c' && command[1]==L'h') {
        ExitProcess(path_is(LoadLibraryExW(L"legacy-child.dll",NULL,0),
                            L"D:\\user\\legacy-child.dll") ? 42 : 37);
    }
    if (command[0]==L'X') {
        test_legacy_dll_directory();
        test_restricted_directories();
        ExitProcess(42);
    }
    if (!deny(NULL,NULL,0,ERROR_INVALID_PARAMETER,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"variant.dll",(HANDLE)1,0,ERROR_INVALID_PARAMETER,STATUS_OBJECT_NAME_NOT_FOUND))
        ExitProcess(1);
    if (!deny(L"variant.dll",NULL,DONT_RESOLVE_DLL_REFERENCES,ERROR_NOT_SUPPORTED,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"variant.dll",NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR,
             ERROR_INVALID_PARAMETER,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"variant.dll",NULL,0x80000000u,ERROR_NOT_SUPPORTED,STATUS_OBJECT_NAME_NOT_FOUND))
        ExitProcess(2);
    WCHAR longName[MAX_PATH+1];
    for (unsigned i=0;i<MAX_PATH;++i) longName[i]=L'z';
    longName[MAX_PATH]=0;
    if (!deny(longName,NULL,0,ERROR_FILENAME_EXCED_RANGE,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"   ",NULL,0,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND))
        ExitProcess(3);

    HMODULE resource=LoadLibraryExW(L"datafile.dll",NULL,LOAD_LIBRARY_AS_DATAFILE);
    if (!resource || !((ULONG_PTR)resource&1))
        ExitProcess(21);
    if (GetModuleHandleW(L"datafile.dll") || GetModuleHandleW(L"support.dll") ||
        GetProcAddress(resource,"Observe"))
        ExitProcess(22);
    HRSRC entry=FindResourceW(resource,MAKEINTRESOURCEW(101),RT_RCDATA);
    if (!entry || SizeofResource(resource,entry)!=6) ExitProcess(23);
    if (FindResourceW(resource,MAKEINTRESOURCEW(102),RT_RCDATA)) ExitProcess(24);
    HGLOBAL loaded=LoadResource(resource,entry);
    const WORD *data=loaded ? LockResource(loaded) : NULL;
    if (!data || data[0]!=0x1234 || data[1]!=0xabcd || data[2]!=0x5678)
        ExitProcess(25);
    if (!FreeLibrary(resource) || GetModuleHandleW(L"datafile.dll")) ExitProcess(26);
    resource=LoadLibraryExW(L"C:\\Fixture\\datafile.dll",NULL,
        LOAD_LIBRARY_AS_IMAGE_RESOURCE|LOAD_LIBRARY_AS_DATAFILE|LOAD_WITH_ALTERED_SEARCH_PATH);
    if (((ULONG_PTR)resource&3)!=2 || GetModuleHandleW(L"datafile.dll") ||
        GetModuleHandleW(L"support.dll")) ExitProcess(27);
    entry=FindResourceW(resource,MAKEINTRESOURCEW(101),RT_RCDATA);
    if (!entry || SizeofResource(resource,entry)!=6) ExitProcess(28);
    data=LockResource(LoadResource(resource,entry));
    if (!data || data[0]!=0x1234 || data[2]!=0x5678 ||
        (const BYTE *)data!=(const BYTE *)resource-2+((IMAGE_RESOURCE_DATA_ENTRY *)entry)->OffsetToData)
        ExitProcess(29);
    if (!FreeLibrary(resource) || FreeLibrary(resource) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(30);

    if (!deny(L"Altered\\altered.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH,
              ERROR_NOT_SUPPORTED,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"D:Altered\\altered.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH,
              ERROR_NOT_SUPPORTED,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"variant.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH|LOAD_LIBRARY_SEARCH_SYSTEM32,
              ERROR_INVALID_PARAMETER,STATUS_OBJECT_NAME_NOT_FOUND) ||
        !deny(L"D:\\Altered\\altered.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH|LOAD_LIBRARY_SEARCH_SYSTEM32,
              ERROR_INVALID_PARAMETER,STATUS_OBJECT_NAME_NOT_FOUND)) ExitProcess(43);
    if (GetModuleHandleW(L"altered-support.dll")) ExitProcess(44);
    prev();
    /* The first load determines the spelling recorded by GetModuleFileName.
     * Win32 resolves dot components here even with an extended drive prefix. */
    const WCHAR extended[]=L"\\\\?\\D:\\Altered\\altered.dll";
    HMODULE altered=LoadLibraryExW(L"\\\\?\\D:\\Other\\..\\Altered\\.\\altered.dll",NULL,
                                   LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!altered || GetLastError()!=SENTINEL || RtlGetLastNtStatus()!=STATUS_OBJECT_NAME_NOT_FOUND ||
        !path_is(altered,extended) || observe(altered,"Observe")!=10490)
        ExitProcess(45);
    if (GetModuleHandleW(extended)!=altered || GetModuleHandleW(L"D:\\Altered\\altered.dll")!=altered ||
        LoadLibraryExW(extended,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR)!=altered ||
        LoadLibraryW(L"D:\\Altered\\altered.dll")!=altered || !path_is(altered,extended))
        ExitProcess(46);

    prev();
    HMODULE app=LoadLibraryExW(L"Variant   ",NULL,LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!app || GetLastError()!=SENTINEL || RtlGetLastNtStatus()!=STATUS_OBJECT_NAME_NOT_FOUND ||
        !path_is(app,L"C:\\Fixture\\variant.dll") || observe(app,"Observe")!=10110)
        ExitProcess(4);
    if (LoadLibraryExW(L"variant.dll",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)!=app ||
        LoadLibraryExW(L"C:\\Fixture\\variant.dll",NULL,0)!=app ||
        LoadLibraryExW(L"\\\\?\\C:\\Fixture\\variant.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH)!=app ||
        !path_is(app,L"C:\\Fixture\\variant.dll") ||
        LoadLibraryExW(L"variant.dll ",NULL,0)!=app || observe(app,"Observe")!=10110) ExitProcess(5);
    HMODULE apphelper=LoadLibraryExW(L"support.dll",NULL,0);
    if (!apphelper || !path_is(apphelper,L"C:\\Fixture\\support.dll") ||
        observe(apphelper,"HelperValue")!=10) ExitProcess(6);

    prev();
    HMODULE sys=LoadLibraryExW(L"C:\\Windows\\System32\\VARIANT.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!sys || app==sys || GetLastError()!=SENTINEL || RtlGetLastNtStatus()!=STATUS_OBJECT_NAME_NOT_FOUND ||
        !path_is(sys,L"C:\\Windows\\System32\\variant.dll") || observe(sys,"Observe")!=10220)
        ExitProcess(7);
    if (LoadLibraryExW(L"variant.dll ",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32)!=sys ||
        observe(sys,"Observe")!=10220) ExitProcess(8);
    HMODULE syshelper=LoadLibraryExW(L"support.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!syshelper || apphelper==syshelper || !path_is(syshelper,L"C:\\Windows\\System32\\support.dll") ||
        observe(syshelper,"HelperValue")!=20) ExitProcess(9);
    if (LoadLibraryExW(L"C:\\Fixture\\variant.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32)!=app ||
        LoadLibraryExW(L"C:\\Windows\\System32\\variant.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32)!=sys ||
        LoadLibraryExW(L"\\\\?\\C:\\Windows\\System32\\support.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32)!=syshelper ||
        !deny(L"subdir\\variant.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32,ERROR_NOT_SUPPORTED,STATUS_NOT_SUPPORTED))
        ExitProcess(10);

    HMODULE only=LoadLibraryExW(L"useronly.dll",NULL,0);
    if (!only || !path_is(only,L"C:\\Fixture\\useronly.dll") || observe(only,"HelperValue")!=50)
        ExitProcess(11);
    if (!deny(L"useronly.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND) ||
        !deny(L"does-not-exist.dll",NULL,0,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND))
        ExitProcess(12);
    // System32's root is present, but its dependency exists only in the app
    // directory and is already loaded. Restricted binding must still fail.
    if (!deny(L"broken.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND))
        ExitProcess(13);
    if (observe(only,"HelperValue")!=50 || observe(sys,"Observe")!=10220 || observe(app,"Observe")!=10110)
        ExitProcess(14);
    if (!deny(L"cwd-only.dll",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND))
        ExitProcess(15);
    if (AddDllDirectory(L"relative") || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(17);
    DLL_DIRECTORY_COOKIE first=AddDllDirectory(L"D:\\Working");
    DLL_DIRECTORY_COOKIE second=AddDllDirectory(L"D:\\Working");
    if (!first || !second || first==second || !RemoveDllDirectory(first) ||
        RemoveDllDirectory(first) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(18);
    if (observe(LoadLibraryExW(L"added.dll",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS),"HelperValue")!=50 ||
        !RemoveDllDirectory(second)) ExitProcess(19);
    if (!deny(L"cwd-only.dll",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS,ERROR_MOD_NOT_FOUND,STATUS_DLL_NOT_FOUND))
        ExitProcess(20);
    if (observe(LoadLibraryExW(L"cwd-only.dll",NULL,0),"HelperValue")!=50) ExitProcess(16);
    ExitProcess(42);
}
