#include <windows.h>

static BYTE pattern(SIZE_T index)
{
    return (BYTE)(index*7+3);
}

void start(void)
{
    const DWORD file_size=70001;
    HANDLE file=CreateFileW(L"section-source.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    LARGE_INTEGER offset={.QuadPart=123},zero={0},position;
    if (file==INVALID_HANDLE_VALUE || !SetFilePointerEx(file,offset,NULL,FILE_BEGIN)) ExitProcess(1);

    HANDLE section=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    if (!section || !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=123)
        ExitProcess(2);
    BYTE next;
    DWORD read;
    if (!ReadFile(file,&next,1,&read,NULL) || read!=1 || next!=pattern(123) || !CloseHandle(file))
        ExitProcess(3);

    if (MapViewOfFile(section,FILE_MAP_WRITE,0,0,0) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(4);
    const BYTE *view=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    if (!view || !CloseHandle(section)) ExitProcess(5);
    if (view[0]!=pattern(0) || view[65535]!=pattern(65535) || view[65536]!=pattern(65536) ||
        view[file_size-1]!=pattern(file_size-1) || view[file_size]!=0) ExitProcess(6);
    MEMORY_BASIC_INFORMATION memory;
    DWORD previous;
    if (!VirtualQuery(view,&memory,sizeof(memory)) || memory.Type!=MEM_MAPPED ||
        memory.Protect!=PAGE_READONLY || VirtualProtect((void *)view,4096,PAGE_READWRITE,&previous) ||
        !UnmapViewOfFile(view)) ExitProcess(7);
    ExitProcess(42);
}
