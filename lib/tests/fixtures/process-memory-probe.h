#include <psapi.h>

static void check_process_memory(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    UINT (WINAPI *enum_firmware)(DWORD,void *,DWORD)=(void *)GetProcAddress(kernel,"EnumSystemFirmwareTables");
    UINT (WINAPI *get_firmware)(DWORD,DWORD,void *,DWORD)=(void *)GetProcAddress(kernel,"GetSystemFirmwareTable");
    BOOL (WINAPI *firmware_type)(DWORD *)=(void *)GetProcAddress(kernel,"GetFirmwareType");
    DWORD (WINAPI *console_session)(void)=(void *)GetProcAddress(kernel,"WTSGetActiveConsoleSessionId");
    BOOL (WINAPI *session_for_pid)(DWORD,DWORD *)=(void *)GetProcAddress(kernel,"ProcessIdToSessionId");
    DWORD session,firmware=~0u;
    if (!firmware_type || !firmware_type(&firmware) || firmware!=0 || firmware_type(NULL) ||
        !console_session || !session_for_pid || !session_for_pid(GetCurrentProcessId(),&session) ||
        session!=console_session()) ExitProcess(1853);
    const DWORD rsmb=0x52534d42;
    DWORD table=1234;
    BYTE raw[128]={0};
    if (!enum_firmware || !get_firmware || enum_firmware(rsmb,NULL,0)!=sizeof(table) ||
        enum_firmware(rsmb,&table,sizeof(table))!=sizeof(table) || table ||
        enum_firmware(0xffffffff,NULL,0)!=0)
        ExitProcess(1851);
    const UINT length=get_firmware(rsmb,table,NULL,0);
    if (length<41 || length>sizeof(raw) || get_firmware(rsmb,table,raw,length-1)!=length ||
        raw[1] || get_firmware(rsmb,table,raw,length)!=length ||
        *(DWORD *)(raw+4)!=length-8 || raw[8]!=1 || raw[length-6]!=127)
        ExitProcess(1852);
    BOOL (WINAPI *memory_info)(HANDLE,PROCESS_MEMORY_COUNTERS *,DWORD)=
        (void *)GetProcAddress(kernel,"K32GetProcessMemoryInfo");
    BOOL (WINAPI *performance_info)(PERFORMANCE_INFORMATION *,DWORD)=
        (void *)GetProcAddress(kernel,"K32GetPerformanceInfo");
    BOOL (WINAPI *working_set)(HANDLE,void *,DWORD)=
        (void *)GetProcAddress(kernel,"K32QueryWorkingSetEx");
    PERFORMANCE_INFORMATION perf={0};
    MEMORYSTATUSEX memory={.dwLength=sizeof(memory)};
    if (!performance_info || performance_info(&perf,sizeof(perf)-1) ||
        GetLastError()!=ERROR_BAD_LENGTH || !performance_info(&perf,sizeof(perf)) ||
        perf.cb!=sizeof(perf) || !perf.ProcessCount || !perf.ThreadCount || !perf.HandleCount ||
        !GlobalMemoryStatusEx(&memory) || perf.PageSize!=4096 ||
        perf.PhysicalTotal*perf.PageSize!=memory.ullTotalPhys ||
        perf.CommitLimit*perf.PageSize!=memory.ullTotalPageFile ||
        perf.PhysicalAvailable>=perf.PhysicalTotal ||
        !perf.CommitTotal || perf.CommitTotal>perf.CommitPeak || perf.CommitPeak>perf.CommitLimit)
        ExitProcess(185);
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
    PSAPI_WORKING_SET_EX_INFORMATION pages[3]={
        {.VirtualAddress=(BYTE *)private_pages+7}, {.VirtualAddress=NULL},
        {.VirtualAddress=private_pages},
    };
    if (!working_set || working_set(process,pages,sizeof(*pages)-1) ||
        working_set(restricted,pages,sizeof(pages)) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !working_set(process,pages,sizeof(pages)) || !pages[0].VirtualAttributes.Valid ||
        pages[0].VirtualAttributes.Win32Protection!=PAGE_READWRITE ||
        pages[0].VirtualAttributes.Shared || pages[1].VirtualAttributes.Flags ||
        pages[2].VirtualAttributes.Flags!=pages[0].VirtualAttributes.Flags ||
        pages[0].VirtualAddress!=(BYTE *)private_pages+7) ExitProcess(1871);
    DWORD old;
    if (!VirtualProtect(private_pages,bytes,PAGE_NOACCESS,&old) ||
        !working_set(process,pages,sizeof(pages)) || pages[0].VirtualAttributes.Valid ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=committed.PrivateUsage || after.WorkingSetSize!=committed.WorkingSetSize ||
        !VirtualFree(private_pages,bytes,MEM_DECOMMIT) || !VirtualFree(private_pages,0,MEM_RELEASE) ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=before.PrivateUsage || after.WorkingSetSize!=before.WorkingSetSize ||
        after.PeakPagefileUsage!=committed.PeakPagefileUsage || after.PeakWorkingSetSize!=committed.PeakWorkingSetSize)
        ExitProcess(188);

    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,(DWORD)bytes,NULL);
    void *view=section ? MapViewOfFile(section,FILE_MAP_READ,0,0,0) : NULL;
    pages[1].VirtualAddress=view;
    if (!view || !working_set(process,pages,sizeof(pages)) || !pages[1].VirtualAttributes.Valid ||
        !pages[1].VirtualAttributes.Shared || pages[1].VirtualAttributes.Win32Protection!=PAGE_READONLY ||
        !memory_info(process,(PROCESS_MEMORY_COUNTERS *)&after,sizeof(after)) ||
        after.PrivateUsage!=before.PrivateUsage || after.WorkingSetSize!=before.WorkingSetSize+bytes ||
        !UnmapViewOfFile(view) || !CloseHandle(section) || !CloseHandle(query) || !CloseHandle(restricted))
        ExitProcess(189);
}
