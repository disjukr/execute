#include <windows.h>
#include <ntstatus.h>

__declspec(dllimport) BOOLEAN WINAPI RtlLockHeap(HANDLE);
__declspec(dllimport) BOOLEAN WINAPI RtlUnlockHeap(HANDLE);
__declspec(dllimport) BYTE * WINAPI RtlGetCurrentPeb(void);
__declspec(dllimport) NTSTATUS WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);

#define KIB 1024u
#define PREV_ERR 0xbeb01234u

static BOOL matches(DWORD error, NTSTATUS status)
{
    return GetLastError() == error && RtlGetLastNtStatus() == status;
}

static void set_previous(void)
{
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_OBJECT_NAME_NOT_FOUND);
    SetLastError(PREV_ERR);
}

static SIZE_T compact(HANDLE heap, DWORD flags, DWORD error, NTSTATUS status, BOOL *ok)
{
    set_previous();
    SIZE_T actual = HeapCompact(heap, flags);
    *ok = matches(error, status);
    return actual;
}

static BOOL largest_walk(HANDLE heap, SIZE_T *largest, SIZE_T *reserved)
{
    PROCESS_HEAP_ENTRY block = {0};
    *largest = *reserved = 0;
    for (int iter = 0; iter < 1024; iter++)
    {
        if (!HeapWalk(heap, &block)) return GetLastError() == ERROR_NO_MORE_ITEMS;
        if (!block.wFlags && block.cbData > *largest) *largest = block.cbData;
        if (block.wFlags == PROCESS_HEAP_UNCOMMITTED_RANGE) *reserved += block.cbData;
    }
    return FALSE;
}

static BOOL check(HANDLE heap, SIZE_T *real)
{
    SIZE_T observed, reserved;
    BOOL ok;
    *real = compact(heap, 0, PREV_ERR, STATUS_OBJECT_NAME_NOT_FOUND, &ok);
    return ok && largest_walk(heap, &observed, &reserved) && observed == *real &&
        reserved >= 256*KIB && *real < reserved;
}

static BOOL expect_failure(HANDLE heap, DWORD flags, DWORD error, NTSTATUS status)
{
    BOOL ok;
    SIZE_T value = compact(heap, flags, error, status, &ok);
    return !value && ok;
}

struct contention { HANDLE heap; volatile LONG stage; };

static ULONGLONG stamp(void)
{
    FILETIME file;
    GetSystemTimeAsFileTime(&file);
    return ((ULONGLONG)file.dwHighDateTime << 32) | file.dwLowDateTime;
}

static BOOL wait_stage(struct contention *test, LONG expected)
{
    const ULONGLONG start = stamp();
    do {
        if (InterlockedCompareExchange(&test->stage, 0, 0) == expected) return TRUE;
        YieldProcessor();
    } while (stamp() - start < 30000000);
    return FALSE;
}

static DWORD WINAPI target_contender(void *opaque)
{
    return expect_failure(opaque, 0, ERROR_BUSY, STATUS_DEVICE_BUSY) ? 42 : 1;
}

static DWORD WINAPI registry_contender(void *opaque)
{
    struct contention *test = opaque;
    if (!RtlLockHeap(test->heap)) return 1;
    InterlockedExchange(&test->stage, 1);
    if (!wait_stage(test, 2)) return 2;
    BOOL observed = expect_failure(test->heap, 0, ERROR_BUSY, STATUS_DEVICE_BUSY);
    InterlockedExchange(&test->stage, observed ? 3 : 4);
    if (!RtlUnlockHeap(test->heap)) return 3;
    return observed ? 42 : 4;
}

static BOOL joined(HANDLE thread)
{
    DWORD code;
    return thread && WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0 &&
        GetExitCodeThread(thread, &code) && code == 42 && CloseHandle(thread);
}

/* Wine AMD64 PEB offset 0xbc (winternl.h); test only this guest profile. */
static HANDLE new_debug_heap(ULONG flag)
{
    ULONG *global = (ULONG *)(RtlGetCurrentPeb() + 0xbc);
    ULONG previous = *global;
    *global = previous | flag;
    HANDLE heap = HeapCreate(0, 0, 0);
    *global = previous;
    return heap;
}

