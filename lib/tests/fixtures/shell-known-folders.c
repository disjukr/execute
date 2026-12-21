#include <windows.h>
#include <shlobj.h>
#include <initguid.h>
#include <knownfolders.h>

typedef void (WINAPI *release_fn)(void *);
typedef unsigned (WINAPI *releases_fn)(void);
static release_fn release;
static releases_fn releases;
static unsigned count;

static BOOL same(const WCHAR *a, const WCHAR *b)
{
    do { if (*a != *b++) return FALSE; } while (*a++);
    return TRUE;
}

static void check(REFKNOWNFOLDERID folder, DWORD flags, HANDLE token,
                  HRESULT expect, const WCHAR *path, UINT failure)
{
    WCHAR *output = (WCHAR *)(UINT_PTR)1;
    HRESULT hr = SHGetKnownFolderPath(folder, flags, token, &output);
    if (hr != expect || (output != NULL) != SUCCEEDED(hr) || (path && !same(path,output)))
        ExitProcess(failure);
    if (output) {
        if (release) {
            release(output);
            if (releases() != ++count) ExitProcess(35);
        } else if (!HeapFree(GetProcessHeap(),0,output)) ExitProcess(36);
    }
}

void start(void)
{
    LPCWSTR command = GetCommandLineW();
    while (*command) ++command;
    const WCHAR mode = command[-1];
    /* The root gets a profile without a custom DLL search provider. The
     * child inherits its environment independently of package identity. */
    if (mode == L'6' || mode == L'7') {
        WCHAR value[MAX_PATH];
        if (!GetEnvironmentVariableW(L"USERPROFILE",value,MAX_PATH) ||
            !same(value,L"D:\\Profiles\\测试")) ExitProcess(60);
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA",value,MAX_PATH) ||
            !same(value,L"D:\\Profiles\\测试\\Cache")) ExitProcess(61);
    }
    if (mode == L'2') {
        HMODULE combase = LoadLibraryW(L"combase.dll");
        release = (release_fn)GetProcAddress(combase,"CoTaskMemFree");
        releases = (releases_fn)GetProcAddress(combase,"fixtureReleases");
        if (!release || !releases) ExitProcess(1);
    }

    const DWORD no_stat = KF_FLAG_DONT_VERIFY;
    check(&FOLDERID_Windows,no_stat,NULL,S_OK,L"C:\\windows",2);
    check(&FOLDERID_Fonts,no_stat,NULL,S_OK,L"C:\\windows\\Fonts",37);
    check(&FOLDERID_System,no_stat|KF_FLAG_DEFAULT_PATH|KF_FLAG_NOT_PARENT_RELATIVE,NULL,
          S_OK,L"C:\\windows\\System32",3);
    check(&FOLDERID_AppsFolder,no_stat,NULL,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),NULL,4);
    check(NULL,no_stat,NULL,E_INVALIDARG,NULL,5);
    check(&FOLDERID_Windows,KF_FLAG_NOT_PARENT_RELATIVE,NULL,E_INVALIDARG,NULL,6);
    check(&FOLDERID_Windows,0x80000000,NULL,E_INVALIDARG,NULL,7);
    check(&FOLDERID_Windows,KF_FLAG_CREATE|no_stat,NULL,E_NOTIMPL,NULL,8);
    check(&FOLDERID_Windows,no_stat,(HANDLE)(UINT_PTR)-1,E_NOTIMPL,NULL,9);
    if (SHGetKnownFolderPath(&FOLDERID_Windows,no_stat,NULL,NULL) != E_INVALIDARG) ExitProcess(10);
    const DWORD package = 0x00080000;
    if (mode == L'6') {
        check(&FOLDERID_LocalAppData,package,NULL,S_OK,L"D:\\PackageData\\测试\\LocalState",23);
        check(&FOLDERID_RoamingAppData,package|no_stat,NULL,S_OK,L"D:\\PackageData\\测试\\RoamingState",24);
        check(&FOLDERID_Windows,package|no_stat,NULL,E_NOTIMPL,NULL,25);
        check(&FOLDERID_LocalAppData,package|KF_FLAG_DEFAULT_PATH,NULL,E_NOTIMPL,NULL,26);
        check(&FOLDERID_LocalAppData,package|0x00010000,NULL,E_NOTIMPL,NULL,27);
        WCHAR args[] = L"C:\\shell-known-folders.exe 7";
        STARTUPINFOW startup = { .cb = sizeof(startup) };
        PROCESS_INFORMATION child;
        if (!CreateProcessW(NULL,args,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) ExitProcess(28);
        DWORD code;
        if (WaitForSingleObject(child.hProcess,INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.hProcess,&code) || code != 42) ExitProcess(29);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        ExitProcess(42);
    }
    check(&FOLDERID_LocalAppData,package,NULL,E_NOTIMPL,NULL,23);
    if (mode == L'7') {
        check(&FOLDERID_RoamingAppData,package|no_stat,NULL,E_NOTIMPL,NULL,24);
        ExitProcess(42);
    }

    if (mode == L'0') {
        check(&FOLDERID_Windows,0,NULL,E_NOTIMPL,NULL,11);
        check(&FOLDERID_Profile,no_stat,NULL,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),NULL,12);
    } else if (mode == L'3') {
        check(&FOLDERID_LocalAppData,no_stat,NULL,HRESULT_FROM_WIN32(ERROR_INVALID_DATA),NULL,13);
    } else {
        check(&FOLDERID_LocalAppData,0,NULL,S_OK,L"D:\\Profiles\\测试\\Cache",14);
        check(&FOLDERID_LocalAppData,no_stat|KF_FLAG_DEFAULT_PATH,NULL,S_OK,L"D:\\Profiles\\测试\\AppData\\Local",15);
        check(&FOLDERID_Documents,no_stat,NULL,S_OK,L"E:\\Docs",16);
        check(&FOLDERID_Documents,0,NULL,HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND),NULL,17);
        check(&FOLDERID_Downloads,no_stat,NULL,S_OK,L"C:\\Shared\\Inbox",18);
        check(&FOLDERID_Windows,0,NULL,S_OK,L"C:\\windows",19);
        check(&FOLDERID_Profile,no_stat,NULL,S_OK,L"D:\\Profiles\\测试",20);
        check(&FOLDERID_Pictures,no_stat,NULL,HRESULT_FROM_WIN32(ERROR_INVALID_DATA),NULL,21);
        check(&FOLDERID_Videos,no_stat,NULL,HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED),NULL,22);
    }
    ExitProcess(42);
}
