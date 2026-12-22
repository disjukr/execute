#include <stddef.h>
#include <stdint.h>
#ifdef BUILD_NATIVE_NTDLL
__declspec(dllexport) unsigned NtQuerySystemInformation(unsigned kind, void *buffer, unsigned size, unsigned *length)
{
    /* Deliberately not a guest implementation. The loader must bind the service. */
    return 0xc0000002;
}
/* This is never executed natively. It verifies the emulator recognizes the
 * exported entry by its code and PC, not its Windows service number. */
__declspec(dllexport) __attribute__((naked)) unsigned NtQuerySystemInformationEx(
    unsigned kind,const void *input,unsigned input_size,void *output,unsigned size,unsigned *length)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234569a,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryInformationProcess(
    void *process, unsigned kind, void *buffer, unsigned size, unsigned *length)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345678,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) unsigned CsrClientConnectToServer(
    const void *directory, unsigned id, void *input, unsigned length, unsigned char *is_server)
{
    return 0xc0000002;
}
__declspec(dllexport) __attribute__((naked)) unsigned NtInitializeNlsFiles(
    void **address, unsigned *lcid, uint64_t *unused)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345679,%eax\n\tsyscall\n\tret");
}
static volatile unsigned guest_ansi;
__declspec(dllexport) void RtlInitNlsTables(uint16_t *ansi,uint16_t *oem,uint16_t *cases,unsigned *info)
{
    *info = ansi && oem && cases && oem[1]==437 && cases[0]==1 ? ansi[1] : 0;
}
__declspec(dllexport) void RtlResetRtlTranslations(const unsigned *info) { guest_ansi = *info; }
__declspec(dllexport) unsigned ProbeAnsiCodePage(void) { return guest_ansi; }
__declspec(dllexport) __attribute__((naked)) unsigned NtGetNlsSectionPtr(
    unsigned type,unsigned codepage,void *reserved,void **address,uintptr_t *size)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567a,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryInformationToken(
    void *token,unsigned kind,void *out,unsigned size,unsigned *used)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567b,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryWnfStateData(
    const void *state,const void *type,const void *scope,unsigned *stamp,void *out,unsigned *size)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567c,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtOpenProcessToken(
    void *process,unsigned access,void **token)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567d,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtCreateSemaphore(
    void **semaphore,unsigned access,const void *attr,int initial,int max)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345697,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtReleaseSemaphore(
    void *semaphore,int count,int *previous)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345698,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtOpenSemaphore(
    void **semaphore,unsigned access,const void *attr)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345696,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtCreateMutant(
    void **mutant,unsigned access,const void *attr,unsigned char owned)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345694,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtReleaseMutant(void *mutant,int *previous)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345695,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtOpenDirectoryObject(
    void **directory, unsigned access, const void *attr)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345693,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtOpenKeyEx(void **key,unsigned access,const void *attr,unsigned options)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345692,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtOpenKey(void **key,unsigned access,const void *attr)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567e,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryValueKey(
    void *key,const void *name,unsigned kind,void *buffer,unsigned capacity,unsigned *length)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234567f,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtSetValueKey(
    void *key,const void *name,unsigned title,unsigned type,const void *data,unsigned size)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x123456a5,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryPerformanceCounter(uint64_t *counter,uint64_t *frequency)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345681,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtProtectVirtualMemory(
    void *process, void **base, uintptr_t *size, unsigned protection, unsigned *previous)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345682,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtTraceEvent(
    void *trace,unsigned flags,unsigned size,const void *buffer)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345691,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtUpdateWnfStateData(
    const void *name,const void *input,unsigned size,const void *type,const void *scope,unsigned stamp,unsigned check)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345699,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryWnfStateNameInformation(
    const void *name,unsigned kind,const void *scope,void *buffer,unsigned size)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345690,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryInformationThread(
    void *handle,unsigned kind,void *buffer,unsigned size,unsigned *returned)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568f,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtDuplicateObject(
    void *source_process,void *handle,void *target_process,void **out,
    unsigned access,unsigned attributes,unsigned flags)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568e,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtCreateSection(
    void **result,unsigned access,const void *attributes,const uint64_t *maximum,
    unsigned protection,unsigned flags,void *file)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568b,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtMapViewOfSection(
    void *section,void *process,void **address,uintptr_t zero_bits,size_t commit,const size_t *offset,
    size_t *size,unsigned inherit,unsigned flags,unsigned protection)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568c,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtUnmapViewOfSection(void *process,void *address)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568d,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtCreateEvent(
    void **handle,unsigned access,const void *attrs,unsigned type,unsigned char initial)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345686,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtSetEvent(void *handle,unsigned *previous)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345687,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtResetEvent(void *handle,unsigned *previous)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345688,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtClearEvent(void *handle)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345689,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtWaitForSingleObject(
    void *handle,unsigned char alertable,const int64_t *timeout)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x1234568a,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtSetInformationProcess(
    void *process,unsigned kind,const void *data,unsigned size)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345685,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryVirtualMemory(
    void *process,const void *address,unsigned kind,void *data,uintptr_t size,uintptr_t *returned)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345684,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryLicenseValue(
    const void *name,unsigned *type,void *data,unsigned size,unsigned *returned)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345683,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) __attribute__((naked)) unsigned NtClose(void *key)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345680,%eax\n\tsyscall\n\tret");
}
__declspec(dllexport) unsigned RtlTlsAlloc(unsigned *index) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlTlsFree(unsigned index) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlTlsSetValue(unsigned index,void *value) { return 0xc0000002; }
__declspec(dllexport) void *RtlAllocateHeap(void *heap, unsigned flags, uintptr_t size) { return 0; }
__declspec(dllexport) void *RtlReAllocateHeap(void *heap, unsigned flags, void *base, uintptr_t size) { return 0; }
__declspec(dllexport) unsigned char RtlFreeHeap(void *heap, unsigned flags, void *base) { return 0; }
__declspec(dllexport) unsigned LdrGetDllHandle(const void *path,unsigned flags,const void *name,void **base) { return 0xc0000002; }
__declspec(dllexport) unsigned LdrLoadDll(const void *path,const unsigned *flags,const void *name,void **base) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlFlsAlloc(void (*fn)(void *),unsigned *out) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlFlsFree(unsigned i) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlFlsGetValue(unsigned i,void **p) { return 0xc0000002; }
__declspec(dllexport) unsigned RtlFlsSetValue(unsigned i,void *p) { return 0xc0000002; }
__declspec(dllexport) unsigned LdrGetProcedureAddressForCaller(void *module,const void *name,unsigned ordinal,
    void **proc,unsigned flags,const void *caller) { return 0xc0000002; }
