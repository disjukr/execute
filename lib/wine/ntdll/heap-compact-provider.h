/* Compile in the pinned guest Wine heap source, after heap_walk. */
#include "heap-compact-protocol.h"

static NTSTATUS execute_standard_heap_largest( HANDLE handle, ULONG flags, SIZE_T *largest )
{
    struct heap *parent = process_heap, *heap = NULL;
    struct rtl_heap_entry walk = {0};
    const struct list *entry;
    SIZE_T maximum = 0;
    ULONG steps = 0;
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

    /* Wine's standard free path already coalesces. Its walk describes each
     * usable free block separately from reserve, busy data and headers. */
    while (!(status = heap_walk( heap, &walk )))
    {
        if (++steps > 1024 * 1024)
        {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto leave;
        }
        if (!walk.wFlags && walk.cbData > maximum) maximum = walk.cbData;
    }
    if (status != STATUS_NO_MORE_ENTRIES) goto leave;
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
