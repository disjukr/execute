typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef unsigned long long UINT_PTR;
typedef struct { ULONG begin, end, unwind; } RuntimeFunction;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(RuntimeFunction *) RtlLookupFunctionTable(UINT_PTR, UINT_PTR *, ULONG *);
IMPORT(BYTE *) GetModuleHandleW(const WCHAR *);
IMPORT(BYTE *) LoadLibraryW(const WCHAR *);
IMPORT(void) ExitProcess(ULONG);
extern void unwind_probe(void);

static const ULONG *exception_directory(const BYTE *image)
{
    const ULONG pe = *(const ULONG *)(image + 0x3c);
    // IMAGE_OPTIONAL_HEADER64.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].
    return (const ULONG *)(image + pe + 24 + 112 + 3 * 8);
}

void start(void)
{
    BYTE *image = GetModuleHandleW(0);
    if (!image) ExitProcess(1);
    const ULONG *dir = exception_directory(image);
    if (!dir[0] || dir[1] < sizeof(RuntimeFunction) || dir[1] % sizeof(RuntimeFunction))
        ExitProcess(2);

    unwind_probe();
    UINT_PTR base = 0;
    ULONG len = 0;
    RuntimeFunction *table = RtlLookupFunctionTable((UINT_PTR)unwind_probe, &base, &len);
    if (base != (UINT_PTR)image || len != dir[1] || (const BYTE *)table != image + dir[0])
        ExitProcess(3);
    if (RtlLookupFunctionTable((UINT_PTR)image, &base, &len) != table ||
        base != (UINT_PTR)image || len != dir[1]) ExitProcess(4);

    ULONG pc = (UINT_PTR)unwind_probe - base;
    unsigned found = 0;
    for (ULONG i = 0; i < len / sizeof(*table); ++i)
    {
        if (table[i].begin != pc) continue;
        if (table[i].end <= pc || !table[i].unwind) ExitProcess(5);
        const BYTE *info = image + table[i].unwind;
        // Version 1, a four-byte prologue, and one UNWIND_CODE:
        // UWOP_ALLOC_SMALL for 40 bytes ((OpInfo + 1) * 8).
        if ((info[0] & 7) != 1 || info[1] != 4 || info[2] != 1 || info[4] != 4 || info[5] != 0x42)
            ExitProcess(6);
        ++found;
    }
    if (found != 1) ExitProcess(7);

    // The bundled msvcrt image consists of assembly thunks without unwind tables.
    BYTE *leaf = LoadLibraryW(L"msvcrt.dll");
    if (!leaf || exception_directory(leaf)[0]) ExitProcess(8);
    base = 0;
    len = 0xfeed;
    if (RtlLookupFunctionTable((UINT_PTR)leaf, &base, &len) || base != (UINT_PTR)leaf || len != 0xfeed)
        ExitProcess(9);
    base = 0xfeed;
    len = 0xdead;
    if (RtlLookupFunctionTable((UINT_PTR)&base, &base, &len) || base != 0xfeed || len != 0xdead ||
        RtlLookupFunctionTable(0x7ffe0000, &base, &len) || base != 0xfeed || len != 0xdead)
        ExitProcess(10);
    ExitProcess(42);
}
