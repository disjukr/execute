#include <windows.h>

void start(void)
{
    if (GetCurrentProcess()!=(HANDLE)-1 || GetCurrentThread()!=(HANDLE)-2 ||
        !GetCurrentProcessId() || !GetCurrentThreadId() ||
        GetCurrentProcessId()!=__readfsdword(0x20) || GetCurrentThreadId()!=__readfsdword(0x24))
        ExitProcess(1);

    LARGE_INTEGER first,last,frequency;
    DWORD ticks=GetTickCount();
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart<=0 ||
        !QueryPerformanceCounter(&first)) ExitProcess(2);
    Sleep(1);
    if (SleepEx(0,FALSE) || !QueryPerformanceCounter(&last) || last.QuadPart<=first.QuadPart ||
        (DWORD)(GetTickCount()-ticks)>INT_MAX) ExitProcess(3);

    SYSTEMTIME utc,local,time;
    FILETIME now,converted,again,local_time;
    GetSystemTime(&utc);
    GetLocalTime(&local);
    GetSystemTimeAsFileTime(&now);
    FILETIME precise;
    GetSystemTimePreciseAsFileTime(&precise);
    BOOLEAN (WINAPI *shutdown)(void)=(void *)GetProcAddress(LoadLibraryW(L"ntdll.dll"),"RtlDllShutdownInProgress");
    if (!shutdown || shutdown() || !FileTimeToSystemTime(&precise,&time) || time.wYear<1970) ExitProcess(8);
    if (utc.wYear<1970 || local.wYear<1970 || !FileTimeToLocalFileTime(&now,&local_time) ||
        !FileTimeToSystemTime(&now,&time) || !SystemTimeToFileTime(&time,&converted) ||
        CompareFileTime(&now,&converted)<0) ExitProcess(4);
    if (!FileTimeToSystemTime(&converted,&time) || !SystemTimeToFileTime(&time,&again) ||
        CompareFileTime(&converted,&again)) ExitProcess(5);
    TIME_ZONE_INFORMATION zone;
    if (GetTimeZoneInformation(&zone)==TIME_ZONE_ID_INVALID) ExitProcess(6);
    DYNAMIC_TIME_ZONE_INFORMATION dynamic;
    DWORD (WINAPI *query)(DYNAMIC_TIME_ZONE_INFORMATION *)=
        (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetDynamicTimeZoneInformation");
    if (!query || query(&dynamic)==TIME_ZONE_ID_INVALID || dynamic.Bias!=zone.Bias ||
        dynamic.StandardBias!=zone.StandardBias || dynamic.DaylightBias!=zone.DaylightBias) ExitProcess(7);
    ExitProcess(42);
}