void start(void)
{
    WCHAR mode = GetCommandLineW()[0];
    HANDLE heap = HeapCreate(0, 64*KIB, 512*KIB);
    SIZE_T before, once, twice, scratch, reserved;
    BOOL ok;
    if (!heap) ExitProcess(1);
    if (!expect_failure((HANDLE)(ULONG_PTR)1, 0, ERROR_INVALID_HANDLE, STATUS_INVALID_HANDLE) ||
        !expect_failure(NULL, 0, ERROR_INVALID_HANDLE, STATUS_INVALID_HANDLE) ||
        !expect_failure(GetProcessHeap(), HEAP_NO_SERIALIZE, ERROR_INVALID_PARAMETER, STATUS_INVALID_PARAMETER) ||
        !expect_failure(heap, HEAP_ZERO_MEMORY, ERROR_INVALID_PARAMETER, STATUS_INVALID_PARAMETER)) ExitProcess(2);
    HANDLE process = GetProcessHeap();
    SIZE_T process_max = compact(process, 0, PREV_ERR, STATUS_OBJECT_NAME_NOT_FOUND, &ok);
    if (!ok || !process_max || !largest_walk(process, &scratch, &reserved) || process_max != scratch) ExitProcess(3);
    BYTE *first = HeapAlloc(heap, 0, 12*KIB), *second = HeapAlloc(heap, 0, 16*KIB);
    BYTE *guard = HeapAlloc(heap, 0, 4*KIB), *filler = HeapAlloc(heap, 0, 24*KIB);
    if (!first || !second || !guard || !filler) ExitProcess(4);
    if ((ULONG_PTR)second <= (ULONG_PTR)first || (ULONG_PTR)second - (ULONG_PTR)first > 12*KIB+256 ||
        (ULONG_PTR)guard <= (ULONG_PTR)second || (ULONG_PTR)guard - (ULONG_PTR)second > 16*KIB+256) ExitProcess(5);
    guard[0] = 17; guard[4*KIB-1] = 28;
    filler[0] = 127; filler[24*KIB-1] = 238;
    if (!check(heap, &before) || before >= 12*KIB) ExitProcess(6);
    if (!HeapFree(heap, 0, first) || !check(heap, &once) || once != 12*KIB - 8 || once <= before) ExitProcess(7);
    if (!HeapFree(heap, 0, second) || !check(heap, &twice) || twice < 28*KIB || twice <= once)
        ExitProcess(8);
    if (guard[0] != 17 || guard[4*KIB-1] != 28 || filler[0] != 127 || filler[24*KIB-1] != 238)
        ExitProcess(9);
    if (compact(heap, HEAP_NO_SERIALIZE, PREV_ERR, STATUS_OBJECT_NAME_NOT_FOUND, &ok) != twice || !ok)
        ExitProcess(10);

    if (mode == L'W')
    {
        if (!RtlLockHeap(heap) || !check(heap, &scratch) || scratch != twice) ExitProcess(11);
        if (!joined(CreateThread(NULL, 0, target_contender, heap, 0, NULL))) ExitProcess(12);
        if (!RtlUnlockHeap(heap) || !check(heap, &scratch) || scratch != twice) ExitProcess(13);
        struct contention test = { heap, 0 };
        HANDLE thread = CreateThread(NULL, 0, registry_contender, &test, 0, NULL);
        if (!thread || !wait_stage(&test, 1) || !RtlLockHeap(process)) ExitProcess(14);
        InterlockedExchange(&test.stage, 2);
        BOOL stopped = wait_stage(&test, 3);
        if (!RtlUnlockHeap(process) || !stopped || !joined(thread)) ExitProcess(15);
        if (!check(heap, &scratch) || scratch != twice) ExitProcess(16);
    }

    HANDLE zero = HeapCreate(0, 64*KIB, 64*KIB);
    if (!zero || !largest_walk(zero, &scratch, &reserved) || !scratch || reserved) ExitProcess(17);
    /* The walk reserves a final guard/free header (not an allocation
     * guarantee). Find the actual largest allocatable tail within a
     * bounded metadata allowance, then confirm no remaining free block. */
    /* Saturating the final metadata guard is critical: requesting the
     * initial reported extent used to leave a tiny free tail interpreted
     * as an enormous unsigned extent by the ordinary Wine walk. */
    BYTE *short_tail = HeapAlloc(zero, 0, scratch);
    if (!short_tail || compact(zero, 0, ERROR_SUCCESS, STATUS_OBJECT_NAME_NOT_FOUND, &ok) || !ok ||
        !HeapFree(zero, 0, short_tail)) ExitProcess(27);
    BYTE *nearly_all = NULL;
    for (SIZE_T extra = 128; !nearly_all && extra; extra -= 8)
        nearly_all = HeapAlloc(zero, 0, scratch + extra);
    if (!nearly_all) nearly_all = HeapAlloc(zero, 0, scratch);
    if (!nearly_all || !largest_walk(zero, &scratch, &reserved) || scratch) ExitProcess(18);
    if (compact(zero, 0, ERROR_SUCCESS, STATUS_OBJECT_NAME_NOT_FOUND, &ok) || !ok) ExitProcess(19);

    HANDLE lfh = HeapCreate(0, 0, 0);
    if (!lfh) ExitProcess(20);
    void *items[64];
    for (unsigned i=0; i<64; i++) if (!(items[i] = HeapAlloc(lfh, 0, 1))) ExitProcess(21);
    ULONG layout = 99;
    if (RtlQueryHeapInformation(lfh, 0, &layout, sizeof(layout), NULL) || layout != 2 ||
        !expect_failure(lfh, 0, ERROR_NOT_SUPPORTED, STATUS_NOT_SUPPORTED)) ExitProcess(22);
    for (unsigned i=0; i<64; i++) if (!HeapFree(lfh, 0, items[i])) ExitProcess(23);
    for (ULONG i=0; i<2; ++i)
    {
        HANDLE debug = new_debug_heap(i ? 0x20u : 0x200000u);
        if (!debug || !expect_failure(debug, 0, ERROR_NOT_SUPPORTED, STATUS_NOT_SUPPORTED))
            ExitProcess(24+i);
    }
    if (mode == L'D')
    {
        /* Only the disposable destroy fixture build supplies this test class;
         * it calls the true allocator destructor, not a fake invalid-handle. */
        if (RtlQueryHeapInformation(heap, (HEAP_INFORMATION_CLASS)0x45584344, NULL, 0, NULL) ||
            !expect_failure(heap, 0, ERROR_INVALID_HANDLE, STATUS_INVALID_HANDLE)) ExitProcess(26);
    }
    ExitProcess(42);
}
