#include <psapi.h>

static void check_process_memory(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *memory_info)(HANDLE,PROCESS_MEMORY_COUNTERS *,DWORD)=
        (void *)GetProcAddress(kernel,"K32GetProcessMemoryInfo");
    HANDLE process=GetCurrentProcess();
    HANDLE query=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    HANDLE restricted=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    PROCESS_MEMORY_COUNTERS base={.cb=17};
    PROCESS_MEMORY_COUNTERS_EX before,reserved,committed,after;
    if (!memory_info || !query || !restricted ||
        memory_info(process,&base,sizeof(base)-1) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        memory_info(restricted,&base,sizeof(base)) || GetLastError()!=ERROR_ACCESS_DENIED || base.cb!=17 ||
        !memory_info(process,&base,sizeof(base)) || base.cb!=sizeof(base) || !base.WorkingSetSize ||
        !memory_info(query,(PROCESS_MEMORY_COUNTERS *)&before,sizeof(before)) ||
        before.cb!=sizeof(before) || before.PagefileUsage!=before.PrivateUsage ||
        before.PeakWorkingSetSize<before.WorkingSetSize || before.PeakPagefileUsage<before.PagefileUsage)
        ExitProcess(186);

    const SIZE_T bytes=512*1024;
    void *private_pages=VirtualAlloc(NULL,bytes,MEM_RESERVE,PAGE_READWRITE);
    if (!private_pages || !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&reserved,sizeof(reserved)) ||
        reserved.PrivateUsage!=before.PrivateUsage || reserved.WorkingSetSize!=before.WorkingSetSize ||
        VirtualAlloc(private_pages,bytes,MEM_COMMIT,PAGE_READWRITE)!=private_pages ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&committed,sizeof(committed)) ||
        committed.PrivateUsage!=before.PrivateUsage+bytes || committed.WorkingSetSize!=before.WorkingSetSize+bytes ||
        committed.PeakPagefileUsage<committed.PrivateUsage || committed.PeakWorkingSetSize<committed.WorkingSetSize)
        ExitProcess(187);
    DWORD old;
    if (!VirtualProtect(private_pages,bytes,PAGE_NOACCESS,&old) ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=committed.PrivateUsage || after.WorkingSetSize!=committed.WorkingSetSize ||
        !VirtualFree(private_pages,bytes,MEM_DECOMMIT) || !VirtualFree(private_pages,0,MEM_RELEASE) ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=before.PrivateUsage || after.WorkingSetSize!=before.WorkingSetSize ||
        after.PeakPagefileUsage!=committed.PeakPagefileUsage || after.PeakWorkingSetSize!=committed.PeakWorkingSetSize)
        ExitProcess(188);

    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,(DWORD)bytes,NULL);
    void *view=section ? MapViewOfFile(section,FILE_MAP_READ,0,0,0) : NULL;
    if (!view || !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=before.PrivateUsage || after.WorkingSetSize!=before.WorkingSetSize+bytes ||
        !UnmapViewOfFile(view) || !CloseHandle(section) || !CloseHandle(query) || !CloseHandle(restricted))
        ExitProcess(189);
}
