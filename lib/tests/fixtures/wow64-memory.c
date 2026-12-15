/* Verify the i386 ABI across the WoW64 host, including a 28-byte query
 * output followed by a sentinel and 32-bit placement of new VM views. */
#include <windows.h>

void start(void)
{
    /* Repeatedly cross between the scalar gate and the regular WoW64
     * dispatcher. A wrong stdcall cleanup or a truncated DWORD is visible
     * even if the first allocation succeeds. */
    HANDLE process=GetProcessHeap();
    for (unsigned i=0; i<256; ++i) {
        SetLastError(0xaaaa0000u+i);
        if (GetCurrentProcess()!=(HANDLE)(LONG_PTR)-1 || !process ||
            process!=GetProcessHeap() || GetLastError()!=0xaaaa0000u+i) ExitProcess(15);
        BYTE *p=HeapAlloc(process,HEAP_ZERO_MEMORY,33+i);
        if (!p || p[32+i] || HeapSize(process,0,p)<33+i) ExitProcess(16);
        p[32+i]=0x7c;
        p=HeapReAlloc(process,HEAP_ZERO_MEMORY,p,66+i);
        if (!p || p[32+i]!=0x7c || p[65+i] || !HeapFree(process,0,p)) ExitProcess(17);
    }
    HANDLE heap=HeapCreate(0,0,0);
    if (!heap) ExitProcess(1);
    BYTE *bytes=HeapAlloc(heap,HEAP_ZERO_MEMORY,64);
    if (!bytes || bytes[0] || bytes[63] || HeapSize(heap,0,bytes)<64) ExitProcess(2);
    bytes[0]=9;
    bytes[63]=42;
    BYTE *larger=HeapReAlloc(heap,HEAP_ZERO_MEMORY,bytes,4096);
    if (!larger || larger[0]!=9 || larger[63]!=42 || larger[4095]) ExitProcess(3);
    if (!HeapFree(heap,0,larger) || !HeapDestroy(heap)) ExitProcess(4);

    struct { MEMORY_BASIC_INFORMATION info; DWORD sentinel; } query;
    _Static_assert(sizeof(query.info)==28,"Win32 MEMORY_BASIC_INFORMATION");
    query.sentinel=0xabcdef01;
    BYTE *p=VirtualAlloc(NULL,8192,MEM_RESERVE,PAGE_READWRITE);
    if (!p || (ULONG_PTR)p>=0x80000000u || ((ULONG_PTR)p&0xffff)) ExitProcess(5);
    if (VirtualAlloc(p+4096,4096,MEM_COMMIT,PAGE_READWRITE)!=p+4096) ExitProcess(6);
    if (IsBadReadPtr(NULL,0) || IsBadWritePtr(NULL,0) || !IsBadReadPtr(NULL,1) ||
        !IsBadWritePtr(NULL,1) || !IsBadCodePtr(NULL) || IsBadCodePtr((FARPROC)(p+4096)) ||
        IsBadWritePtr(p+4096,4096) || !IsBadReadPtr(p+4095,2) ||
        !IsBadWritePtr(p+4095,2) || !IsBadReadPtr(p+4096,0xffffffff)) ExitProcess(18);
    p[8191]=42;
    DWORD old;
    if (!VirtualProtect(p+4096,4096,PAGE_READONLY,&old) || old!=PAGE_READWRITE) ExitProcess(7);
    if (!IsBadWritePtr(p+4096,1) || IsBadReadPtr(p+4096,4096) || p[8191]!=42) ExitProcess(19);
    if (VirtualQuery(p+8191,&query.info,sizeof(query))!=sizeof(query.info) ||
        query.info.BaseAddress!=p+4096 || query.info.AllocationBase!=p ||
        query.info.RegionSize!=4096 || query.info.Protect!=PAGE_READONLY ||
        query.info.State!=MEM_COMMIT || query.info.Type!=MEM_PRIVATE ||
        query.sentinel!=0xabcdef01 || p[8191]!=42) ExitProcess(8);
    if (VirtualQuery(p,&query.info,sizeof(query.info)-1) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(9);
    if (VirtualQuery(p,NULL,sizeof(query.info)) || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(9);
    if (!VirtualFree(p+4096,4096,MEM_DECOMMIT) ||
        !VirtualQuery(p+4096,&query.info,sizeof(query.info)) || query.info.State!=MEM_RESERVE ||
        !VirtualFree(p,0,MEM_RELEASE)) ExitProcess(10);
    if (VirtualAlloc(NULL,0,MEM_RESERVE,PAGE_READWRITE) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(11);
    SECURITY_ATTRIBUTES attrs={sizeof(attrs),NULL,FALSE};
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,&attrs,PAGE_READWRITE,0,8192,NULL);
    if (!section) ExitProcess(12);
    BYTE *read=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    BYTE *write=MapViewOfFile(section,FILE_MAP_WRITE,0,0,8192);
    if (!read || !write || read==write || (ULONG_PTR)read>=0x80000000u ||
        (ULONG_PTR)write>=0x80000000u || !CloseHandle(section)) ExitProcess(13);
    write[30]=19;
    write[8191]=73;
    if (read[30]!=19 || read[8191]!=73 || !UnmapViewOfFile(write) ||
        read[8191]!=73 || !UnmapViewOfFile(read)) ExitProcess(14);
    ExitProcess(42);
}
