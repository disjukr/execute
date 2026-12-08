#include <windows.h>
#include <stdint.h>

#define IMPORT __declspec(dllimport)
#define ACCESS_VIOLATION ((LONG)0xc0000005u)
static const HANDLE self=(HANDLE)(LONG_PTR)-1;

IMPORT LONG NTAPI NtQuerySystemTime(LARGE_INTEGER *);
IMPORT LONG NTAPI ZwQuerySystemTime(LARGE_INTEGER *);
IMPORT LONG NTAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
IMPORT LONG NTAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
IMPORT LONG NTAPI NtFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);
IMPORT int __cdecl _cputs(const char *);

static void require(BOOL ok,DWORD code) { if (!ok) ExitProcess(code); }

static void print_word(const char *tag,uint64_t value)
{
    static const char hex[]="0123456789abcdef";
    char line[21]={tag[0],tag[1],':',0};
    for (int i=18;i>=3;--i,value>>=4) line[i]=hex[value&15];
    line[19]='\n';
    _cputs(line);
}
static uint64_t filetime(const FILETIME *file)
{
    return ((uint64_t)file->dwHighDateTime<<32)|file->dwLowDateTime;
}

void WINAPI start(void)
{
    if (*GetCommandLineW()=='!') {
        LARGE_INTEGER invalid;
        invalid.QuadPart=123;
        require(NtQuerySystemTime(&invalid)==(LONG)0xc0000001u && invalid.QuadPart==123,11);
        ExitProcess(42);
    }
    require(NtQuerySystemTime(NULL)==ACCESS_VIOLATION &&
            NtQuerySystemTime((LARGE_INTEGER *)(UINT_PTR)-8)==ACCESS_VIOLATION &&
            ZwQuerySystemTime((LARGE_INTEGER *)(UINT_PTR)0x7ffe0100)==ACCESS_VIOLATION,1);
    SIZE_T size=8192;
    BYTE *region=NULL;
    require(!NtAllocateVirtualMemory(self,(void **)&region,0,&size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE),2);
    FILETIME *cross=(FILETIME *)(region+4092);
    cross->dwLowDateTime=0xabcd1234;
    cross->dwHighDateTime=0x87654321;
    ULONG keep=0;
    void *second=region+4096;
    size=4096;
    require(!NtProtectVirtualMemory(self,&second,&size,PAGE_READONLY,&keep),3);
    require(NtQuerySystemTime((LARGE_INTEGER *)cross)==ACCESS_VIOLATION &&
            cross->dwLowDateTime==0xabcd1234 && cross->dwHighDateTime==0x87654321,4);
    require(!NtProtectVirtualMemory(self,&second,&size,keep,&keep),5);

    LARGE_INTEGER first,zw;
    require(!NtQuerySystemTime(&first) && !ZwQuerySystemTime(&zw),6);
    struct {DWORD before; FILETIME time; DWORD after;} buffered={0x11223344,{0,0},0x99aa7788};
    GetSystemTimeAsFileTime(&buffered.time);
    require(buffered.before==0x11223344 && buffered.after==0x99aa7788,7);
    typedef void (WINAPI *filetime_fn)(FILETIME *);
    const HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    const filetime_fn get_file_time=(filetime_fn)GetProcAddress(base,"GetSystemTimeAsFileTime");
    require(base && get_file_time,8);
    get_file_time(cross);
    struct {DWORD before; SYSTEMTIME time; DWORD after;} calendar={0x55667788,{0},0x1234abcd};
    GetSystemTime(&calendar.time);
    require(calendar.before==0x55667788 && calendar.after==0x1234abcd,9);
    print_word("nt",first.QuadPart);
    print_word("zw",zw.QuadPart);
    print_word("k3",filetime(&buffered.time));
    print_word("kb",filetime(cross));
    print_word("yr",calendar.time.wYear);
    print_word("mn",calendar.time.wMonth);
    print_word("dy",calendar.time.wDay);
    print_word("dw",calendar.time.wDayOfWeek);
    print_word("hr",calendar.time.wHour);
    print_word("mi",calendar.time.wMinute);
    print_word("sc",calendar.time.wSecond);
    print_word("ms",calendar.time.wMilliseconds);
    size=0;
    require(!NtFreeVirtualMemory(self,(void **)&region,&size,MEM_RELEASE),10);
    ExitProcess(42);
}