__declspec(dllexport) uintptr_t RtlSizeHeap(void *heap, unsigned flags, void *base) { return (uintptr_t)-1; }
#else
__declspec(dllimport) unsigned NtInitializeNlsFiles(void **address, unsigned *lcid, uint64_t *unused);
__declspec(dllimport) unsigned ProbeAnsiCodePage(void);
__declspec(dllimport) unsigned NtGetNlsSectionPtr(
    unsigned type,unsigned codepage,void *reserved,void **address,uintptr_t *size);
__declspec(dllimport) unsigned NtQueryInformationToken(
    void *token,unsigned kind,void *out,unsigned size,unsigned *used);
__declspec(dllimport) unsigned NtQueryWnfStateData(
    const void *state,const void *type,const void *scope,unsigned *stamp,void *out,unsigned *size);
__declspec(dllimport) unsigned NtOpenProcessToken(void *process,unsigned access,void **token);
__declspec(dllimport) unsigned NtCreateSemaphore(void **semaphore,unsigned access,const void *attr,int initial,int max);
__declspec(dllimport) unsigned NtReleaseSemaphore(void *semaphore,int count,int *previous);
__declspec(dllimport) void *GetModuleHandleA(const char *name);
__declspec(dllimport) void *GetModuleHandleW(const uint16_t *name);
__declspec(dllimport) void *GetProcAddress(void *module,const char *name);
__declspec(dllimport) unsigned GetModuleFileNameW(void *module,uint16_t *buffer,unsigned size);
__declspec(dllimport) unsigned GetLastError(void);
__declspec(dllimport) void SetLastError(unsigned);
__declspec(dllimport) unsigned NtOpenSemaphore(void **semaphore,unsigned access,const void *attr);
__declspec(dllimport) unsigned NtCreateMutant(void **mutant,unsigned access,const void *attr,unsigned char owned);
__declspec(dllimport) unsigned NtReleaseMutant(void *mutant,int *previous);
__declspec(dllimport) unsigned NtOpenDirectoryObject(void **directory,unsigned access,const void *attr);
__declspec(dllimport) unsigned NtOpenKeyEx(void **key,unsigned access,const void *attr,unsigned options);
__declspec(dllimport) unsigned NtOpenKey(void **key,unsigned access,const void *attr);
__declspec(dllimport) unsigned NtQueryValueKey(void *key,const void *name,unsigned kind,
    void *buffer,unsigned capacity,unsigned *length);
__declspec(dllimport) unsigned NtClose(void *key);
__declspec(dllimport) unsigned NtTraceEvent(
    void *trace,unsigned flags,unsigned size,const void *buffer);
__declspec(dllimport) unsigned NtUpdateWnfStateData(
    const void *name,const void *input,unsigned size,const void *type,const void *scope,unsigned stamp,unsigned check);
__declspec(dllimport) unsigned NtQueryWnfStateNameInformation(
    const void *name,unsigned kind,const void *scope,void *buffer,unsigned size);
__declspec(dllimport) unsigned NtQueryInformationThread(
    void *handle,unsigned kind,void *buffer,unsigned size,unsigned *returned);
__declspec(dllimport) unsigned NtDuplicateObject(
    void *source_process,void *handle,void *target_process,void **out,
    unsigned access,unsigned attributes,unsigned flags);
__declspec(dllimport) unsigned NtCreateSection(
    void **result,unsigned access,const void *attributes,const uint64_t *maximum,
    unsigned protection,unsigned flags,void *file);
__declspec(dllimport) unsigned NtMapViewOfSection(
    void *section,void *process,void **address,uintptr_t zero_bits,size_t commit,const size_t *offset,
    size_t *size,unsigned inherit,unsigned flags,unsigned protection);
__declspec(dllimport) unsigned NtUnmapViewOfSection(void *process,void *address);
__declspec(dllimport) unsigned NtCreateEvent(
    void **handle,unsigned access,const void *attrs,unsigned type,unsigned char initial);
__declspec(dllimport) unsigned NtSetEvent(void *handle,unsigned *previous);
__declspec(dllimport) unsigned NtResetEvent(void *handle,unsigned *previous);
__declspec(dllimport) unsigned NtClearEvent(void *handle);
__declspec(dllimport) unsigned NtWaitForSingleObject(void *handle,unsigned char alertable,const int64_t *timeout);
__declspec(dllimport) unsigned NtSetInformationProcess(
    void *process,unsigned kind,const void *data,unsigned size);
