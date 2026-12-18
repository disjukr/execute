#include <windows.h>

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
    if (!set_w || !set_a || !set_w(L"C:\\Apps\\Lib") || !set_a("") || !set_w(NULL) ||
        !GetCurrentDirectoryW(MAX_PATH,path) || lstrcmpiW(path,L"C:\\Apps")) ExitProcess(199);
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

void start(void)
{
    check_directories();
    check_profile();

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
