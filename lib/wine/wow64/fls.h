/* FlsSlots is at offset 0xfb4 in Wine's x86 TEB. The native TEB owns a
 * separate slot for the process host's 64-bit FLS callbacks. */
static struct _TEB_FLS_DATA **thread_fls_slots(void)
{
    return (struct _TEB_FLS_DATA **)(__readfsdword(0x18) + 0xfb4);
}

static void insert_fls_data(LIST_ENTRY *head, LIST_ENTRY *entry)
{
    entry->Blink = head->Blink;
    entry->Flink = head;
    head->Blink->Flink = entry;
    head->Blink = entry;
}

#define DECLSPEC_HOTPATCH
#define RtlAllocateHeap HeapAlloc
#define RtlFreeHeap HeapFree
#define InsertTailList insert_fls_data
#define ARRAY_SIZE ARRAYSIZE
#define TRACE_(channel) TRACE
#define FIXME_(channel) FIXME
#include "wine-fls32.inc"
#undef DECLSPEC_HOTPATCH
#undef RtlAllocateHeap
#undef RtlFreeHeap
#undef InsertTailList
#undef ARRAY_SIZE
#undef TRACE_
#undef FIXME_

static void release_thread_fls(void)
{
    TEB_FLS_DATA **slots = thread_fls_slots();
    if (!*slots) return;
    RtlProcessFlsData(*slots, 3);
    *slots = NULL;
}
