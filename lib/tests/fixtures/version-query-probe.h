#include <winver.h>

static void check_native_version(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *get)(OSVERSIONINFOEXW *)=(void *)required(ntdll,"RtlGetVersion");
    LONG (WINAPI *verify)(const OSVERSIONINFOEXW *,DWORD,ULONGLONG)=
        (void *)required(ntdll,"RtlVerifyVersionInfo");
    OSVERSIONINFOEXW native;
    native.dwOSVersionInfoSize=sizeof(native);
    if (get(&native) || native.dwOSVersionInfoSize!=sizeof(native) ||
        native.dwMajorVersion!=10 || native.dwMinorVersion || native.dwBuildNumber!=19045 ||
        native.dwPlatformId!=VER_PLATFORM_WIN32_NT || native.szCSDVersion[0] ||
        native.wServicePackMajor || native.wServicePackMinor ||
        native.wSuiteMask!=VER_SUITE_SINGLEUSERTS || native.wProductType!=VER_NT_WORKSTATION)
        ExitProcess(530);
    void (WINAPI *numbers)(DWORD *,DWORD *,DWORD *)=(void *)required(ntdll,"RtlGetNtVersionNumbers");
    DWORD major=0,minor=~0u,build=0;
    SetLastError(531);
    numbers(NULL,NULL,NULL);
    numbers(&major,&minor,NULL);
    numbers(NULL,NULL,&build);
    if (GetLastError()!=531 || major!=native.dwMajorVersion || minor!=native.dwMinorVersion ||
        build!=(0xf0000000u|native.dwBuildNumber)) ExitProcess(1776);
    const BYTE *peb=(const BYTE *)(ULONG_PTR)__readgsqword(0x60);
    const DWORD *version=(const DWORD *)(peb+0x118);
    if (version[0]!=native.dwMajorVersion || version[1]!=native.dwMinorVersion ||
        LOWORD(version[2])!=native.dwBuildNumber || version[3]!=native.dwPlatformId)
        ExitProcess(1774);
    const PEB_LDR_DATA *loader=((const PEB *)peb)->Ldr;
    const LIST_ENTRY *first=loader->InMemoryOrderModuleList.Flink;
    if (CONTAINING_RECORD(first,LDR_DATA_TABLE_ENTRY,InMemoryOrderLinks)->DllBase!=GetModuleHandleW(NULL) ||
        CONTAINING_RECORD(first->Flink,LDR_DATA_TABLE_ENTRY,InMemoryOrderLinks)->DllBase!=ntdll)
        ExitProcess(1775);
    OSVERSIONINFOEXW base;
    base.dwOSVersionInfoSize=sizeof(OSVERSIONINFOW);
    base.wServicePackMajor=0x1234;
    if (get(&base) || base.dwOSVersionInfoSize!=sizeof(OSVERSIONINFOW) ||
        base.dwBuildNumber!=native.dwBuildNumber || base.wServicePackMajor!=0x1234)
        ExitProcess(531);
    ULONGLONG condition=VerSetConditionMask(0,VER_MAJORVERSION,VER_EQUAL);
    condition=VerSetConditionMask(condition,VER_BUILDNUMBER,VER_GREATER_EQUAL);
    if (verify(&native,VER_MAJORVERSION|VER_BUILDNUMBER,condition) ||
        verify(&native,0,condition)!=(LONG)0xc000000d) ExitProcess(532);
    ++native.dwBuildNumber;
    if (verify(&native,VER_MAJORVERSION|VER_BUILDNUMBER,condition)!=(LONG)0xc0000059)
        ExitProcess(533);
}

static void check_version_query(void)
{
    check_native_version();
    HMODULE version = LoadLibraryW(L"version.dll");
    if (!version) ExitProcess(110);
    BOOL (WINAPI *query)(LPCVOID, LPCWSTR, LPVOID *, PUINT) = (void *)required(version, "VerQueryValueW");
    BOOL (WINAPI *query_a)(LPCVOID, LPCSTR, LPVOID *, PUINT) = (void *)required(version, "VerQueryValueA");
    DWORD (WINAPI *version_size)(LPCWSTR,DWORD *)=(void *)required(version,"GetFileVersionInfoSizeW");
    BOOL (WINAPI *read_version)(LPCWSTR,DWORD,DWORD,void *)=(void *)required(version,"GetFileVersionInfoW");
    DWORD buffer[128],bytes=version_size(L"kernel32.dll",NULL);
    VS_FIXEDFILEINFO *fixed;
    WORD *translation;
    UINT n;
    if (!bytes || bytes>sizeof(buffer) || !read_version(L"kernel32.dll",0,bytes,buffer) ||
        !query(buffer,L"\\",(void **)&fixed,&n) || n!=sizeof(*fixed) ||
        fixed->dwSignature!=VS_FFI_SIGNATURE || fixed->dwFileVersionMS!=(10u<<16) ||
        HIWORD(fixed->dwFileVersionLS)!=19045 ||
        !query(buffer,L"\\VarFileInfo\\Translation",(void **)&translation,&n) ||
        n!=4 || translation[1]!=1200 || version_size(L"D:\\missing\\kernel32.dll",NULL))
        ExitProcess(534);
    enum { root_size = 92, item_size = 26, resource_size = root_size + item_size };
    static union {
        DWORD align;
        USHORT words[resource_size + 2];
    } resource = {.words = {
        resource_size, sizeof(VS_FIXEDFILEINFO), 0,
        'V','S','_','V','E','R','S','I','O','N','_','I','N','F','O',0,0,
        0x04bd, 0xfeef, 0, 1, 9, 1,
        [root_size/2] = item_size, 3, 1, 'S','a','m','p','l','e',0, 'O','K',0,
    }};

    void *value;
    UINT length;
    if (!query(resource.words, L"\\", &value, &length) ||
        length != sizeof(VS_FIXEDFILEINFO) ||
        ((VS_FIXEDFILEINFO *)value)->dwSignature != VS_FFI_SIGNATURE ||
        ((VS_FIXEDFILEINFO *)value)->dwFileVersionMS != 0x00010009)
        ExitProcess(111);
    if (!query(resource.words, L"\\sAmPlE", &value, &length) ||
        length != 3 || ((WCHAR *)value)[0] != L'O' || ((WCHAR *)value)[2])
        ExitProcess(112);
    if (!query_a(resource.words, "\\sample", &value, &length) ||
        length != 3 || ((char *)value)[1] != 'K' || ((char *)value)[2])
        ExitProcess(113);
    if (query(resource.words, L"\\missing", &value, &length) ||
        length || GetLastError() != ERROR_RESOURCE_TYPE_NOT_FOUND)
        ExitProcess(114);
}
