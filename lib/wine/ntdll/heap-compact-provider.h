/* Compiled with the pinned Wine standard heap allocator. Read only its
 * actual subheaps; busy large allocations aren't potential free space. */
#include "heap-compact-protocol.h"

static NTSTATUS execute_standard_committed_extents(const struct heap *heap, SIZE_T *largest)
{
    const SUBHEAP *subheap;
    ULONG steps = 0;
    SIZE_T maximum = 0;

    LIST_FOR_EACH_ENTRY( subheap, &heap->subheap_list, SUBHEAP, entry )
    {
        const struct block *block;
        const ULONG_PTR committed = (ULONG_PTR)subheap_commit_end( subheap );
        const ULONG_PTR base = (ULONG_PTR)subheap_base( subheap );
        const SIZE_T reservation = subheap_size( subheap );
        if (!check_subheap( subheap, heap ) || committed < base || committed - base > reservation)
            return STATUS_HEAP_CORRUPTION;

        for (block = first_block( subheap ); block; block = next_block( subheap, block ))
        {
            ULONG_PTR address = (ULONG_PTR)block;
            SIZE_T size, available, overhead;
            if (++steps > 1024 * 1024) return STATUS_INSUFFICIENT_RESOURCES;
            if (address < base || address >= committed ||
                committed - address < sizeof(*block)) return STATUS_HEAP_CORRUPTION;
            size = block_get_size( block );
            if (size < sizeof(*block) || size > reservation - (address - base))
                return STATUS_HEAP_CORRUPTION;
            if (!(block_get_flags( block ) & BLOCK_FLAG_FREE)) continue;
            /* Wine reports free payload, excluding its trailing uncommitted
             * range/metadata guard. Saturate *before* subtracting overhead:
             * a real short committed tail can start inside that guard. */
            available = committed - address;
            if (available <= 4 * BLOCK_ALIGN) continue;
            available = min( size, available - 4 * BLOCK_ALIGN );
            overhead = block_get_overhead( block );
            if (available > overhead) maximum = max( maximum, available - overhead );
        }
    }
    *largest = maximum;
    return STATUS_SUCCESS;
}

static NTSTATUS execute_standard_heap_largest( HANDLE handle, ULONG flags, SIZE_T *largest )
{
    struct heap *parent = process_heap, *heap = NULL;
    const struct list *entry;
    SIZE_T maximum = 0;
    BOOL target_locked = FALSE;
    NTSTATUS status = STATUS_INVALID_HANDLE;

    if (flags & ~HEAP_NO_SERIALIZE) return STATUS_INVALID_PARAMETER;
    if (!parent || !handle) return status;

    /* Destruction unlinks before destruction/free. Compare handles without
     * dereferencing a caller-provided, stale, or non-heap pointer. */
    /* A caller may already own another heap. The registry path can in turn
     * take private heap locks while a thread detaches its LFH groups. */
    if (!RtlTryEnterCriticalSection( &parent->cs )) return STATUS_DEVICE_BUSY;
    if (handle == parent) heap = parent;
    else LIST_FOR_EACH( entry, &parent->entry )
    {
        struct heap *candidate = LIST_ENTRY( entry, struct heap, entry );
        if (candidate == handle)
        {
            heap = candidate;
            break;
        }
    }
    if (!heap) goto leave;
    if (heap == parent && ((flags | heap->flags) & HEAP_NO_SERIALIZE))
    {
        status = STATUS_INVALID_PARAMETER;
        goto leave;
    }

    /* Don't wait for a target while holding the registry: callers can hold
     * heap locks explicitly. Unserialized private heaps require caller
     * exclusivity; the registry lock only protects allocation lifetime. */
    if (heap != parent && !((flags | heap->flags) & HEAP_NO_SERIALIZE))
    {
        status = STATUS_DEVICE_BUSY;
        if (!RtlTryEnterCriticalSection( &heap->cs )) goto leave;
        target_locked = TRUE;
    }

    status = STATUS_NOT_SUPPORTED;
    if (ReadAcquire( &heap->compat_info ) != HEAP_STD || heap->pending_free ||
        (heap->flags & (HEAP_DISABLE_COALESCE_ON_FREE | HEAP_FREE_CHECKING_ENABLED | HEAP_PAGE_ALLOCS)))
        goto leave;

    if ((status = execute_standard_committed_extents( heap, &maximum ))) goto leave;
    if (ReadAcquire( &heap->compat_info ) != HEAP_STD)
    {
        status = STATUS_NOT_SUPPORTED;
        goto leave;
    }
    *largest = maximum;
    status = STATUS_SUCCESS;

leave:
    if (target_locked) RtlLeaveCriticalSection( &heap->cs );
    RtlLeaveCriticalSection( &parent->cs );
    return status;
}

static NTSTATUS execute_compact_query( HANDLE handle, void *info, SIZE_T size_in, SIZE_T *size_out )
{
    struct execute_compact_probe *probe = info;
    SIZE_T largest;
    NTSTATUS status;

    if (!probe || size_in != sizeof(*probe) || probe->reserved)
        return STATUS_INVALID_PARAMETER;
    if ((status = execute_standard_heap_largest( handle, probe->flags, &largest ))) return status;
    probe->largest = largest;
    if (size_out) *size_out = sizeof(*probe);
    return STATUS_SUCCESS;
}