__declspec(dllimport) unsigned NtQueryVirtualMemory(
    void *process,const void *address,unsigned kind,void *data,uintptr_t size,uintptr_t *returned);
__declspec(dllimport) unsigned NtQueryLicenseValue(
    const void *name,unsigned *type,void *data,unsigned size,unsigned *returned);
__declspec(dllimport) unsigned NtProtectVirtualMemory(
    void *process, void **base, uintptr_t *size, unsigned protection, unsigned *previous);
__declspec(dllimport) unsigned NtQueryPerformanceCounter(uint64_t *counter,uint64_t *frequency);
__declspec(dllimport) unsigned RtlTlsAlloc(unsigned *index);
__declspec(dllimport) unsigned RtlTlsFree(unsigned index);
__declspec(dllimport) unsigned RtlTlsSetValue(unsigned index,void *value);
__declspec(dllimport) unsigned TlsAlloc(void);
__declspec(dllimport) int TlsFree(unsigned index);
__declspec(dllimport) void *TlsGetValue(unsigned index);
__declspec(dllimport) int TlsSetValue(unsigned index,void *value);
__declspec(dllimport) void *RtlAllocateHeap(void *heap, unsigned flags, uintptr_t size);
__declspec(dllimport) void *RtlReAllocateHeap(void *heap, unsigned flags, void *base, uintptr_t size);
__declspec(dllimport) unsigned char RtlFreeHeap(void *heap, unsigned flags, void *base);
__declspec(dllimport) unsigned LdrGetDllHandle(const void *path,unsigned flags,const void *name,void **base);
__declspec(dllimport) unsigned LdrLoadDll(const void *path,const unsigned *flags,const void *name,void **base);
__declspec(dllimport) unsigned RtlFlsAlloc(void (*fn)(void *),unsigned *out);
__declspec(dllimport) unsigned RtlFlsFree(unsigned i);
__declspec(dllimport) unsigned RtlFlsGetValue(unsigned i,void **p);
__declspec(dllimport) unsigned RtlFlsSetValue(unsigned i,void *p);
static volatile unsigned fls_seen;
static void fls_callback(void *p) { fls_seen+=(unsigned)(uintptr_t)p; }
__declspec(dllimport) unsigned LdrGetProcedureAddressForCaller(void *module,const void *name,unsigned ordinal,
    void **proc,unsigned flags,const void *caller);
__declspec(dllimport) uintptr_t RtlSizeHeap(void *heap, unsigned flags, void *base);
__declspec(dllimport) unsigned CsrClientConnectToServer(
    const void *directory, unsigned id, void *input, unsigned length, unsigned char *is_server);
static inline uintptr_t peb_address(void) {
    uintptr_t peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    return peb;
}
__declspec(dllimport) unsigned NtQuerySystemInformationEx(
    unsigned kind,const void *input,unsigned input_size,void *output,unsigned size,unsigned *length);
__declspec(dllimport) unsigned NtQueryInformationProcess(
    void *process, unsigned kind, void *buffer, unsigned size, unsigned *length);
