#include <windows.h>
#include <ntstatus.h>

__declspec(dllimport) NTSTATUS WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);
__declspec(dllimport) BOOLEAN WINAPI RtlLockHeap(HANDLE);
__declspec(dllimport) BOOLEAN WINAPI RtlUnlockHeap(HANDLE);

_Static_assert(sizeof(PROCESS_HEAP_ENTRY) == 40, "Win32 AMD64 heap entry");

static BOOL matches(DWORD err, NTSTATUS status)
{
    return GetLastError() == err && RtlGetLastNtStatus() == status;
}

static BOOL unchanged(const PROCESS_HEAP_ENTRY *value, const BYTE *before)
{
    const BYTE *after = (const BYTE *)value;
    for (SIZE_T i=0; i<sizeof(*value); i++) if (after[i] != before[i]) return FALSE;
    return TRUE;
}

static ULONG walk(HANDLE heap, const BYTE *small, const BYTE *large)
{
    PROCESS_HEAP_ENTRY entry = {0};
    union { PROCESS_HEAP_ENTRY value; BYTE bytes[sizeof(entry)]; } before;
    ULONG seen = 0, uncommitted = 0;
    ULONG_PTR committed_end = 0;
    for (unsigned i=0; i<512; i++) {
        before.value = entry;
        RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_OBJECT_NAME_NOT_FOUND);
        SetLastError(0xcafe6442);
        if (!HeapWalk(heap, &entry))
            return matches(ERROR_NO_MORE_ITEMS, STATUS_NO_MORE_ENTRIES) &&
                unchanged(&entry, before.bytes) ? seen : 0;
        if (!matches(0xcafe6442, STATUS_OBJECT_NAME_NOT_FOUND)) return 0;
        switch (entry.wFlags) {
        case PROCESS_HEAP_REGION:
            if (!(ULONG_PTR)entry.Region.lpFirstBlock ||
                (ULONG_PTR)entry.Region.lpFirstBlock >= (ULONG_PTR)entry.Region.lpLastBlock ||
                !entry.Region.dwCommittedSize) return 0;
            committed_end = (ULONG_PTR)entry.lpData + entry.Region.dwCommittedSize;
            uncommitted = entry.Region.dwUnCommittedSize;
            seen |= 1;
            break;
        case PROCESS_HEAP_ENTRY_BUSY:
            if (entry.lpData == small) {
                if (entry.cbData < 61) return 0;
                seen |= 2;
            }
            if (entry.lpData == large) {
                if (entry.cbData < 600*1024) return 0;
                seen |= 4;
            }
            break;
        case PROCESS_HEAP_UNCOMMITTED_RANGE:
            /* Wine also reports this entry when the subheap is fully committed. */
            if (!committed_end || (ULONG_PTR)entry.lpData != committed_end ||
                entry.cbData != uncommitted) return 0;
            seen |= 8;
            break;
        case 0:
            break;
        default:
            return 0;
        }
    }
    return 0;
}

void start(void)
{
    HANDLE heap = HeapCreate(0, 0, 0);
    if (!heap) ExitProcess(1);
    PROCESS_HEAP_ENTRY blank = {0};
    const BYTE zeros[sizeof(blank)] = {0};
    if (HeapWalk(heap, NULL) || !matches(ERROR_INVALID_PARAMETER, STATUS_INVALID_PARAMETER))
        ExitProcess(2);
    if (HeapWalk(NULL, &blank) || !matches(ERROR_INVALID_HANDLE, STATUS_INVALID_HANDLE) ||
        !unchanged(&blank, zeros)) ExitProcess(3);
    if (!RtlLockHeap(heap)) ExitProcess(4);
    BYTE *small = HeapAlloc(heap, 0, 61), *large = HeapAlloc(heap, 0, 600*1024);
    if (!small || !large) ExitProcess(5);
    small[60] = 0xa5;
    large[600*1024-1] = 0x2c;
    if (walk(heap, small, large) != 15 || small[60] != 0xa5 || large[600*1024-1] != 0x2c)
        ExitProcess(6);
    if (!RtlUnlockHeap(heap) || !HeapFree(heap, 0, small) || !HeapFree(heap, 0, large))
        ExitProcess(7);
    if (walk(heap, NULL, NULL) != 9) ExitProcess(8);
    ExitProcess(42);
}
