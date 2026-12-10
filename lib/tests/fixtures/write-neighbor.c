#include <windows.h>

static void save_command_line(void)
{
    const WCHAR *cmd = GetCommandLineW();
    DWORD len = 0, written;
    while (cmd[len]) ++len;
    HANDLE file = CreateFileW(L"command-line.dat", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    WriteFile(file, cmd, len * sizeof(*cmd), &written, NULL);
    CloseHandle(file);
}

static const char *update(void)
{
    HANDLE f = CreateFileW(L"save.dat", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return "Open failed";
    BOOL exists = GetLastError() == ERROR_ALREADY_EXISTS;
    DWORD count;
    BYTE data[4];
    if (exists) {
        if (!ReadFile(f, data, 4, &count, NULL) || count != 4 ||
            data[1] != 2 || data[2] != 3 || data[3] != 4) return "Unexpected saved data";
        if (data[0] == 9) {
            CloseHandle(f);
            return "Verified";
        }
        if (data[0] != 1 || !CloseHandle(f)) return "Unexpected saved data";
        f = CreateFileA("SAVE.DAT", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) return "Reopen failed";
        data[0] = 9;
        if (!WriteFile(f, data, 1, &count, NULL) || count != 1) return "Update failed";
    } else {
        data[0]=1; data[1]=2; data[2]=3; data[3]=4;
        if (!WriteFile(f, data, 2, &count, NULL) || count != 2 ||
            !WriteFile(f, data+2, 2, &count, NULL) || count != 2) return "Write failed";
    }
    if (!CloseHandle(f)) return "Close failed";
#ifdef _WIN64
    HMODULE kb = LoadLibraryW(L"kernelbase.dll");
    BOOL (WINAPI *mkdir_guest)(LPCWSTR,LPSECURITY_ATTRIBUTES) =
        kb ? (void *)GetProcAddress(kb,"CreateDirectoryW") : NULL;
    DWORD (WINAPI *attributes)(LPCWSTR) = kb ? (void *)GetProcAddress(kb, "GetFileAttributesW") : NULL;
    if (!attributes || attributes(L"save.dat") != FILE_ATTRIBUTE_NORMAL ||
        attributes(L"unwritten.dat") != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
        return "Attribute query failed";
    if (!mkdir_guest || (!mkdir_guest(L"Writer-cache",NULL) && GetLastError()!=ERROR_ALREADY_EXISTS))
        return "Create directory failed";
    if (attributes(L"writer-CACHE")!=FILE_ATTRIBUTE_DIRECTORY)
        return "Directory attributes failed";
    if (mkdir_guest(L"Writer-cache",NULL) || GetLastError()!=ERROR_ALREADY_EXISTS ||
        mkdir_guest(L"save.dat",NULL) || GetLastError()!=ERROR_ALREADY_EXISTS ||
        mkdir_guest(L"absent-parent\\child",NULL) || GetLastError()!=ERROR_PATH_NOT_FOUND)
        return "Create directory collision failed";
    BOOL (WINAPI *space)(LPCWSTR,PULARGE_INTEGER,PULARGE_INTEGER,PULARGE_INTEGER) =
        (void *)GetProcAddress(kb,"GetDiskFreeSpaceExW");
    ULARGE_INTEGER available,total,free_bytes;
    if (!space || !space(NULL,&available,&total,&free_bytes) || available.QuadPart!=0x100000001ULL ||
        total.QuadPart!=0x200000003ULL || free_bytes.QuadPart!=0x100000005ULL ||
        !space(L"Writer-cache",NULL,NULL,NULL) || space(L"unwritten.dat",NULL,&total,NULL) ||
        GetLastError()!=ERROR_PATH_NOT_FOUND || total.QuadPart!=0x200000003ULL)
        return "Disk space query failed";
    BOOL (WINAPI *extended)(LPCWSTR,GET_FILEEX_INFO_LEVELS,void *) =
        (void *)GetProcAddress(kb, "GetFileAttributesExW");
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!extended || !extended(L"save.dat",GetFileExInfoStandard,&info) ||
        info.dwFileAttributes!=FILE_ATTRIBUTE_NORMAL || info.nFileSizeHigh || info.nFileSizeLow!=4)
        return "File size query failed";
    BOOL (WINAPI *handle_info)(HANDLE,BY_HANDLE_FILE_INFORMATION *) =
        (void *)GetProcAddress(kb,"GetFileInformationByHandle");
    BOOL (WINAPI *remove_file)(LPCWSTR) = (void *)GetProcAddress(kb,"DeleteFileW");
    HANDLE (WINAPI *find_file)(LPCWSTR,WIN32_FIND_DATAW *) = (void *)GetProcAddress(kb,"FindFirstFileW");
    BOOL (WINAPI *find_next)(HANDLE,WIN32_FIND_DATAW *) = (void *)GetProcAddress(kb,"FindNextFileW");
    BOOL (WINAPI *find_close)(HANDLE) = (void *)GetProcAddress(kb,"FindClose");
    f=CreateFileW(L"kernel-file-probe.tmp",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    BY_HANDLE_FILE_INFORMATION metadata;
    if (!handle_info || !remove_file || f==INVALID_HANDLE_VALUE ||
        !WriteFile(f,data,4,&count,NULL) || count!=4 ||
        !handle_info(f,&metadata) || metadata.nFileSizeHigh || metadata.nFileSizeLow!=4 ||
        metadata.dwFileAttributes!=FILE_ATTRIBUTE_NORMAL || !metadata.nFileIndexLow ||
        remove_file(L"kernel-file-probe.tmp") || GetLastError()!=ERROR_SHARING_VIOLATION ||
        !CloseHandle(f)) return "Handle metadata failed";
    WIN32_FIND_DATAW found;
    HANDLE search=find_file ? find_file(L"kernel-file-probe.tmp",&found) : INVALID_HANDLE_VALUE;
    if (!find_next || !find_close || search==INVALID_HANDLE_VALUE || found.cFileName[0]!=L'k' ||
        found.nFileSizeHigh || found.nFileSizeLow!=4 || find_next(search,&found) ||
        GetLastError()!=ERROR_NO_MORE_FILES || !find_close(search) || find_close(search) ||
        GetLastError()!=ERROR_INVALID_HANDLE || !remove_file(L"kernel-file-probe.tmp") ||
        attributes(L"kernel-file-probe.tmp")!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND)
        return "Find and delete failed";
#endif
    return exists ? "Updated" : "Created";
}

static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd,msg,wp,lp);
}
void start(void)
{
    save_command_line();
    const char *title = update();
    WNDCLASSA cls = {.lpfnWndProc=procedure,.lpszClassName="Writer"};
    RegisterClassA(&cls);
    CreateWindowExA(0,cls.lpszClassName,title,WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                    0,0,320,180,NULL,NULL,NULL,NULL);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(0);
}
