/* Verify the i386 ABI across the WoW64 host, including a 28-byte query
 * output followed by a sentinel and 32-bit placement of new VM views. */
#include <windows.h>
#include "write-watch-probe.h"

/* The first branch goes to offset 0x801 on the same page. Both addresses
 * hash to one run pin, so the emitter has to borrow the second block.
 * Change both the colliding target and the next page independently.
 * Keep both pages separate from the caller while toggling permissions. */
extern DWORD __cdecl add_pair(DWORD value);
extern BYTE addend, page_addend;
__asm__(
    ".section .text$pair,\"xr\"\n"
    ".p2align 12\n"
    ".globl _add_pair\n"
    "_add_pair:\n"
    "movl 4(%esp), %eax\n"
    "addl $2, %eax\n"
    "jmp 1f\n"
    ".p2align 11\n"
    "nop\n"
    "1: addl $7, %eax\n"
    ".globl _addend\n"
    ".set _addend, . - 1\n"
    "jmp 2f\n"
    ".p2align 12\n"
    "2: addl $5, %eax\n"
    ".globl _page_addend\n"
    ".set _page_addend, . - 1\n"
    "ret\n"
    ".p2align 12\n"
    ".text\n");

static void change_addend(BYTE *operand,BYTE before,BYTE after)
{
    DWORD old;
    if (*operand!=before || !VirtualProtect(operand,1,PAGE_READWRITE,&old)) ExitProcess(19);
    *operand=after;
    if (!VirtualProtect(operand,1,old,&old) ||
        !FlushInstructionCache(GetCurrentProcess(),operand,1)) ExitProcess(20);
}

typedef DWORD (__cdecl *operation)(DWORD);

static __attribute__((noinline)) DWORD subtract_seven(DWORD x)
{
    return x-7;
}

/* Warm one call site with a stable target, then switch it without
 * rewriting the caller. The original target is also called directly
 * below, with a different return address. */
static __attribute__((noinline,aligned(256))) DWORD dispatch(operation fn,DWORD x)
{
    return fn(x)+3;
}

static void check_dispatch(DWORD add,unsigned count,BOOL alternate)
{
    for (DWORD i=0;i<count;i++) {
        BOOL sub=alternate && (i&1);
        if (dispatch(sub ? subtract_seven : add_pair,i)!=(sub ? i-4 : i+add+3))
            ExitProcess(23);
    }
}

static void check_code_change(void)
{
    check_dispatch(14,64003,FALSE);
    Sleep(2);
    check_dispatch(14,12007,TRUE);
    for (unsigned i=0; i<100000; ++i)
        if (add_pair(i)!=i+14) ExitProcess(18);
    Sleep(1);
    if (add_pair(28)!=42) ExitProcess(19);
    change_addend(&page_addend,5,13);
    check_dispatch(22,6007,TRUE);
    for (unsigned i=0; i<100000; ++i)
        if (add_pair(i)!=i+22) ExitProcess(21);
    Sleep(1);
    change_addend(&addend,7,11);
    check_dispatch(26,6029,TRUE);
    for (unsigned i=0; i<100000; ++i)
        if (add_pair(i)!=i+26) ExitProcess(22);
}

