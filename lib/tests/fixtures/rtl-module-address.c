typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef unsigned long long UINT_PTR;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void *) RtlPcToFileHeader(void *, void **);
IMPORT(void *) GetModuleHandleW(const WCHAR *);
IMPORT(void *) GetProcAddress(void *, const char *);
IMPORT(void) ExitProcess(ULONG);

static int maps_to(void *pc, void *expected)
{
    void *base = (void *)0xfeed;
    return RtlPcToFileHeader(pc, &base) == expected && base == expected;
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
    void *heap = GetProcAddress(kernel, "GetProcessHeap");
    void *lookup = GetProcAddress(nt, "RtlPcToFileHeader");
    if (!heap || !lookup || !maps_to(heap, kernel) || !maps_to(lookup, nt))
        ExitProcess(4);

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
