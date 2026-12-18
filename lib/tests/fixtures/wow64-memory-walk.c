/* Windows reserves the last 64 KiB below the process address limit. A
 * scanner advancing by RegionSize must not wrap back to address zero. */
#include <windows.h>

void start(void)
{
    const IMAGE_DOS_HEADER *dos=(void *)GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS *nt=(void *)((const BYTE *)dos+dos->e_lfanew);
    BOOL wide=!!(nt->FileHeader.Characteristics&IMAGE_FILE_LARGE_ADDRESS_AWARE);
    DWORD end=wide ? 0xffff0000 : 0x7fff0000;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if ((DWORD)si.lpMaximumApplicationAddress!=end-1) ExitProcess(1);
    HANDLE self=GetCurrentProcess();
    MEMORY_BASIC_INFORMATION info;
    DWORD address=0;
    for (unsigned i=0;address<end;i++) {
        if (i>=65536 || VirtualQueryEx(self,(void *)address,&info,sizeof(info))!=sizeof(info)) ExitProcess(2);
        DWORD next=(DWORD)info.BaseAddress+info.RegionSize;
        if ((DWORD)info.BaseAddress!=address || next<=address || next>end ||
            next%si.dwPageSize) ExitProcess(3);
        address=next;
    }
    if (VirtualQuery((void *)(end-1),&info,sizeof(info))!=sizeof(info) ||
        (DWORD)info.BaseAddress+info.RegionSize!=end) ExitProcess(4);
    if (VirtualQueryEx(self,(void *)end,&info,sizeof(info)) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(5);
    ExitProcess(42);
}
