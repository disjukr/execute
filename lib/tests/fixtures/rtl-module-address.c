#include "guest-nt-services.h"
typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef unsigned long long UINT_PTR;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void *) RtlPcToFileHeader(void *, void **);
IMPORT(void *) RtlFindExportedRoutineByName(void *, const char *);
IMPORT(BYTE *) RtlGetCurrentPeb(void);
IMPORT(void *) GetModuleHandleW(const WCHAR *);
IMPORT(ULONG) GetModuleFileNameW(void *, WCHAR *, ULONG);
IMPORT(ULONG) GetSystemDirectoryW(WCHAR *, ULONG);
IMPORT(int) lstrcmpiW(const WCHAR *, const WCHAR *);
IMPORT(void *) GetProcAddress(void *, const char *);
IMPORT(void) ExitProcess(ULONG);

/* Exercise only the generated Execute ABI. The process query also tests a
 * PE forwarder, its fifth argument, and return to the caller's instruction
 * after the service, independent of the normal ntdll import thunk. */
#define STRING_INNER(x) #x
#define STRING(x) STRING_INNER(x)
__attribute__((naked)) static ULONG guest_time(UINT_PTR *out)
{
    __asm__("movq %rcx,%r10\n\tmovl $" STRING(GUEST_ZwQuerySystemTime) ",%eax\n\tsyscall\n\tret");
}
__attribute__((naked)) static ULONG guest_query(void *process,ULONG cls,ULONG *out,ULONG size,ULONG *returned)
{
    __asm__("movq %rcx,%r10\n\tmovl $" STRING(GUEST_ZwQueryInformationProcess)
            ",%eax\n\tsyscall\n\txorl $0x1234,%eax\n\tret");
}

static int check_guest_services(void *nt)
{
    ULONG (*query)(void *,ULONG,ULONG *,ULONG,ULONG *)=GetProcAddress(nt,"NtQueryInformationProcess");
    ULONG a=99,b=98,len=0;
    UINT_PTR time=0;
    if (guest_time(&time) || !time || !query || query((void *)-1,12,&a,sizeof(a),0)) return 0;
    if (guest_query((void *)-1,12,&b,sizeof(b),&len)!=0x1234 || a!=b || len!=sizeof(b)) return 0;
    return guest_query((void *)-1,12,&b,1,&len)==(0xc0000004u^0x1234u);
}

static int in_system_directory(void *module, const WCHAR *leaf)
{
    WCHAR path[260], expected[260];
    ULONG n = GetSystemDirectoryW(expected, 260);
    if (!module || !n || n >= 259 || !GetModuleFileNameW(module, path, 260)) return 0;
    expected[n++] = '\\';
    while (*leaf && n < 259) expected[n++] = *leaf++;
    expected[n] = 0;
    return !*leaf && !lstrcmpiW(path, expected);
}

static int bootstrap_order(void *nt, void *base, void *kernel)
{
    // AMD64 PEB.Ldr and PEB_LDR_DATA.InInitializationOrderModuleList.
    BYTE *ldr = *(BYTE **)(RtlGetCurrentPeb() + 0x18);
    BYTE *head = ldr + 0x30;
    int phase = 0;
    for (BYTE *link = *(BYTE **)head; link != head; link = *(BYTE **)link) {
        void *module = *(void **)(link + 0x10); // DllBase relative to the list link
        if (!phase && module != nt) return 0;
        if (module == nt && phase++ != 0) return 0;
        if (module == base && phase++ != 1) return 0;
        if (module == kernel && phase++ != 2) return 0;
    }
    return phase == 3;
}

static int check_nt_aliases(BYTE *nt)
{
    const ULONG pe=*(const ULONG *)(nt+0x3c);
    const BYTE *exports=nt+*(const ULONG *)(nt+pe+24+112);
    const ULONG count=*(const ULONG *)(exports+24);
    const ULONG *names=(const ULONG *)(nt+*(const ULONG *)(exports+32));
    unsigned pairs=0;
    for (ULONG i=0;i<count;i++) {
        const char *name=(const char *)(nt+names[i]);
        if (name[0]!='N' || name[1]!='t' || name[2]<'A' || name[2]>'Z') continue;
        char zw[128]={'Z','w'};
        for (unsigned j=2;;j++) {
            if (j==sizeof(zw)) return 0;
            if (!(zw[j]=name[j])) break;
        }
        void *target=GetProcAddress(nt,name);
        if (!target || GetProcAddress(nt,zw)!=target) return 0;
        pairs++;
    }
    return pairs>=120;
}

