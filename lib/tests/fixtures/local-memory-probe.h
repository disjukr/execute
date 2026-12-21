#include "cryptsp-hash-probe.h"

static void check_compiler_files(void)
{
    check_compiler_hash();
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"),kernel=GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *heap_create)(DWORD,SIZE_T,SIZE_T)=(void *)required(base,"HeapCreate");
    BOOL (WINAPI *heap_destroy)(HANDLE)=(void *)required(base,"HeapDestroy");
    HANDLE (WINAPI *file2)(LPCWSTR,DWORD,DWORD,DWORD,void *)=(void *)required(base,"CreateFile2");
    DWORD (WINAPI *full)(LPCSTR,DWORD,LPSTR,LPSTR *)=(void *)required(base,"GetFullPathNameA");
    int (WINAPI *compare)(LPCSTR,LPCSTR)=(void *)required(kernel,"lstrcmpiA");
    HANDLE (WINAPI *mapping)(HANDLE,void *,DWORD,DWORD,DWORD,LPCSTR)=(void *)required(kernel,"CreateFileMappingA");
    void *(WINAPI *view)(HANDLE,DWORD,DWORD,DWORD,SIZE_T,void *)=(void *)required(base,"MapViewOfFileEx");
    HANDLE heap=heap_create(0,0,0);
    if (!heap || !HeapAlloc(heap,0,64) || !heap_destroy(heap)) ExitProcess(610);
    char path[64],*part;
    if (full("C:\\Apps\\.\\Gpu-A.dat",sizeof(path),path,&part)!=17 || part!=path+8 ||
        compare(part,"gpu-a.DAT") || !compare("gpu","CPU")) ExitProcess(611);
    HANDLE file=file2(L"C:\\Apps\\Gpu-A.dat",GENERIC_READ,FILE_SHARE_READ,OPEN_EXISTING,NULL);
    if (file==INVALID_HANDLE_VALUE || !CloseHandle(file)) ExitProcess(612);
    HANDLE section=mapping(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,4096,"ExecuteCompilerMap");
    DWORD *mapped=view(section,FILE_MAP_WRITE,0,0,4096,NULL);
    if (!section || !mapped) ExitProcess(613);
    *mapped=0x1234abcd;
    DWORD *readback=view(section,FILE_MAP_READ,0,0,4096,NULL);
    if (!readback || *readback!=*mapped) ExitProcess(614);
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    BOOL (WINAPI *unmap)(void *,ULONG)=(void *)required(kernel,"UnmapViewOfFileEx");
    LONG (WINAPI *unmap_nt)(HANDLE,void *,ULONG)=(void *)required(nt,"NtUnmapViewOfSectionEx");
    HANDLE self=GetCurrentProcess();
    if ((void *)unmap!=required(base,"UnmapViewOfFileEx") ||
        (void *)unmap_nt!=required(nt,"ZwUnmapViewOfSectionEx") ||
        unmap_nt(NULL,NULL,4)!=(LONG)0xc00000f1 ||
        unmap_nt(NULL,NULL,1)!=(LONG)0xc0000008 ||
        unmap_nt(self,NULL,2)!=(LONG)0xc0000019 ||
        unmap_nt(self,mapped+1,3)!=(LONG)0xc00000f0 ||
        unmap(mapped,2) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        unmap(readback,4) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        *readback!=0x1234abcd || *mapped!=*readback) ExitProcess(1601);
    SetLastError(0xabcd);
    if (!unmap(mapped+1,1) || GetLastError()!=0xabcd ||
        unmap(mapped,0) || GetLastError()!=ERROR_INVALID_ADDRESS ||
        *readback!=0x1234abcd || unmap_nt(self,readback+1,0) ||
        !CloseHandle(section)) ExitProcess(1602);
}

static void check_named_mutex(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    HANDLE (WINAPI *open_mutex)(DWORD,BOOL,LPCWSTR)=(void *)required(base,"OpenMutexW");
    BOOL (WINAPI *same)(HANDLE,HANDLE)=(void *)required(base,"CompareObjectHandles");
    const WCHAR *name=L"Local\\ExecuteDxgiMutex";
    if (open_mutex(SYNCHRONIZE,FALSE,name) || GetLastError()!=ERROR_FILE_NOT_FOUND) ExitProcess(599);
    HANDLE first=CreateMutexW(NULL,TRUE,name);
    HANDLE second=open_mutex(MUTEX_ALL_ACCESS,FALSE,name);
    HANDLE other=CreateMutexW(NULL,FALSE,NULL);
    if (!first || !second || !other || first==second || !same(first,second) ||
        same(first,other) || !ReleaseMutex(second) || !CloseHandle(second) ||
        same(first,second) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(600);
    if (!CloseHandle(first) || !CloseHandle(other) || open_mutex(SYNCHRONIZE,FALSE,name) ||
        GetLastError()!=ERROR_FILE_NOT_FOUND) ExitProcess(601);
}

static void check_local_memory(void)
{
    check_named_mutex();
    check_compiler_files();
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
