#include <windows.h>

void start(void)
{
    HANDLE mutex=CreateMutexW(NULL,TRUE,L"Execute XAML startup fixture");
    if (!mutex || GetLastError()==ERROR_ALREADY_EXISTS) ExitProcess(1);
    HANDLE duplicate=CreateMutexW(NULL,TRUE,L"Execute XAML startup fixture");
    if (!duplicate || GetLastError()!=ERROR_ALREADY_EXISTS || !ReleaseMutex(duplicate) ||
        ReleaseMutex(mutex) || GetLastError()!=ERROR_NOT_OWNER ||
        !CloseHandle(duplicate) || !CloseHandle(mutex)) ExitProcess(2);

    SYSTEM_INFO info;
    DWORD_PTR process_mask=0,system_mask=0;
    GetSystemInfo(&info);
    HANDLE query=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    if (!query || !GetProcessAffinityMask(query,&process_mask,&system_mask) ||
        !process_mask || process_mask!=info.dwActiveProcessorMask ||
        system_mask!=info.dwActiveProcessorMask || !CloseHandle(query)) ExitProcess(3);
    HANDLE restricted=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    if (!restricted || GetProcessAffinityMask(restricted,&process_mask,&system_mask) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(restricted)) ExitProcess(4);

    WCHAR output[MAX_PATH],*part;
    DWORD need=SearchPathW(L"C:\\absent;C:\\other",L"startup",L".bin",0,NULL,NULL);
    if (!need || need>MAX_PATH ||
        SearchPathW(L"C:\\absent;C:\\other",L"startup",L".bin",MAX_PATH,output,&part)!=need-1 ||
        lstrcmpiW(output,L"C:\\other\\startup.bin") ||
        CompareStringOrdinal(part,-1,L"startup.bin",-1,FALSE)!=CSTR_EQUAL) ExitProcess(5);
    if (!SetEnvironmentVariableW(L"PATH",L"C:\\absent;C:\\other") ||
        !SearchPathW(NULL,L"startup",L".bin",MAX_PATH,output,&part) ||
        lstrcmpiW(output,L"C:\\other\\startup.bin") ||
        CompareStringOrdinal(part,-1,L"startup.bin",-1,FALSE)!=CSTR_EQUAL ||
        !SearchPathW(L"C:\\absent",L"C:\\other\\startup",L".bin",MAX_PATH,output,&part) ||
        lstrcmpiW(output,L"C:\\other\\startup.bin")) ExitProcess(6);
    if (SearchPathW(NULL,L"absent",L".bin",MAX_PATH,output,&part) ||
        GetLastError()!=ERROR_FILE_NOT_FOUND ||
        SearchPathW(NULL,L"   ",NULL,MAX_PATH,output,&part) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(7);
    ExitProcess(42);
}