static int maps_to(void *pc, void *expected)
{
    void *base = (void *)0xfeed;
    return RtlPcToFileHeader(pc, &base) == expected && base == expected;
}

static int direct_export(void *module, const char *name)
{
    void *address = GetProcAddress(module, name);
    return address && address == RtlFindExportedRoutineByName(module, name) &&
           maps_to(address, module);
}

void start(void)
{
    BYTE *image = GetModuleHandleW(0);
    if (!image || !maps_to((void *)start, image) || !maps_to(image, image))
        ExitProcess(1);

    const ULONG pe = *(const ULONG *)(image + 0x3c);
    const ULONG loaded_size = *(const ULONG *)(image + pe + 24 + 56);
    if (!loaded_size || !maps_to(image + loaded_size - 1, image) ||
        !maps_to((void *)((UINT_PTR)image + loaded_size), 0))
        ExitProcess(2);

    void *kernel = GetModuleHandleW(L"kernel32.dll");
    void *nt = GetModuleHandleW(L"ntdll.dll");
    if (!kernel || !nt || kernel == nt || kernel == image || nt == image) ExitProcess(3);
    void *base = GetModuleHandleW(L"kernelbase.dll");
    if (!in_system_directory(nt, L"ntdll.dll") ||
        !in_system_directory(base, L"kernelbase.dll") ||
        !in_system_directory(kernel, L"kernel32.dll")) ExitProcess(12);
    if (!bootstrap_order(nt, base, kernel)) ExitProcess(13);
    if (!check_nt_aliases(nt)) ExitProcess(14);
    if (!check_guest_services(nt)) ExitProcess(15);
    void *heap = GetProcAddress(kernel, "GetProcessHeap");
    void *lookup = GetProcAddress(nt, "RtlPcToFileHeader");
    if (!heap || !lookup || !maps_to(heap, kernel) || !maps_to(lookup, nt))
        ExitProcess(4);

    // Imports and dynamically resolved addresses must still be inside their
    // defining PE even when the implementation delegates to a guest service.
    if (!direct_export(kernel, "GetProcAddress") ||
        !direct_export(kernel, "GetModuleHandleW") ||
        !direct_export(kernel, "GetModuleFileNameW") ||
        !direct_export(kernel, "TlsGetValue") ||
        (void *)GetProcAddress != GetProcAddress(kernel, "GetProcAddress") ||
        (void *)GetModuleHandleW != GetProcAddress(kernel, "GetModuleHandleW"))
        ExitProcess(9);
    if (!direct_export(nt, "LdrGetProcedureAddress") ||
        !direct_export(nt, "RtlFlsGetValue") ||
        !direct_export(nt, "RtlAllocateHeap") ||
        !direct_export(nt, "NtQuerySystemInformation") ||
        !direct_export(nt, "ZwQuerySystemInformation"))
        ExitProcess(10);
    // HeapAlloc is forwarded. Resolve the address in its destination.
    if (GetProcAddress(kernel, "HeapAlloc") != GetProcAddress(nt, "RtlAllocateHeap"))
        ExitProcess(11);

    // A mapped non-image page or stack address is still a loader-index miss.
    int local = 0;
    if (!maps_to((void *)0x7ffe0000, 0) || !maps_to(&local, 0) || !maps_to(0, 0))
        ExitProcess(5);
    ULONG (__stdcall *lock)(ULONG, ULONG *, UINT_PTR *) = GetProcAddress(nt, "LdrLockLoaderLock");
    ULONG (__stdcall *unlock)(ULONG, UINT_PTR) = GetProcAddress(nt, "LdrUnlockLoaderLock");
    ULONG disposition = 99;
    UINT_PTR cookie = 1, nested = 0;
    if (!lock || !unlock || lock(4, &disposition, &cookie) != 0xc00000ef ||
        disposition || cookie || lock(2, 0, &cookie) != 0xc00000f0 ||
        lock(0, &disposition, 0) != 0xc00000f1) ExitProcess(6);
    if (lock(0, 0, &cookie) || !cookie || !maps_to(lookup, nt) ||
        lock(2, &disposition, &nested) || disposition != 1 || !nested)
        ExitProcess(7);
    if (unlock(0, nested + 1) != 0xc00000f0 || unlock(0, nested) ||
        unlock(0, cookie) || unlock(0, 0)) ExitProcess(8);
    ExitProcess(42);
}