static void check_rtl_memory(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll"),nt=LoadLibraryW(L"ntdll.dll");
    void (WINAPI *move)(void *,const void *,SIZE_T)=(void *)GetProcAddress(kernel,"RtlMoveMemory");
    void (WINAPI *fill)(void *,SIZE_T,BYTE)=(void *)GetProcAddress(kernel,"RtlFillMemory");
    void (WINAPI *zero)(void *,SIZE_T)=(void *)GetProcAddress(kernel,"RtlZeroMemory");
    SIZE_T (WINAPI *compare)(const void *,const void *,SIZE_T)=(void *)GetProcAddress(nt,"RtlCompareMemory");
    SIZE_T (WINAPI *words)(void *,SIZE_T,ULONG)=(void *)GetProcAddress(nt,"RtlCompareMemoryUlong");
    void (WINAPI *set)(ULONG *,ULONG,ULONG)=(void *)GetProcAddress(nt,"RtlFillMemoryUlong");
    BYTE bytes[8]={0,1,2,3,4,5,6,7},expected[8]={0,1,1,2,3,4,5,7};
    ULONG values[3]={0,0,99};
    if (!move || !fill || !zero) ExitProcess(177);
    if (!compare || !words || !set) ExitProcess(181);
    move(bytes+2,bytes+1,5);
    if (compare(bytes,expected,8)!=8) ExitProcess(178);
    move(bytes+1,bytes+2,5);
    fill(bytes+2,2,0xf3);
    zero(bytes+4,2);
    if (compare(bytes,expected,8)!=2 || bytes[2]!=0xf3 || bytes[3]!=0xf3 ||
        bytes[4] || bytes[5] || bytes[6]!=5 || bytes[7]!=7) ExitProcess(179);
    set(values,11,0x1000001);
    if (words(values,12,0x1000001)!=8 || values[2]!=99) ExitProcess(180);
}

static void check_process_info(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(nt,"NtQueryInformationProcess");
    LONG (WINAPI *zw)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(nt,"ZwQueryInformationProcess");
    struct { DWORD exit_code,peb,mask,priority,pid,parent,guard; } record={
        .priority=0x55555555,.guard=0xa1b2c3d4
    };
    DWORD size=999,peb=0,self_peb;
    HANDLE self=GetCurrentProcess();
    __asm__("movl %%fs:0x30,%0":"=r"(self_peb));
    if (!query || !zw || !self_peb) ExitProcess(34);
    if (query(self,0,&record,23,&size)!=(LONG)0xc0000004 || size!=999 || record.pid ||
        query(self,0,&record,25,&size)!=(LONG)0xc0000004 || size!=999 || record.pid) ExitProcess(35);
    if (query(self,0,&record,24,&size) || size!=24 || record.guard!=0xa1b2c3d4 ||
        record.exit_code!=STILL_ACTIVE || record.pid!=GetCurrentProcessId() || record.peb!=self_peb ||
        !record.mask || record.priority!=0x55555555) ExitProcess(36);
    if (zw(self,26,&peb,sizeof(peb),&size) || size!=4 || peb!=self_peb ||
        *(HMODULE *)(peb+8)!=GetModuleHandleW(NULL) || *(HANDLE *)(peb+24)!=GetProcessHeap())
        ExitProcess(37);
    if (query(NULL,0,&record,24,NULL)!=(LONG)0xc0000008) ExitProcess(38);
}

