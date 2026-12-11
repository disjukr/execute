static void check_local_memory(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    BOOL (WINAPI *memory_status)(MEMORYSTATUSEX *)=(void *)required(base,"GlobalMemoryStatusEx");
    DWORD (WINAPI *get_env)(LPCSTR,LPSTR,DWORD)=(void *)required(base,"GetEnvironmentVariableA");
    MEMORYSTATUSEX stats={0};
    if (memory_status(&stats) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(596);
    stats.dwLength=sizeof(stats);
    if (!memory_status(&stats) || !stats.ullTotalPhys || stats.dwMemoryLoad>100 ||
        stats.ullAvailPhys>=stats.ullTotalPhys || stats.ullAvailPageFile>stats.ullTotalPageFile ||
        stats.ullAvailVirtual>=stats.ullTotalVirtual || stats.ullAvailExtendedVirtual) ExitProcess(597);
    char value[8]={'!'};
    if (!SetEnvironmentVariableW(L"ExecuteDxgiProbe",L"render") ||
        get_env("executedxgiprobe",NULL,0)!=7 || get_env("ExecuteDxgiProbe",value,6)!=7 ||
        value[0]!='!' || get_env("ExecuteDxgiProbe",value,7)!=6 || value[0]!='r' || value[5]!='r' ||
        value[6] || !SetEnvironmentVariableW(L"ExecuteDxgiProbe",NULL) ||
        get_env("ExecuteDxgiProbe",value,sizeof(value)) || GetLastError()!=ERROR_ENVVAR_NOT_FOUND)
        ExitProcess(598);
    BOOL (WINAPI *read_data)(HANDLE,const void *,void *,SIZE_T,SIZE_T *)=(void *)required(base,"ReadProcessMemory");
    BOOL (WINAPI *write_data)(HANDLE,void *,const void *,SIZE_T,SIZE_T *)=(void *)required(base,"WriteProcessMemory");
    BOOL (WINAPI *targets)(HANDLE,void *,SIZE_T,ULONG,void *)=(void *)required(base,"SetProcessValidCallTargets");
    HANDLE process=GetCurrentProcess();
    BYTE *data=VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    SIZE_T size;
    DWORD old,input=0x12345678,output=0;
    ULONG_PTR record[2]={0,0};
    if (!data || !write_data(process,data+4094,&input,sizeof(input),&size) || size!=4 ||
        !read_data(process,data+4094,&output,sizeof(output),NULL) || output!=input ||
        !VirtualProtect(data+4096,4096,PAGE_READONLY,&old)) ExitProcess(589);
    if (write_data(process,data+4094,&output,4,&size) || size ||
        !VirtualProtect(data+4096,4096,PAGE_NOACCESS,&old) ||
        read_data(process,data+4094,&output,4,&size) || size || GetLastError()!=ERROR_PARTIAL_COPY ||
        targets(process,data,4096,1,record) || GetLastError()!=ERROR_NOT_SUPPORTED || record[1] ||
        !VirtualFree(data,0,MEM_RELEASE)) ExitProcess(590);
    BOOL (WINAPI *screen)(HANDLE,CONSOLE_SCREEN_BUFFER_INFO *)=(void *)required(base,"GetConsoleScreenBufferInfo");
    BOOL (WINAPI *attribute)(HANDLE,WORD)=(void *)required(base,"SetConsoleTextAttribute");
    CONSOLE_SCREEN_BUFFER_INFO info;
    HANDLE stream=CreateFileW(L"CONOUT$",GENERIC_WRITE,FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (stream==INVALID_HANDLE_VALUE || screen(stream,&info) || GetLastError()!=ERROR_ACCESS_DENIED ||
        attribute(stream,7) || GetLastError()!=ERROR_NOT_SUPPORTED || !CloseHandle(stream) ||
        attribute(stream,7) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(591);
}
