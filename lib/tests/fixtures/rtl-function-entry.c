typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef unsigned long long UINT_PTR;
typedef struct { ULONG begin, end, unwind; } RuntimeFunction;
typedef RuntimeFunction *(__stdcall *TableCallback)(UINT_PTR, void *);

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(RuntimeFunction *) RtlLookupFunctionTable(UINT_PTR, UINT_PTR *, ULONG *);
IMPORT(RuntimeFunction *) RtlLookupFunctionEntry(UINT_PTR, UINT_PTR *, void *);
IMPORT(BYTE) RtlAddFunctionTable(RuntimeFunction *, ULONG, UINT_PTR);
IMPORT(BYTE) RtlDeleteFunctionTable(RuntimeFunction *);
IMPORT(ULONG) RtlAddGrowableFunctionTable(void **, RuntimeFunction *, ULONG, ULONG, UINT_PTR, UINT_PTR);
IMPORT(void) RtlGrowFunctionTable(void *, ULONG);
IMPORT(void) RtlDeleteGrowableFunctionTable(void *);
IMPORT(BYTE) RtlInstallFunctionTableCallback(UINT_PTR, UINT_PTR, ULONG, TableCallback, void *, const WCHAR *);
IMPORT(ULONG) NtAllocateVirtualMemory(void *, void **, UINT_PTR, UINT_PTR *, ULONG, ULONG);
IMPORT(ULONG) NtFreeVirtualMemory(void *, void **, UINT_PTR *, ULONG);
IMPORT(void) ExitProcess(ULONG);
extern void unwind_probe(void);

typedef struct {
    UINT_PTR expected_pc;
    RuntimeFunction *record;
    unsigned calls;
} Context;

static RuntimeFunction *__stdcall entry_callback(UINT_PTR pc, void *opaque)
{
    Context *ctx = opaque;
    ++ctx->calls;
    return pc == ctx->expected_pc ? ctx->record : 0;
}

static int lookup(UINT_PTR pc, RuntimeFunction *expected, UINT_PTR image, UINT_PTR expected_base)
{
    UINT_PTR base = image;
    return RtlLookupFunctionEntry(pc, &base, 0) == expected && base == expected_base;
}

void start(void)
{
    UINT_PTR pc = (UINT_PTR)unwind_probe, base;
    ULONG bytes;
    RuntimeFunction *image = RtlLookupFunctionTable(pc, &base, &bytes);
    if (!image || !bytes) ExitProcess(1);
    while (bytes >= sizeof(*image) && base + image->begin != pc)
        ++image, bytes -= sizeof(*image);
    if (!bytes || !lookup(pc, image, 0, base) || !lookup(pc + 1, image, 0, base))
        ExitProcess(2);

    void *mapped = 0;
    UINT_PTR size = 0x1000;
    void *self = (void *)~0ULL;
    if (NtAllocateVirtualMemory(self, &mapped, 0, &size, 0x3000, 4) || !mapped || size < 0x1000)
        ExitProcess(3);
    base = (UINT_PTR)mapped;
    RuntimeFunction entries[2] = {{0x100, 0x120, 0x900}, {0x200, 0x220, 0xa01}};
    RuntimeFunction *chained = (RuntimeFunction *)(base + 0xa00);
    chained->begin = 0x200;
    chained->end = 0x220;
    chained->unwind = 0x904;
    ((BYTE *)mapped)[0x900] = 1; /* AMD64 UNWIND_INFO version 1, no unwind codes. */
    ((BYTE *)mapped)[0x904] = 1;

    if (!RtlAddFunctionTable(entries, 2, base) ||
        !lookup(base + 0x100, entries, 0x55, base) ||
        !lookup(base + 0x11f, entries, 0x55, base) ||
        !lookup(base + 0x120, 0, 0x55, 0x55) ||
        !lookup(base + 0x200, chained, 0x55, base) ||
        !lookup(base + 0x220, 0, 0x55, 0)) ExitProcess(4);
    if (!RtlDeleteFunctionTable(entries) || RtlDeleteFunctionTable(entries) ||
        !lookup(base + 0x100, 0, 0x55, 0)) ExitProcess(5);

    void *growable = 0;
    if (RtlAddGrowableFunctionTable(&growable, entries, 1, 2, base, base + 0x800) || !growable ||
        !lookup(base + 0x105, entries, 0, base) || !lookup(base + 0x209, 0, 0x55, 0x55))
        ExitProcess(6);
    RtlGrowFunctionTable(growable, 3);
    if (!lookup(base + 0x209, 0, 0x55, 0x55)) ExitProcess(7);
    RtlGrowFunctionTable(growable, 2);
    RtlGrowFunctionTable(growable, 1);
    if (!lookup(base + 0x209, chained, 0, base)) ExitProcess(8);
    RtlDeleteGrowableFunctionTable(growable);
    if (!lookup(base + 0x209, 0, 0x55, 0)) ExitProcess(9);

    Context ctx = {base + 0x101, entries, 0};
    if (RtlInstallFunctionTableCallback(base, base, 0x800, entry_callback, &ctx, 0) ||
        !RtlInstallFunctionTableCallback(base | 3, base, 0x800, entry_callback, &ctx, 0) ||
        !lookup(base + 0x101, entries, 0x55, base) ||
        !lookup(base + 0x102, 0, 0x55, 0) || ctx.calls != 2)
        ExitProcess(10);
    if (!RtlDeleteFunctionTable((RuntimeFunction *)(base | 3)) ||
        !lookup(base + 0x101, 0, 0x55, 0) || ctx.calls != 2) ExitProcess(11);

    size = 0;
    if (NtFreeVirtualMemory(self, &mapped, &size, 0x8000)) ExitProcess(12);
    ExitProcess(42);
}
