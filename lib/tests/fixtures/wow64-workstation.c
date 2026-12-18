#include <windows.h>
#include <lm.h>

NET_API_STATUS WINAPI NetapipBufferAllocate(DWORD, LPVOID *);

void start(void)
{
    WCHAR server[MAX_COMPUTERNAME_LENGTH + 3] = L"\\\\";
    DWORD count = MAX_COMPUTERNAME_LENGTH + 1;
    OSVERSIONINFOW os;
    os.dwOSVersionInfoSize = sizeof(os);
    if (!GetComputerNameW(server + 2, &count) || !count || !GetVersionExW(&os)) ExitProcess(1);

    for (DWORD level = 100; level <= 102; ++level)
    {
        LPBYTE buffer;
        DWORD size;
        if (NetWkstaGetInfo(level == 100 ? NULL : level == 101 ? server + 2 : server, level, &buffer))
            ExitProcess(2);
        PWKSTA_INFO_102 info = (PWKSTA_INFO_102)buffer;
        if (NetApiBufferSize(buffer, &size) || size < sizeof(WKSTA_INFO_100) ||
            info->wki102_platform_id != PLATFORM_ID_NT ||
            info->wki102_ver_major != os.dwMajorVersion || info->wki102_ver_minor != os.dwMinorVersion ||
            lstrcmpiW(info->wki102_computername, server + 2) || !*info->wki102_langroup) ExitProcess(3);
        if (level >= 101 && (!info->wki102_lanroot || (LPBYTE)info->wki102_lanroot < buffer ||
            (LPBYTE)info->wki102_lanroot >= buffer + size)) ExitProcess(4);
        if (level == 102 && info->wki102_logged_on_users < 1) ExitProcess(5);
        if (NetApiBufferFree(buffer)) ExitProcess(6);
    }

    LPBYTE buffer = (LPBYTE)1;
    if (NetWkstaGetInfo(NULL, 100, NULL) != ERROR_INVALID_PARAMETER ||
        NetWkstaGetInfo(NULL, 0, &buffer) != ERROR_INVALID_LEVEL || buffer ||
        NetWkstaGetInfo(L"\\\\remote.invalid", 100, &buffer) != ERROR_BAD_NETPATH || buffer) ExitProcess(7);

    LPVOID data;
    DWORD size;
    if (NetApiBufferAllocate(8, NULL) != ERROR_INVALID_PARAMETER ||
        NetApiBufferSize(NULL, &size) != ERROR_INVALID_PARAMETER ||
        NetapipBufferAllocate(8, &data) || !data) ExitProcess(8);
    *(DWORD *)data = 42;
    if (NetApiBufferReallocate(data, 1024, &data) || NetApiBufferSize(data, &size) || size < 1024 ||
        *(DWORD *)data != 42 || NetApiBufferReallocate(data, 0, &data) || data) ExitProcess(9);
    ExitProcess(42);
}