static void check_nt_memory(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *allocate)(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG)=(void *)GetProcAddress(nt,"NtAllocateVirtualMemory");
    LONG (WINAPI *protect)(HANDLE,void **,SIZE_T *,ULONG,ULONG *)=(void *)GetProcAddress(nt,"ZwProtectVirtualMemory");
    LONG (WINAPI *release)(HANDLE,void **,SIZE_T *,ULONG)=(void *)GetProcAddress(nt,"NtFreeVirtualMemory");
    LONG (WINAPI *unmap)(HANDLE,void *)=(void *)GetProcAddress(nt,"ZwUnmapViewOfSection");
    if (!allocate || !protect || !release || !unmap) ExitProcess(27);
    HANDLE self=GetCurrentProcess();
    struct { void *addr; DWORD guard1; SIZE_T size; DWORD guard2; } region={NULL,17,4097,29};
    if (allocate(self,&region.addr,0,&region.size,MEM_COMMIT,PAGE_READWRITE) ||
        !region.addr || (ULONG_PTR)region.addr>=0x80000000u || region.size!=8192) ExitProcess(28);
    BYTE *base=region.addr;
    ULONG old=0;
    region.addr=base+4099;
    region.size=1;
    if (protect(self,&region.addr,&region.size,PAGE_READONLY,&old) ||
        region.addr!=base+4096 || region.size!=4096 || old!=PAGE_READWRITE ||
        !IsBadWritePtr(base+4096,1) || IsBadWritePtr(base,1)) ExitProcess(29);
    if (release(self,&region.addr,&region.size,MEM_DECOMMIT) ||
        region.addr!=base+4096 || region.size!=4096 || !IsBadReadPtr(base+4096,1)) ExitProcess(30);
    region.addr=base;
    region.size=0;
    if (release(self,&region.addr,&region.size,MEM_RELEASE) || region.guard1!=17 || region.guard2!=29)
        ExitProcess(31);
    region.addr=(void *)0x7ffff000;
    region.size=8192;
    if (allocate(self,&region.addr,0,&region.size,MEM_RESERVE,PAGE_READWRITE)!=(LONG)0xc0000018 ||
        region.addr!=(void *)0x7ffff000 || region.size!=8192) ExitProcess(32);
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,8192,NULL);
    base=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    if (!base || !CloseHandle(section) || unmap(self,base+4099) ||
        unmap(self,base)!=(LONG)0xc0000019) ExitProcess(33);
    LONG (WINAPI *unmap_nt)(HANDLE,void *,ULONG)=(void *)GetProcAddress(nt,"ZwUnmapViewOfSectionEx");
    BOOL (WINAPI *unmap_ex)(void *,ULONG)=(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"UnmapViewOfFileEx");
    section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,8192,NULL);
    base=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    if (!base || !CloseHandle(section) || !unmap_nt || !unmap_ex ||
        unmap_nt(self,base,2)!=(LONG)0xc00000f0 ||
        unmap_ex(base,4) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !unmap_ex(base+4099,1) || unmap_nt(self,base,0)!=(LONG)0xc0000019)
        ExitProcess(34);
}

static void check_nt_write_watch(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,SIZE_T,void **,ULONG_PTR *,ULONG *)=
        (void *)GetProcAddress(nt,"NtGetWriteWatch");
    LONG (WINAPI *reset)(HANDLE,void *,SIZE_T)=(void *)GetProcAddress(nt,"ZwResetWriteWatch");
    enum { pages=48, size=pages*4096 };
    BYTE *base=VirtualAlloc(NULL,size,MEM_RESERVE|MEM_COMMIT|MEM_WRITE_WATCH,PAGE_READWRITE);
    if (!query || !reset || !base) ExitProcess(41);
    struct { void *addresses[pages]; DWORD guard; ULONG_PTR count; DWORD end; } view=
        {{0},0x12345678,~(ULONG_PTR)0,0x87654321};
    ULONG granularity=0;
    HANDLE self=GetCurrentProcess();
    for (int i=0;i<pages;i++) base[4096*i]=1;
    if (query(self,0,base,size,view.addresses,&view.count,&granularity) ||
        view.count!=pages || granularity!=4096 || view.guard!=0x12345678 || view.end!=0x87654321)
        ExitProcess(43);
    for (int i=0;i<pages;i++) if (view.addresses[i]!=base+4096*i) ExitProcess(44);
    if (reset(self,base+4096,size-4096) ||
        query(self,WRITE_WATCH_FLAG_RESET,base,size,view.addresses,&view.count,&granularity) ||
        view.count!=1 || view.addresses[0]!=base || view.end!=0x87654321) ExitProcess(45);
    if (query(self,0,base,size,view.addresses,&view.count,&granularity) || view.count ||
        query(self,0,base,size,view.addresses,&view.count,&granularity)!=(LONG)0xc000000d ||
        !VirtualFree(base,0,MEM_RELEASE)) ExitProcess(46);
}