__declspec(dllimport) unsigned ZwQuerySystemInformation(unsigned kind, void *buffer, unsigned size, unsigned *length);
unsigned start(void)
{
    uint32_t info[16] = {0};
    unsigned required = 0;
    if (ZwQuerySystemInformation(0, info, sizeof(info), &required) ||
        required != 64 || info[2] != 4096 || info[6] != 65536 || (info[14] & 255) == 0) return 1;
    if (ZwQuerySystemInformation(0, info, 1, &required) != 0xc0000004 || required != 64) return 2;
    if (ZwQuerySystemInformation(0, (void *)0x7ffe0000, 64, 0) != 0xc0000005) return 3;
    if (ZwQuerySystemInformation(123, info, 64, 0) != 0xc0000003) return 4;
    unsigned alignment[2]={0,42};
    if (ZwQuerySystemInformation(58,alignment,3,&required)!=0xc0000004 || required!=4 ||
        ZwQuerySystemInformation(58,0,4,0)!=0xc0000005 ||
        ZwQuerySystemInformation(58,alignment,sizeof(alignment),&required) ||
        required!=4 || alignment[0]!=64 || alignment[1]!=42) return 105;
    uint16_t cpu[6] = {0};
    if (ZwQuerySystemInformation(1, cpu, sizeof(cpu)-1, &required)!=0xc0000004 ||
        required!=sizeof(cpu) || ZwQuerySystemInformation(1, cpu, sizeof(cpu), &required) ||
        cpu[0]!=9 || cpu[1]!=6 || cpu[3]!=(info[14]&255)) return 104;
    unsigned cookie=0, second=0;
    void *current = (void *)-1;
    if (NtQueryInformationProcess(current,36,&cookie,4,&required) ||
        required != 4 || !cookie ||
        NtQueryInformationProcess(current,36,&second,4,0) ||
        cookie != second) return 5;
    if (NtQueryInformationProcess((void *)1,36,&cookie,4,0) != 0xc0000008) return 6;
    if (NtQueryInformationProcess(current,36,&cookie,3,&required) != 0xc0000004 ||
        required != 4) return 7;
    if (NtQueryInformationProcess(current,36,(void *)0x7ffe0000,4,0) != 0xc0000005) return 8;
    if (NtQueryInformationProcess(current,255,&cookie,4,0) != 0xc0000003) return 9;
    uintptr_t input = 0;
    unsigned length = 8;
    unsigned char server = 1;
    if (CsrClientConnectToServer(0,1,&input,length,&server) || server) return 10;
    const uintptr_t *table = *(const uintptr_t * const *)(peb_address()+0x98);
    if (!table || !table[1]) return 11;
    uintptr_t view = *(const uintptr_t *)(peb_address()+0x88);
    uintptr_t origin = *(const uintptr_t *)(peb_address()+0x380);
    const uintptr_t base = view + table[1] - origin;
    const uintptr_t windows = view + *(const uintptr_t *)(base+8) - origin;
    if (*(const uint16_t *)windows != 'C' || *(const uintptr_t *)(base+0x9e8) != table[1]) return 12;
    if (CsrClientConnectToServer(0,2,&input,length,&server) != 0xc00000bb) return 13;
    length = 4;
    if (CsrClientConnectToServer(0,1,&input,length,&server) != 0xc0000004) return 14;
    void *heap = *(void **)(peb_address()+0x30);
    unsigned char *memory = RtlAllocateHeap(heap,8,16);
    if (!memory || memory[0] || memory[15] || RtlSizeHeap(heap,0,memory)!=16) return 15;
    memory[0]=11;
    memory[15]=93;
    memory=RtlReAllocateHeap(heap,8,memory,131072);
    if (!memory || memory[0]!=11 || memory[15]!=93 || memory[16] || memory[131071] ||
        RtlSizeHeap(heap,0,memory)!=131072 || !RtlFreeHeap(heap,0,memory)) return 71;
    void *locale = 0, *again = 0;
    unsigned lcid = 0;
    uint64_t unchanged = 77;
    if (NtInitializeNlsFiles(&locale,&lcid,&unchanged) ||
        !locale || *(const uint32_t *)locale!=32 || lcid!=0x0409 || unchanged!=77) return 16;
    if (NtInitializeNlsFiles(&again,&lcid,0) || again!=locale) return 17;
    if (NtInitializeNlsFiles((void **)0x7ffe0000,&lcid,0)!=0xc0000005) return 18;
    if (ProbeAnsiCodePage()!=1252) return 19;
    void *section = 0;
    uintptr_t section_size=0;
    if (NtGetNlsSectionPtr(11,1252,0,&section,&section_size) || !section ||
        ((const uint16_t *)section)[1]!=1252 || section_size!=4096) return 20;
    if (NtGetNlsSectionPtr(11,0,0,&section,&section_size)!=0xc0000034) return 21;
    if (NtGetNlsSectionPtr(11,1252,0,(void **)0x7ffe0000,&section_size)!=0xc0000005) return 22;
    unsigned token_info=0x12345678, used=99;
    if (NtQueryInformationToken((void *)-4,3,&token_info,4,&used)!=0xc0000023 ||
        token_info!=0x12345678 || used!=16) return 23;
    /* TOKEN_USER contains a pointer back into the caller's own buffer. */
    for (int pseudo=-4; pseudo>=-6; pseudo-=2) {
        struct { void *sid; uint32_t attributes, padding; uint32_t user[7]; } user;
        void *handle=(void *)(intptr_t)pseudo;
        if (NtQueryInformationToken(handle,1,NULL,0,&used)!=0xc0000023 || used!=44 ||
            NtQueryInformationToken(handle,1,&user,sizeof(user),&used) || used!=44 ||
            user.sid!=user.user || user.attributes || user.user[0]!=0x501 ||
            user.user[1]!=0x05000000 || user.user[2]!=21 || user.user[6]!=1000) return 125;
    }
    if (NtQueryInformationToken((void *)1,29,&token_info,4,&used)!=0xc0000008) return 24;
    unsigned elevation=99;
    length=0;
    if (NtQueryInformationToken((void *)-4,20,NULL,0,&length)!=0xc0000023 || length!=4 ||
        NtQueryInformationToken((void *)-4,20,&elevation,4,&length) || elevation || length!=4 ||
        NtQueryInformationToken((void *)-4,18,&elevation,4,&length) || elevation!=1) return 124;
    unsigned stamp=12, state_size=sizeof(token_info);
    const uint64_t unmodeled_wnf=UINT64_C(0x41c6013da3bc2875);
    if (NtQueryWnfStateData(&unmodeled_wnf,0,0,&stamp,&token_info,&state_size)!=0xc00000bb ||
        stamp!=12 || token_info!=0x12345678 || state_size!=sizeof(token_info)) return 25;
    const uint64_t energy_saver_wnf=UINT64_C(0x41c6013da3bc2075);
    const uint64_t dx_database_wnf=UINT64_C(0x41c61629a3bd0075);
    if (NtQueryWnfStateData(&energy_saver_wnf,0,0,&stamp,&token_info,&state_size)!=0xc0000023 ||
        stamp!=1 || token_info!=0x12345678 || state_size!=8) return 25;
    unsigned saver[2]={0};
    if (NtQueryWnfStateData(&energy_saver_wnf,0,0,&stamp,saver,&state_size) ||
        stamp!=1 || state_size!=sizeof(saver) || saver[0]!=1 || saver[1]!=UINT32_MAX) return 25;
    state_size=0;
    if (NtQueryWnfStateData(&dx_database_wnf,0,0,&stamp,0,&state_size) || stamp || state_size) return 25;
    if (NtQueryWnfStateData((void *)1,0,0,&stamp,0,&state_size)!=0xc0000005 || stamp || state_size) return 25;
    uint64_t bno[3]={4,5,6};
    unsigned privileges[4];
    void *token=(void *)0x5678;
    if (NtOpenProcessToken(current,8,&token) || !token || token==(void *)0x5678 ||
        NtQueryInformationToken(token,12,0,0,&used)!=0xc0000023 || used!=4 ||
        NtQueryInformationToken(token,29,&token_info,4,&used) || token_info || used!=4 ||
        NtQueryInformationToken(token,42,&token_info,4,0) || token_info ||
        NtQueryInformationToken(token,44,bno,sizeof(bno),&used) || used!=16 || bno[0] || bno[1] || bno[2]!=6 ||
        NtQueryInformationToken(token,3,&token_info,4,&used)!=0xc0000023 || used!=sizeof(privileges) ||
        NtQueryInformationToken(token,3,privileges,sizeof(privileges),&used) || used!=sizeof(privileges) ||
        privileges[0]!=1 || privileges[1]!=23 || privileges[2] || (privileges[3]&3)!=3 ||
        NtClose(token) || NtClose(token)!=0xc0000008 ||
        NtQueryInformationToken(token,12,&token_info,4,&used)!=0xc0000008 ||
        NtOpenProcessToken(current,0x28,&token) || NtClose(token) ||
        NtOpenProcessToken(current,0x01000008,&token)!=0xc0000022) return 26;
    if (NtOpenProcessToken((void *)1,8,&token)!=0xc0000008) return 27;
    if (NtOpenProcessToken(current,0x02000000,&token) ||
        NtQueryInformationToken(token,12,&token_info,4,&used) || token_info || used!=4 ||
        NtClose(token) || NtOpenProcessToken(current,0x03000008,&token)!=0xc0000022) return 28;
    static const uint16_t path[]=L"\\Registry\\Machine\\Software\\ExecuteProbe";
    static const uint16_t security[]=L"\\Registry\\Machine\\Security";
    static const uint16_t value[]=L"Sample";
    struct string_arg { uint16_t length, max; const uint16_t *value; };
    struct string_arg name={sizeof(path)-2,sizeof(path),path}, val={sizeof(value)-2,sizeof(value),value};
    struct {unsigned length; void *root; struct string_arg *name; unsigned attrs; void *sec,*qos;}
        object={48,0,&name,0x40,0,0};
    void *key=0;
    if (NtOpenKey(&key,0x20019,&object) || !key) return 28;
    unsigned data[4]={0}, written=0;
    if (NtQueryValueKey(key,&val,2,0,0,&written)!=0xc0000023 || written!=16) return 29;
    if (NtQueryValueKey(key,&val,2,data,sizeof(data),&written) ||
        written!=16 || data[1]!=4 || data[2]!=4 || data[3]!=0x87654321) return 30;
    if (NtClose(key)) return 31;
    if (NtQueryValueKey(key,&val,2,data,sizeof(data),&written)!=0xc0000008) return 32;
    if (NtOpenKey(&key,0x2,&object)!=0xc0000022) return 33;
    name=(struct string_arg){sizeof(security)-2,sizeof(security),security};
    if (NtOpenKey(&key,0x20019,&object)!=0xc00000bb) return 34;
    uintptr_t teb;
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
    const uintptr_t *actctx = *(const uintptr_t * const *)(teb + 0x2c8);
    if ((uintptr_t)actctx != teb + 0x290 || actctx[0] ||
        actctx[1] != (uintptr_t)&actctx[1] || actctx[2] != (uintptr_t)&actctx[1]) return 35;
    static const uint16_t dll[] = {'N','t','D','l','l'};
    name=(struct string_arg){sizeof(dll),sizeof(dll),dll};
    void *module=0;
    if (LdrGetDllHandle(0,0,&name,&module) || !module || *(uint16_t *)module!=0x5a4d) return 36;
    name=(struct string_arg){sizeof(value)-2,sizeof(value),value};
    if (LdrGetDllHandle(0,0,&name,&module)!=0xc0000135) return 37;
    if (LdrGetDllHandle(0,0,&name,(void **)0x7ffe0000)!=0xc0000005) return 38;
    static const char symbol[] = "ProbeAnsiCodePage";
    struct { uint16_t length, max; const char *value; } proc_name={sizeof(symbol)-1,sizeof(symbol)-1,symbol};
    void *proc = 0;
    if (LdrGetProcedureAddressForCaller(module,&proc_name,0,&proc,0,start) ||
        !proc || ((unsigned(*)(void))proc)()!=1252) return 39;
    if (LdrGetProcedureAddressForCaller(module,&proc_name,0,&proc,0x80,start)!=0xc00000bb) return 40;
    if (LdrGetProcedureAddressForCaller(module,&proc_name,0,(void **)0x7ffe0000,0,start)!=0xc0000005) return 41;
    uint64_t counter=0,frequency=0,next=0;
    if (NtQueryPerformanceCounter(&counter,&frequency) || !counter || frequency!=1000000 ||
        *(const uint64_t *)0x7ffe0300!=frequency || *(const unsigned char *)0x7ffe03c6) return 43;
    if (NtQueryPerformanceCounter(&next,0) || next<counter) return 44;
    if (NtQueryPerformanceCounter(&counter,(void *)0x7ffe0000)!=0xc0000005) return 45;
    static const uint16_t probe[]=L"systemprobe";
    name=(struct string_arg){sizeof(probe)-2,sizeof(probe),probe};
    void *restricted=0;
    if (LdrLoadDll((void *)0x801,0,&name,&restricted) || !restricted ||
        *(const uint16_t *)restricted!=0x5a4d) return 46;
    void *already_loaded=0;
    if (LdrLoadDll((void *)0x401,0,&name,&already_loaded) || already_loaded!=restricted ||
        LdrLoadDll((void *)0x2001,0,&name,&restricted)!=0xc00000bb) return 47;
    unsigned first=0,second_slot=0;
    void *value_ptr=(void *)1;
    if (RtlFlsAlloc(fls_callback,&first) || !first || RtlFlsAlloc(0,&second_slot) ||
        !second_slot || first==second_slot || RtlFlsGetValue(first,&value_ptr) || value_ptr) return 48;
    if (RtlFlsAlloc(fls_callback,(void *)0x7ffe0000)!=0xc0000005 ||
        RtlFlsGetValue(first,(void *)0x7ffe0000)!=0xc0000005) return 49;
    if (RtlFlsSetValue(first,(void *)34) || RtlFlsSetValue(second_slot,(void *)11) ||
        RtlFlsGetValue(first,&value_ptr) || value_ptr!=(void *)34 ||
        RtlFlsGetValue(second_slot,&value_ptr) || value_ptr!=(void *)11) return 50;
    if (RtlFlsFree(first) || fls_seen!=34 || RtlFlsFree(first)!=0xc000000d ||
        RtlFlsFree(second_slot) || fls_seen!=34) return 51;
    void *protect_base=(void *)0x7ffe0000;
    uintptr_t protect_size=4096;
    unsigned previous=0;
    if (NtProtectVirtualMemory(current,&protect_base,&protect_size,4,&previous)!=0xc0000045 ||
        protect_base!=(void *)0x7ffe0000 || protect_size!=4096 || previous) return 52;
    if (NtProtectVirtualMemory(current,&protect_base,&protect_size,2,(void *)0x7ffe0000)!=0xc0000005)
        return 53;
    static const uint16_t policy[]=L"Example-FeaturePolicy";
    name=(struct string_arg){sizeof(policy)-2,sizeof(policy),policy};
    unsigned policy_type=99, policy_value=100, policy_size=101;
    if (NtQueryLicenseValue(&name,&policy_type,&policy_value,4,&policy_size)!=0xc00000bb ||
        policy_type!=99 || policy_value!=100 || policy_size!=101) return 54;
    struct { uintptr_t base, size; unsigned flags, padding; } image={0};
    uintptr_t image_bytes=0, code=(uintptr_t)&start;
    if (NtQueryVirtualMemory(current,&start,6,&image,sizeof(image),&image_bytes) ||
        image_bytes!=24 || !image.base || image.base>code || code-image.base>=image.size ||
        image.flags || image.padding) return 55;
    if (NtQueryVirtualMemory(current,&start,6,&image,23,&image_bytes)!=0xc0000004 ||
        NtQueryVirtualMemory(current,&start,6,&image,sizeof(image),(void *)0x7ffe0000)!=0xc0000005 ||
        NtQueryVirtualMemory(current,(void *)0x100,6,&image,sizeof(image),0)!=0xc0000141 ||
        NtQueryVirtualMemory(0,&start,6,&image,sizeof(image),0)!=0xc0000008 ||
        NtQueryVirtualMemory(current,&start,0,&image,sizeof(image),0)!=0xc0000004) return 56;
    uint64_t fault_info=0x12345;
    if (NtSetInformationProcess(current,63,&fault_info,sizeof(fault_info))!=0xc0000003 ||
        fault_info!=0x12345 || NtSetInformationProcess(0,63,&fault_info,8)!=0xc0000008)
        return 57;
    void *event=0, *automatic=0, *readonly=0;
    int64_t zero=0;
    unsigned before=2;
    struct { uint64_t size,root,name,flags,security,qos; } event_attributes={48,0,0,2,0,0};
    if (NtCreateEvent(&event,0x1f0003,&event_attributes,0,0) || !event ||
        NtWaitForSingleObject(event,0,&zero)!=0x102 ||
        NtSetEvent(event,&before) || before ||
        NtWaitForSingleObject(event,0,&zero) || NtWaitForSingleObject(event,0,&zero) ||
        NtResetEvent(event,&before) || before!=1 ||
        NtWaitForSingleObject(event,0,&zero)!=0x102 ||
        NtSetEvent(event,0) || NtClearEvent(event) ||
        NtWaitForSingleObject(event,0,&zero)!=0x102 || NtClose(event)) return 58;
    if (NtCreateEvent(&automatic,0x00100002,0,1,1) ||
        NtWaitForSingleObject(automatic,0,&zero) ||
        NtWaitForSingleObject(automatic,0,&zero)!=0x102 ||
        NtClose(automatic) || NtClose(automatic)!=0xc0000008) return 59;
    if (NtCreateEvent(&readonly,0x00100000,0,1,1) ||
        NtSetEvent(readonly,0)!=0xc0000022 || NtClose(readonly) ||
        NtCreateEvent((void *)0x7ffe0000,0x1f0003,0,0,0)!=0xc0000005 ||
        NtCreateEvent(&event,0x1f0003,0,2,0)!=0xc000000d) return 60;
    event_attributes.name=1;
    if (NtCreateEvent(&event,0x1f0003,&event_attributes,0,0)!=0xc0000005) return 61;
    void *shared_section=0,*write_view=0,*read_view=0;
    uint64_t shared_section_size=1648;
    size_t write_size=0, read_size=0;
    event_attributes.name=0;
    if (NtCreateSection(&shared_section,0xf0007,&event_attributes,&shared_section_size,4,0x08000000,0) ||
        NtMapViewOfSection(shared_section,current,&write_view,0,0,0,&write_size,2,0,4) ||
        NtMapViewOfSection(shared_section,current,&read_view,0,0,0,&read_size,2,0,2) ||
        !write_view || !read_view || write_view==read_view ||
        write_size!=4096 || read_size!=4096 || *(volatile uint64_t *)read_view) return 62;
    *(volatile uint64_t *)write_view=0x12345678;
    if (*(volatile uint64_t *)read_view!=0x12345678 ||
        NtProtectVirtualMemory(current,&read_view,&read_size,4,&previous)!=0xc0000045 ||
        NtMapViewOfSection(shared_section,0,&read_view,0,0,0,&read_size,2,0,2)!=0xc0000008 ||
        NtClose(shared_section) || NtClose(shared_section)!=0xc0000008) return 63;
    void *closed_view=0;
    size_t closed_size=0;
    if (NtMapViewOfSection(shared_section,current,&closed_view,0,0,0,&closed_size,2,0,4)!=0xc0000008 ||
        NtUnmapViewOfSection(current,write_view) || *(volatile uint64_t *)read_view!=0x12345678 ||
        NtUnmapViewOfSection(current,(char *)read_view+8) ||
        NtUnmapViewOfSection(current,read_view)!=0xc0000019) return 64;
    if (NtCreateSection(&shared_section,4,0,&shared_section_size,2,0x08000000,0) ||
        NtMapViewOfSection(shared_section,current,&closed_view,0,0,0,&closed_size,2,0,4)!=0xc0000022 ||
        NtClose(shared_section) || NtCreateSection(&shared_section,4,0,&shared_section_size,2,0x08000000,(void *)1)!=0xc0000008)
        return 65;
    void *duplicated=0;
    if (NtDuplicateObject(current,current,current,&duplicated,0x00100000,2,0) ||
        !duplicated || duplicated==current || NtWaitForSingleObject(duplicated,0,&zero)!=0x102 ||
        NtClose(duplicated) || NtClose(duplicated)!=0xc0000008 ||
        NtDuplicateObject(current,current,0,&duplicated,0x00100000,0,0)!=0xc0000008 ||
        NtDuplicateObject(current,(void *)1,current,&duplicated,0x00100000,0,0)!=0xc0000008 ||
        NtDuplicateObject(current,current,current,&duplicated,0x80000000,0,0)!=0xc0000022)
        return 66;
    struct { unsigned status, pad; uintptr_t teb,pid,tid,mask; int priority,base_priority; } thread_info;
    unsigned thread_size=0;
    if (NtQueryInformationThread((void *)-2,0,&thread_info,sizeof(thread_info),&thread_size) ||
        thread_size!=48 || thread_info.teb!=teb || !thread_info.mask ||
        thread_info.status!=0x103 || thread_info.pad || thread_info.priority!=8 ||
        thread_info.base_priority!=8) return 67;
    if (NtQueryInformationThread(current,0,&thread_info,48,0)!=0xc0000008 ||
        NtQueryInformationThread((void *)-2,1,&thread_info,48,0)!=0xc0000003 ||
        NtQueryInformationThread((void *)-2,0,&thread_info,48,(void *)0x7ffe0000)!=0xc0000005)
        return 68;
    uint64_t wnf_name=0;
    unsigned wnf_exists=17;
    if (NtQueryWnfStateNameInformation(&wnf_name,0,0,&wnf_exists,4)!=0xc00000bb || wnf_exists!=17)
        return 69;
    if (NtUpdateWnfStateData(&wnf_name,&wnf_exists,4,0,0,0,0)!=0xc00000bb || wnf_exists!=17)
        return 86;
    if (NtTraceEvent((void *)1,0,4,&wnf_exists)!=0xc00000bb || wnf_exists!=17)
        return 70;
    name=(struct string_arg){sizeof(path)-2,sizeof(path),path};
    object.name=&name;
    key=0;
    if (NtOpenKeyEx(&key,0x20019,&object,0) || !key || NtClose(key) ||
        NtOpenKeyEx(&key,2,&object,0)!=0xc0000022 ||
        NtOpenKeyEx(&key,0x20019,&object,8)!=0xc00000bb) return 72;
    name=(struct string_arg){sizeof(security)-2,sizeof(security),security};
    if (NtOpenKeyEx(&key,0x20019,&object,0)!=0xc00000bb) return 73;
    static const uint16_t base_directory[]=L"\\basenamedobjects";
    name=(struct string_arg){sizeof(base_directory)-2,sizeof(base_directory),base_directory};
    void *directory=0;
    if (NtOpenDirectoryObject(&directory,15,&object) || !directory ||
        NtSetEvent(directory,0)!=0xc0000024 || NtClose(directory) ||
        NtClose(directory)!=0xc0000008 ||
        NtOpenDirectoryObject(&directory,0x80000000,&object)!=0xc0000022) return 74;
    name=(struct string_arg){sizeof(security)-2,sizeof(security),security};
    if (NtOpenDirectoryObject(&directory,15,&object)!=0xc0000034) return 75;
    name=(struct string_arg){sizeof(base_directory)-2,sizeof(base_directory),base_directory};
    if (NtOpenDirectoryObject(&directory,15,&object)) return 76;
    static const uint16_t lock_name[]=L"Local\\ExecuteGuestMutex";
    name=(struct string_arg){sizeof(lock_name)-2,sizeof(lock_name),lock_name};
    object.root=directory; object.attrs=0x80;
    void *mutex=0,*second_mutex=0;
    int mutex_count=0;
    if (NtCreateMutant(&mutex,0x1f0001,&object,1) || !mutex ||
        NtCreateMutant(&second_mutex,0x1f0001,&object,0)!=0x40000000 || !second_mutex ||
        NtWaitForSingleObject(second_mutex,0,&zero) ||
        NtReleaseMutant(mutex,&mutex_count) || mutex_count!=2 ||
        NtReleaseMutant(second_mutex,&mutex_count) || mutex_count!=1 ||
        NtReleaseMutant(second_mutex,0)!=0xc0000046 ||
        NtClose(mutex) || NtClose(second_mutex)) return 77;
    void *semaphore=(void *)123;
    if (NtCreateMutant(&mutex,0x1f0001,&object,0)) return 78;
    object.attrs=0;
    if (NtOpenSemaphore(&semaphore,0x1f0003,&object)!=0xc0000024 ||
        semaphore!=(void *)123 || NtClose(mutex) ||
        NtOpenSemaphore(&semaphore,0x1f0003,&object)!=0xc0000034 ||
        semaphore!=(void *)123) return 79;
    void *second_semaphore=0;
    int sem_count=-1;
    if (NtCreateSemaphore(&semaphore,0x1f0003,&object,1,2) ||
        NtOpenSemaphore(&second_semaphore,0x1f0003,&object) ||
        NtWaitForSingleObject(second_semaphore,0,&zero) ||
        NtWaitForSingleObject(semaphore,0,&zero)!=0x102 ||
        NtReleaseSemaphore(semaphore,2,&sem_count) || sem_count!=0 ||
        NtReleaseSemaphore(semaphore,1,&sem_count)!=0xc0000047 ||
        NtWaitForSingleObject(semaphore,0,&zero) || NtWaitForSingleObject(second_semaphore,0,&zero) ||
        NtWaitForSingleObject(second_semaphore,0,&zero)!=0x102 ||
        NtClose(second_semaphore) || NtClose(semaphore) || NtClose(directory)) return 80;
    static const uint16_t expected_exe[]=L"D:\\Apps\\Fixture.exe";
    static const uint16_t expected_ntdll[]=L"C:\\Windows\\System32\\ntdll.dll";
    uint16_t full[260];
    if (GetModuleFileNameW(0,full,260)!=sizeof(expected_exe)/2-1) return 81;
    for (unsigned i=0;i<sizeof(expected_exe)/2;i++) if (full[i]!=expected_exe[i]) return 82;
    if (GetModuleFileNameW(module,full,260)!=sizeof(expected_ntdll)/2-1) return 83;
    for (unsigned i=0;i<sizeof(expected_ntdll)/2;i++) if (full[i]!=expected_ntdll[i]) return 84;
    if (GetModuleFileNameW(module,full,4)!=4 || full[0]!='C' || full[3] ||
        GetLastError()!=122 || GetModuleFileNameW((void *)1,full,260) || GetLastError()!=126) return 85;
    if (GetModuleHandleA("NTDLL.DLL")!=module || GetModuleHandleW(L"ntdll.dll")!=module ||
        !GetModuleHandleA(0) || GetModuleHandleA(0)!=GetModuleHandleW(0) ||
        GetModuleHandleA("this-module-was-never-loaded.dll") || GetLastError()!=126 ||
        !GetProcAddress(module,"RtlReAllocateHeap") || GetProcAddress(module,"NotAnExport")) return 87;
    uint16_t processor_group=0;
    unsigned processor_bytes=0;
    struct { uint64_t mask; unsigned type,padding; uint64_t data[2]; } topology[3];
    if (NtQuerySystemInformationEx(73,&processor_group,2,0,0,&processor_bytes)!=0xc0000004 ||
        processor_bytes!=sizeof(topology) ||
        NtQuerySystemInformationEx(73,&processor_group,2,topology,sizeof(topology),&processor_bytes) ||
        topology[0].mask!=1 || topology[0].type!=0 || topology[1].mask!=1 || topology[1].type!=1 ||
        topology[2].mask!=1 || topology[2].type!=3) return 88;
    processor_group=1;
    if (NtQuerySystemInformationEx(73,&processor_group,2,topology,sizeof(topology),0)!=0xc000000d)
        return 89;
    unsigned dynamic[66],native_slot=0;
    if (RtlTlsAlloc((void *)0x7ffe0000)!=0xc0000005 || RtlTlsAlloc(&native_slot) || !native_slot ||
        RtlTlsSetValue(native_slot,(void *)17) || TlsGetValue(native_slot)!=(void *)17 || GetLastError() ||
        RtlTlsFree(native_slot) || RtlTlsFree(native_slot)!=0xc000000d) return 90;
    for (unsigned i=0;i<66;i++) {
        dynamic[i]=TlsAlloc();
        if (dynamic[i]==~0u || TlsGetValue(dynamic[i]) || !TlsSetValue(dynamic[i],(void *)(uintptr_t)(i+1)))
            return 91;
    }
    if (dynamic[65]<64 || TlsGetValue(dynamic[65])!=(void *)66 || !TlsFree(dynamic[65])) return 92;
    unsigned reused=TlsAlloc();
    if (reused!=dynamic[65] || TlsGetValue(reused)) return 93;
    for (unsigned i=0;i<66;i++) if (!TlsFree(dynamic[i])) return 94;
    /* Reading a slot only checks the TEB array bounds. A released slot is
     * cleared, and a NULL value in either array still clears LastError. */
    SetLastError(1234);
    if (TlsGetValue(dynamic[0]) || GetLastError()) return 95;
    SetLastError(1234);
    if (TlsGetValue(dynamic[65]) || GetLastError()) return 96;
    if (TlsGetValue(~0u) || GetLastError()!=87) return 97;
    return 42;
}
#endif
