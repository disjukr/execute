#define COBJMACROS
#include <windows.h>
#include <objidl.h>
#include <tlhelp32.h>
#include <shellscalingapi.h>

static void check_toolhelp(void)
{
    DWORD pid=GetCurrentProcessId(),tid=GetCurrentThreadId();
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPALL,0);
    if (snap==INVALID_HANDLE_VALUE) ExitProcess(230);
    PROCESSENTRY32W process;
    process.dwSize=sizeof(process)-1;
    if (Process32FirstW(snap,&process) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(231);
    process.dwSize=sizeof(process);
    BOOL found=Process32FirstW(snap,&process);
    while (found && process.th32ProcessID!=pid) found=Process32NextW(snap,&process);
    if (!found || !process.cntThreads || lstrcmpiW(process.szExeFile,L"wow64-profile.exe")) ExitProcess(232);
    PROCESSENTRY32 ansi;
    ansi.dwSize=sizeof(ansi);
    found=Process32First(snap,&ansi);
    while (found && ansi.th32ProcessID!=pid) found=Process32Next(snap,&ansi);
    if (!found || !ansi.szExeFile[0] || ansi.cntThreads!=process.cntThreads) ExitProcess(233);
    THREADENTRY32 thread;
    thread.dwSize=sizeof(thread);
    found=Thread32First(snap,&thread);
    while (found && thread.th32ThreadID!=tid) found=Thread32Next(snap,&thread);
    if (!found || thread.th32OwnerProcessID!=pid) ExitProcess(234);
    WCHAR path[MAX_PATH];
    MODULEENTRY32W module;
    module.dwSize=sizeof(module);
    if (!Module32FirstW(snap,&module) || module.th32ProcessID!=pid ||
        module.hModule!=GetModuleHandleW(NULL) || (HMODULE)module.modBaseAddr!=module.hModule ||
        !module.modBaseSize || lstrcmpiW(module.szModule,L"wow64-profile.exe") ||
        !GetModuleFileNameW(NULL,path,MAX_PATH) || lstrcmpiW(module.szExePath,path)) ExitProcess(235);
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    found=FALSE;
    while (Module32NextW(snap,&module))
        if (module.hModule==kernel && !lstrcmpiW(module.szModule,L"kernel32.dll")) found=TRUE;
    if (!found || GetLastError()!=ERROR_NO_MORE_FILES) ExitProcess(236);
    MODULEENTRY32 narrow;
    narrow.dwSize=sizeof(narrow);
    if (!Module32First(snap,&narrow) || narrow.hModule!=GetModuleHandleW(NULL) ||
        !narrow.szModule[0] || !narrow.szExePath[0] || !Module32Next(snap,&narrow)) ExitProcess(237);
    HEAPLIST32 heap;
    heap.dwSize=sizeof(heap);
    found=Heap32ListFirst(snap,&heap);
    while (found && heap.th32HeapID!=(ULONG_PTR)GetProcessHeap()) found=Heap32ListNext(snap,&heap);
    if (!found || heap.th32ProcessID!=pid || !(heap.dwFlags&HF32_DEFAULT)) ExitProcess(238);
    HEAPENTRY32 block;
    block.dwSize=sizeof(block);
    if (!Heap32First(&block,pid,heap.th32HeapID) || !block.dwAddress ||
        block.th32HeapID!=heap.th32HeapID || block.th32ProcessID!=pid) ExitProcess(240);
    ULONG_PTR first=block.dwAddress;
    if (!Heap32Next(&block) || block.dwAddress==first) ExitProcess(241);
    if (!CloseHandle(snap) || CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,pid+1)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_PARTIAL_COPY) ExitProcess(239);
}

