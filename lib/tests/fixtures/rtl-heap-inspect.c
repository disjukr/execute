#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "rtl-heap-entry.h"

_Static_assert(sizeof(struct rtl_heap_entry) == 0x30, "Wine AMD64 RTL heap walk ABI");

static const SIZE_T small_size = 64, large_size = 600 * 1024;
static struct rtl_heap_entry entry;

static ULONG walk(HANDLE heap, void *small, void *large)
{
    NTSTATUS status;
    ULONG seen = 0, count = 0;
    entry.lpData = NULL;
    entry.wFlags = 0;
    while (!(status = RtlWalkHeap(heap, &entry)))
    {
        if (++count > 512) return 0;
        if (entry.wFlags & RTL_HEAP_ENTRY_REGION)
        {
            if ((ULONG_PTR)entry.Region.lpFirstBlock >= (ULONG_PTR)entry.Region.lpLastBlock ||
                !entry.Region.dwCommittedSize) return 0;
            seen |= 1;
        }
        if ((entry.wFlags & RTL_HEAP_ENTRY_BUSY) && entry.lpData == small)
        {
            if (entry.cbData < small_size || !(entry.wFlags & RTL_HEAP_ENTRY_COMMITTED)) return 0;
            seen |= 2;
        }
        if ((entry.wFlags & RTL_HEAP_ENTRY_BUSY) && entry.lpData == large)
        {
            if (entry.cbData < large_size || !(entry.wFlags & RTL_HEAP_ENTRY_COMMITTED)) return 0;
            seen |= 4;
        }
    }
    return status == STATUS_NO_MORE_ENTRIES ? seen : 0;
}

void start(void)
{
    HANDLE heaps[16], main = GetProcessHeap();
    ULONG initial = RtlGetProcessHeaps(0, NULL), found = 0, layout = 0x12345678;
    SIZE_T written = 0;
    if (initial >= ARRAY_SIZE(heaps)-2 || !initial || !main) ExitProcess(1);
    HANDLE a = HeapCreate(0, 0, 0), b = HeapCreate(0, 0, 0);
    if (!a || !b || a == b) ExitProcess(2);
    heaps[0] = (HANDLE)(ULONG_PTR)0x42;
    if (RtlGetProcessHeaps(initial+1, heaps) != initial+2 || heaps[0] != (HANDLE)(ULONG_PTR)0x42 ||
        RtlGetProcessHeaps(ARRAY_SIZE(heaps), heaps) != initial+2 || heaps[0] != main) ExitProcess(3);
    for (ULONG i = 0; i < initial+2; ++i)
    {
        if (heaps[i] == a) found |= 1;
        if (heaps[i] == b) found |= 2;
    }
    if (found != 3) ExitProcess(4);

    if (RtlQueryHeapInformation(a, HeapCompatibilityInformation, &layout, 3, &written) != STATUS_BUFFER_TOO_SMALL ||
        written != sizeof(ULONG) || layout != 0x12345678 ||
        RtlQueryHeapInformation(a, HeapCompatibilityInformation, &layout, sizeof(layout), NULL) ||
        layout != 0) ExitProcess(5);
    if (RtlQueryHeapInformation(a, (HEAP_INFORMATION_CLASS)77, &layout, sizeof(layout), &written) !=
        STATUS_INVALID_INFO_CLASS) ExitProcess(6);
    if (RtlWalkHeap(a, NULL) != STATUS_INVALID_PARAMETER ||
        RtlWalkHeap(NULL, &entry) != STATUS_INVALID_HANDLE || RtlLockHeap(NULL) || RtlUnlockHeap(NULL))
        ExitProcess(7);

    // Exercise recursive Wine critical-section ownership during a real walk,
    // including both the standard subheap and its virtual large-block list.
    if (!RtlLockHeap(a) || !RtlLockHeap(a)) ExitProcess(8);
    void *small = HeapAlloc(a, 0, small_size), *large = HeapAlloc(a, 0, large_size);
    if (!small || !large || walk(a, small, large) != 7) ExitProcess(9);
    if (!RtlUnlockHeap(a) || !RtlUnlockHeap(a) || !HeapFree(a, 0, small) || !HeapFree(a, 0, large))
        ExitProcess(10);
    if (walk(a, small, large) != 1) ExitProcess(11);
    ExitProcess(42);
}