static void check_extended_context(void)
{
    static BYTE storage[2][sizeof(CONTEXT)+64];
    CONTEXT *a=NULL,*b=NULL;
    DWORD size=0;
    DWORD64 mask=0;
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *init2)(void *,DWORD,CONTEXT **,DWORD *,DWORD64)=
        (void *)GetProcAddress(kernel,"InitializeContext2");
    if (!init2 || InitializeContext(NULL,0,&a,&size) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        InitializeContext(NULL,CONTEXT_ALL,&a,&size) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        size!=sizeof(CONTEXT)+32+3 || a) ExitProcess(81);
    DWORD short_size=size-1;
    if (init2(storage[0]+1,CONTEXT_ALL,&a,&short_size,0) ||
        short_size!=size || GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(82);
    if (!InitializeContext(storage[0]+1,CONTEXT_ALL,&a,&size) ||
        !init2(storage[1]+2,CONTEXT_FULL,&b,&size,0) || ((UINT_PTR)a&3) || ((UINT_PTR)b&3) ||
        a->ContextFlags!=CONTEXT_ALL || b->ContextFlags!=CONTEXT_FULL) ExitProcess(83);
    a->Eax=42;
    a->Eip=43;
    b->Eip=44;
    if (!CopyContext(b,CONTEXT_INTEGER,a) || b->Eax!=42 || b->Eip!=44 ||
        !GetXStateFeaturesMask(b,&mask) || mask ||
        !SetXStateFeaturesMask(b,3) || !GetXStateFeaturesMask(b,&mask) || mask!=3 ||
        LocateXStateFeature(b,0,&size)!=b->ExtendedRegisters || size!=160 ||
        LocateXStateFeature(b,1,&size)!=b->ExtendedRegisters+160 || size!=128 ||
        LocateXStateFeature(b,2,&size)) ExitProcess(84);
    /* The shared guest feature mask, not the host CPU, controls XSTATE. */
    if (!GetEnabledXStateFeatures()) {
        size=sizeof(storage[0]);
        if (!InitializeContext(storage[0],CONTEXT_ALL|0x40,&a,&size) ||
            a->ContextFlags!=CONTEXT_ALL) ExitProcess(85);
    }
}

static void check_lstrlen(void)
{
    BYTE *base=VirtualAlloc(NULL,8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    DWORD old;
    if (!base) ExitProcess(71);
    for (unsigned i=0;i<4096;i++) base[i]='x';
    SetLastError(0x5555);
    /* The final UTF-16 character straddles two pages. */
    if (lstrlenW((WCHAR *)(base+4093))!=2 || lstrlenA((char *)base)!=4096 ||
        lstrlenW(L"가\U0001f600")!=3 || GetLastError()!=0x5555) ExitProcess(72);
    if (!VirtualProtect(base+4096,4096,PAGE_NOACCESS,&old)) ExitProcess(73);
    SetLastError(0);
    if (lstrlenW((WCHAR *)(base+4093)) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(74);
    SetLastError(0);
    if (lstrlenA((char *)base) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(75);
    base[4094]=base[4095]=0;
    if (lstrlenW((WCHAR *)base)!=2047 || lstrlenA((char *)base)!=4094 ||
        !VirtualFree(base,0,MEM_RELEASE)) ExitProcess(76);
}

void start(void)
{
    check_extended_context();
    check_lstrlen();
    check_rtl_memory();
    check_nt_memory();
    check_write_watch();
    check_nt_write_watch();
    check_process_info();
    check_code_change();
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
    HANDLE self=GetCurrentProcess();
    p=VirtualAllocEx(self,NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!p || (ULONG_PTR)p>=0x80000000u || ((ULONG_PTR)p&0xffff)) ExitProcess(24);
    p[4095]=37;
    if (!VirtualProtectEx(self,p,4096,PAGE_READONLY,&old) || old!=PAGE_READWRITE ||
        VirtualQueryEx(self,p+4095,&query.info,sizeof(query))!=sizeof(query.info) ||
        query.info.BaseAddress!=p || query.info.Protect!=PAGE_READONLY ||
        query.sentinel!=0xabcdef01 || p[4095]!=37 || !VirtualFreeEx(self,p,0,MEM_RELEASE)) ExitProcess(25);
    if (VirtualAllocEx(NULL,NULL,4096,MEM_RESERVE,PAGE_READWRITE) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(26);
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