static BOOL has_file(LPCWSTR path,DWORD size)
{
    if (GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return FALSE;
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return FALSE;
    DWORD n=GetFileSize(f,NULL);
    CloseHandle(f);
    return n==size;
}

static DWORD WINAPI redirected_thread(void *arg)
{
    return has_file(L"C:\\Windows\\System32\\only32.dat",3);
}

static void check_redirection(void)
{
    static const WCHAR wow[]=L"C:\\Windows\\System32\\only32.dat";
    static const WCHAR native[]=L"C:\\Windows\\System32\\only64.dat";
    WCHAR system[MAX_PATH];
    if (!GetSystemDirectoryW(system,MAX_PATH) || lstrcmpiW(system,L"C:\\Windows\\System32") ||
        !has_file(wow,3) || has_file(native,4) ||
        !has_file(L"C:\\Windows\\Sysnative\\only64.dat",4)) ExitProcess(220);
    if (GetPrivateProfileIntW(L"test",L"value",0,L"C:\\Windows\\System32\\probe.ini")!=32 ||
        GetPrivateProfileIntW(L"test",L"value",0,L"C:\\Windows\\Sysnative\\probe.ini")!=64)
        ExitProcess(221);
    if (!SetCurrentDirectoryW(L"C:\\Windows\\System32") || !has_file(L"only32.dat",3) ||
        !SetCurrentDirectoryW(L"C:\\Apps")) ExitProcess(222);
    void *old,*nested;
    if (!Wow64DisableWow64FsRedirection(&old) || !Wow64DisableWow64FsRedirection(&nested) ||
        !Wow64RevertWow64FsRedirection(nested) || !has_file(native,4) || has_file(wow,3) ||
        !has_file(L"C:\\Windows\\Sysnative\\only64.dat",4)) ExitProcess(223);
    DWORD code;
    HANDLE thread=CreateThread(NULL,0,redirected_thread,NULL,0,NULL);
    if (!thread || WaitForSingleObject(thread,10000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || code!=1 || !CloseHandle(thread) || !has_file(native,4))
        ExitProcess(224);
    if (!Wow64RevertWow64FsRedirection(old) || !has_file(wow,3) ||
        !Wow64EnableWow64FsRedirection(FALSE) || !has_file(native,4) ||
        !Wow64EnableWow64FsRedirection(TRUE) || !has_file(wow,3)) ExitProcess(225);
    if (!MoveFileW(wow,L"C:\\Windows\\System32\\moved.dat") ||
        !has_file(L"C:\\Windows\\SysWOW64\\moved.dat",3) ||
        has_file(L"C:\\Windows\\Sysnative\\moved.dat",3) ||
        !DeleteFileW(L"C:\\Windows\\System32\\moved.dat") ||
        has_file(L"C:\\Windows\\SysWOW64\\moved.dat",3)) ExitProcess(226);
}

static void check_profile(void)
{
    static const WCHAR path[]=L"C:\\Apps\\prefs.ini";
    static const char ansi[]="C:\\Apps\\prefs.ini";
    WCHAR buffer[8];
    if (!WritePrivateProfileStringW(L"test",L"count",L"0x2a",path)) ExitProcess(1000+GetLastError());
    if (GetPrivateProfileIntA("TEST","count",1,ansi)!=42) ExitProcess(192);
    if (!WritePrivateProfileStringA("test","size","11",ansi)) ExitProcess(193);
    if (GetPrivateProfileStringW(L"test",L"size",NULL,buffer,8,path)!=2 ||
        buffer[0]!='1' || buffer[1]!='1' || buffer[2]) ExitProcess(194);
    if (!WritePrivateProfileStringW(L"test",L"count",NULL,path) ||
        GetPrivateProfileIntW(L"test",L"count",7,path)!=7 ||
        !WritePrivateProfileStringA("test",NULL,NULL,ansi)) ExitProcess(195);
}

static void check_directories(void)
{
    WCHAR path[MAX_PATH];
    if (!SetCurrentDirectoryW(L"C:\\") || !SetCurrentDirectoryA("Apps") ||
        !GetCurrentDirectoryW(MAX_PATH,path) || lstrcmpiW(path,L"c:\\apps")) ExitProcess(196);
    if (SetCurrentDirectoryW(L"Gpu-A.dat") || GetLastError()!=ERROR_DIRECTORY ||
        !GetCurrentDirectoryW(MAX_PATH,path) || lstrcmpiW(path,L"C:\\Apps")) ExitProcess(197);
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *set_w)(LPCWSTR)=(void *)GetProcAddress(kernel,"SetDllDirectoryW");
    BOOL (WINAPI *set_a)(LPCSTR)=(void *)GetProcAddress(kernel,"SetDllDirectoryA");
    DWORD (WINAPI *get_w)(DWORD,LPWSTR)=(void *)GetProcAddress(kernel,"GetDllDirectoryW");
    DWORD (WINAPI *get_a)(DWORD,LPSTR)=(void *)GetProcAddress(kernel,"GetDllDirectoryA");
    char narrow[MAX_PATH];
    if (!set_w || !set_a || !get_w || !get_a || !set_w(L"C:\\Apps\\Lib") ||
        get_w(0,NULL)!=12 || get_a(0,NULL)!=12 ||
        get_w(11,path)!=12 || path[0] || get_w(12,path)!=11 || lstrcmpiW(path,L"C:\\Apps\\Lib") ||
        get_a(12,narrow)!=11 || narrow[0]!='C' || narrow[10]!='b' || narrow[11] ||
        !set_a("") || get_w(MAX_PATH,path)!=0 || path[0] || !set_w(NULL) ||
        !GetCurrentDirectoryW(MAX_PATH,path) || lstrcmpiW(path,L"C:\\Apps")) ExitProcess(199);
    static WCHAR name[300]=L"C:\\";
    char long_path[300];
    for (int i=3;i<290;i++) name[i]=i%20 ? L'a' : L'\\';
    if (!set_w(name) || get_a(0,NULL)!=291 || get_a(291,long_path)!=290 ||
        long_path[289]!='a' || long_path[290] || !set_w(L"C:\\자료") ||
        get_w(MAX_PATH,path)!=5 || lstrcmpiW(path,L"C:\\자료") || !set_w(NULL)) ExitProcess(198);
    BOOL (WINAPI *volume_a)(LPCSTR,LPSTR,DWORD,DWORD *,DWORD *,DWORD *,LPSTR,DWORD)=
        (void *)GetProcAddress(kernel,"GetVolumeInformationA");
    DWORD serial,component,serial_a,component_a;
    if (!volume_a || !GetVolumeInformationW(L"C:\\",NULL,0,&serial,&component,NULL,NULL,0) ||
        !volume_a("C:\\",NULL,0,&serial_a,&component_a,NULL,NULL,0) ||
        serial!=serial_a || component!=component_a) ExitProcess(200);
    HANDLE file=CreateFileW(L"Gpu-A.dat",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    FILE_STANDARD_INFO standard;
    FILE_BASIC_INFO basic;
    FILE_ID_INFO id;
    BY_HANDLE_FILE_INFORMATION legacy;
    if (!GetFileInformationByHandleEx(file,FileBasicInfo,&basic,sizeof(basic)) ||
        !GetFileInformationByHandleEx(file,FileStandardInfo,&standard,sizeof(standard)) ||
        standard.EndOfFile.QuadPart!=3 || standard.Directory || (basic.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        !GetFileInformationByHandle(file,&legacy) || !GetFileInformationByHandleEx(file,FileIdInfo,&id,sizeof(id)) ||
        legacy.dwVolumeSerialNumber!=id.VolumeSerialNumber ||
        *(DWORD *)id.FileId.Identifier!=legacy.nFileIndexLow ||
        GetFileInformationByHandleEx(file,FileStandardInfo,&standard,sizeof(standard)-1) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(205);
    if (file==INVALID_HANDLE_VALUE || GetFileSize(file,NULL)!=3 ||
        !LockFile(file,1,0,1,0) || !UnlockFile(file,1,0,1,0) || !CloseHandle(file)) ExitProcess(198);
    file=CreateFileW(L"fileinfo.tmp",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    FILE_END_OF_FILE_INFO end;
    end.EndOfFile.QuadPart=37;
    if (file==INVALID_HANDLE_VALUE || !SetFileInformationByHandle(file,FileEndOfFileInfo,&end,sizeof(end)) ||
        !GetFileInformationByHandleEx(file,FileStandardInfo,&standard,sizeof(standard)) ||
        standard.EndOfFile.QuadPart!=37 || !CloseHandle(file) || !DeleteFileW(L"fileinfo.tmp")) ExitProcess(206);
}

static void check_shell(void)
{
    HMODULE core=LoadLibraryW(L"shcore.dll"),user=GetModuleHandleW(L"user32.dll");
    HMONITOR (WINAPI *monitor)(POINT,DWORD)=(void *)GetProcAddress(user,"MonitorFromPoint");
    UINT (WINAPI *system_dpi)(void)=(void *)GetProcAddress(user,"GetDpiForSystem");
    HRESULT (WINAPI *dpi)(HMONITOR,UINT,UINT *,UINT *)=(void *)GetProcAddress(core,"GetDpiForMonitor");
    HRESULT (WINAPI *scale_for_monitor)(HMONITOR,DEVICE_SCALE_FACTOR *)=
        (void *)GetProcAddress(core,"GetScaleFactorForMonitor");
    IStream *(WINAPI *memory)(const BYTE *,UINT)=(void *)GetProcAddress(core,"SHCreateMemStream");
    if (!monitor || !system_dpi || !dpi || !scale_for_monitor || !memory) ExitProcess(210);
    UINT x=0,y=0;
    HMONITOR primary=monitor((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
    DEVICE_SCALE_FACTOR scale=SCALE_200_PERCENT;
    if (dpi(primary,0,&x,&y)!=S_OK || !x || x!=y || x!=system_dpi()) ExitProcess(211);
    if (scale_for_monitor(primary,&scale)!=S_OK || scale!=(x*100+48)/96 ||
        scale_for_monitor(primary,NULL)!=E_POINTER) ExitProcess(214);
    scale=SCALE_200_PERCENT;
    if (SUCCEEDED(scale_for_monitor(NULL,&scale)) || scale!=SCALE_100_PERCENT) ExitProcess(215);
    const BYTE initial[]={53,92,14};
    IStream *stream=memory(initial,sizeof(initial));
    STATSTG stat;
    BYTE bytes[2];
    ULONG n;
    if (!stream || IStream_Stat(stream,&stat,STATFLAG_NONAME)!=S_OK || stat.cbSize.QuadPart!=3 ||
        IStream_Read(stream,bytes,sizeof(bytes),&n)!=S_OK || n!=2 || bytes[0]!=53 || bytes[1]!=92 ||
        IStream_Release(stream)) ExitProcess(212);
    WCHAR buf[32],*end=NULL;
    long (__cdecl *parse)(LPCWSTR,WCHAR **,int)=(void *)GetProcAddress(GetModuleHandleW(L"msvcrt.dll"),"wcstol");
    if (!parse || !SetEnvironmentVariableW(L"TEST_NUMBER",L"-0x2a") ||
        ExpandEnvironmentStringsW(L"%TEST_NUMBER%!",buf,32)!=7 || parse(buf,&end,0)!=-42 ||
        end!=buf+5 || *end!='!' || !SetEnvironmentVariableW(L"TEST_NUMBER",NULL)) ExitProcess(213);
}

void start(void)
{
    check_shell();
    check_directories();
    check_profile();
    check_redirection();
    check_toolhelp();

    if (AddDllDirectory(L"relative") || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetDefaultDllDirectories(0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(201);
    DLL_DIRECTORY_COOKIE first=AddDllDirectory(L"C:\\Apps"), second=AddDllDirectory(L"C:\\Apps");
    if (!first || !second || first==second || !RemoveDllDirectory(first) ||
        RemoveDllDirectory(first) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_USER_DIRS|LOAD_LIBRARY_SEARCH_SYSTEM32) ||
        !RemoveDllDirectory(second)) ExitProcess(202);
    if (LoadLibraryExW(L"relative.dll",NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(203);
    ExitProcess(42);
}
