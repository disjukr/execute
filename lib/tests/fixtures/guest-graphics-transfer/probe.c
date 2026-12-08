#include <windows.h>
#include <stddef.h>
#include <stdint.h>

__declspec(dllimport) LONG NTAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
__declspec(dllimport) LONG NTAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
unsigned GuiRequest(HWND owner,unsigned op,unsigned version,const void *request);

enum { PAGE_BYTES=4096, STATUS_BAD_ARGUMENT=0xc000000d, STATUS_BAD_ADDRESS=0xc0000005,
       STATUS_DISABLED=0xc00000bb };
static const unsigned graphics_probe=0xffff0101;
static const HANDLE current=(HANDLE)(LONG_PTR)-1;
typedef struct {
    uint64_t source;
    uint32_t width,height,pitch,bytes;
} transfer;
_Static_assert(sizeof(transfer)==24 && offsetof(transfer,width)==8,"AMD64 graphics probe record");

static void require(BOOL expected,UINT code) { if(!expected) ExitProcess(code); }
static unsigned submit(const void *record) { return GuiRequest(NULL,graphics_probe,1,record); }
static void protection(void *addr,ULONG protect,UINT failure)
{
    SIZE_T size=PAGE_BYTES;
    ULONG old;
    require(!NtProtectVirtualMemory(current,&addr,&size,protect,&old),failure);
}
static unsigned allocate(void **address,SIZE_T bytes,ULONG flags)
{
    return (unsigned)NtAllocateVirtualMemory(current,address,0,&bytes,flags,PAGE_READWRITE);
}

void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    if (mode==L'#' || mode==L'$')
    {
        // The root without a provider and the child of an opted-in root both
        // reject the operation before dereferencing this invalid record.
        require(submit((void *)(uintptr_t)0xfffffffffffffff8ull)==STATUS_DISABLED,130);
        ExitProcess(42);
    }
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION child={0};
    WCHAR command[]=L"$";
    require(CreateProcessW(L"C:\\guest-graphics-transfer.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&si,&child),131);
    DWORD child_code=0;
    require(!WaitForSingleObject(child.hProcess,10000) && GetExitCodeProcess(child.hProcess,&child_code) &&
            child_code==42,132);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    require(GuiRequest(NULL,graphics_probe,99,(void *)1)==STATUS_BAD_ARGUMENT,133);
    require(submit((void *)(uintptr_t)0xfffffffffffffff8ull)==STATUS_BAD_ADDRESS,134);

    // Both the record and staging bytes are real AMD64 virtual addresses
    // beyond 4 GiB. Each source page is explicitly committed separately.
    BYTE *base=(BYTE *)(uintptr_t)0x240000000ull;
    require(!allocate((void **)&base,2*PAGE_BYTES,MEM_RESERVE) && (uintptr_t)base>UINT32_MAX,135);
    BYTE *start_page=base,*end_page=base+PAGE_BYTES,*unrelated=NULL;
    require(!allocate((void **)&start_page,PAGE_BYTES,MEM_COMMIT) && start_page==base,136);
    require(!allocate((void **)&unrelated,PAGE_BYTES,MEM_RESERVE|MEM_COMMIT),137);
    require(!allocate((void **)&end_page,PAGE_BYTES,MEM_COMMIT) && end_page==base+PAGE_BYTES,138);
    BYTE *source=base+PAGE_BYTES-4;
    const BYTE bgra[17]={0,0,255,255,0,255,0,255,0xa5,255,0,0,255,0,255,255,255};
    for(UINT i=0;i<sizeof(bgra);++i) source[i]=bgra[i];
    transfer *record=(transfer *)(base+256);
    *record=(transfer){(uintptr_t)source,2,2,9,sizeof(bgra)};
    require(record->source>UINT32_MAX && (uintptr_t)record>UINT32_MAX,139);

    record->bytes=16; // Does not cover both logical rows.
    require(submit(record)==STATUS_BAD_ARGUMENT,140);
    record->bytes=sizeof(bgra);
    record->width=0xffffffffu;
    require(submit(record)==STATUS_BAD_ARGUMENT,141);
    record->width=2;
    record->source=0xfffffffffffffff8ull;
    require(submit(record)==STATUS_BAD_ADDRESS,142);
    record->source=(uintptr_t)source;
    protection(end_page,PAGE_NOACCESS,143);
    require(submit(record)==STATUS_BAD_ADDRESS,144); // Reject the full span, not just its first readable page.
    protection(end_page,PAGE_READONLY,145);
    protection(start_page,PAGE_READONLY,146); // Upload requires read access, not write access.
    require(submit(record)==0,147);
    ExitProcess(42);
}
