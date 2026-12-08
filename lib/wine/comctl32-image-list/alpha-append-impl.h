#include "alpha-append.h"

struct staged_alpha_append {
    UINT_PTR cookie;
    struct image_strip *strip[2];
    size_t written[2],extent[2];
};

static void free_alpha_append(struct staged_alpha_append *append)
{
    if (!append) return;
    for (UINT i=0;i<2;i++) if (append->strip[i]) free_strip(append->strip[i]);
    HeapFree(GetProcessHeap(),0,append);
}

static BOOL can_stage_alpha_locked(const struct image_pair *pair,UINT small,UINT large)
{
    return pair && pair->committed && !pair->pending &&
        (UINT)pair->lists[0]->width==small && (UINT)pair->lists[1]->width==large &&
        pair->lists[0]->count==pair->lists[1]->count && pair->lists[0]->count<INT_MAX &&
        last_cookie!=UINTPTR_MAX;
}

UINT_PTR WINAPI ExecuteBeginOwnedImageListAppend(UINT_PTR owner,UINT small_edge,UINT large_edge)
{
    if (!small_edge || small_edge>=large_edge || large_edge>256) return 0;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    const BOOL allowed=can_stage_alpha_locked(owned_pair(owner,tid),small_edge,large_edge);
    RtlLeaveCriticalSection(&registry_lock);
    if (!allowed) return 0;
    /* No hosted GDI or heap operations while the registry is locked. */
    struct staged_alpha_append *append=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*append));
    if (!append) return 0;
    append->extent[0]=(size_t)small_edge*small_edge;
    append->extent[1]=(size_t)large_edge*large_edge;
    append->strip[0]=allocate_owned_alpha_strip(small_edge,1);
    if (append->strip[0]) append->strip[1]=allocate_owned_alpha_strip(large_edge,1);
    UINT_PTR cookie=0;
    if (append->strip[1]) {
        RtlEnterCriticalSection(&registry_lock);
        struct image_pair *pair=owned_pair(owner,tid);
        /* Reacquire only by nonreused owner ID, not a prior raw pair. */
        if (can_stage_alpha_locked(pair,small_edge,large_edge)) {
            cookie=append->cookie=++last_cookie;
            pair->pending=append;
        }
        RtlLeaveCriticalSection(&registry_lock);
    }
    if (!cookie) free_alpha_append(append);
    return cookie;
}

static struct staged_alpha_append *owned_append(const struct image_pair *pair,UINT_PTR transaction)
{
    return pair && pair->pending && pair->pending->cookie==transaction ? pair->pending : NULL;
}

BOOL WINAPI ExecuteStageOwnedImageListAppendPixels(UINT_PTR owner,UINT_PTR transaction,
    UINT which,UINT count,UINT64 low,UINT64 high)
{
    if (which>EXECUTE_PAIR_LARGE || !count || count>4) return FALSE;
    const DWORD pixel[]={ (DWORD)low,(DWORD)(low>>32),(DWORD)high,(DWORD)(high>>32) };
    for (UINT i=0;i<count;i++) if (!premultiplied(pixel[i])) return FALSE;
    BOOL staged=FALSE;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct staged_alpha_append *append=owned_append(owned_pair(owner,tid),transaction);
    if (append && count<=append->extent[which]-append->written[which]) {
        DWORD *dest=append->strip[which]->private_alpha_pixels+append->written[which];
        for (UINT i=0;i<count;i++) dest[i]=pixel[i];
        append->written[which]+=count;
        staged=TRUE;
    }
    RtlLeaveCriticalSection(&registry_lock);
    return staged;
}

INT WINAPI ExecuteCommitOwnedImageListAppend(UINT_PTR owner,UINT_PTR transaction)
{
    INT index=-1;
    struct staged_alpha_append *finished=NULL;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct image_pair *pair=owned_pair(owner,tid);
    struct staged_alpha_append *append=owned_append(pair,transaction);
    if (append && append->written[0]==append->extent[0] && append->written[1]==append->extent[1] &&
        pair->lists[0]->count==pair->lists[1]->count && pair->lists[0]->count<INT_MAX) {
        index=pair->lists[0]->count;
        for (UINT i=0;i<2;i++) {
            struct image_list *list=pair->lists[i];
            struct image_strip *strip=append->strip[i];
            strip->first=index;
            list->last->next=strip;
            list->last=strip;
            list->count++;
            append->strip[i]=NULL;
        }
        pair->pending=NULL;
        finished=append;
    }
    RtlLeaveCriticalSection(&registry_lock);
    free_alpha_append(finished);
    return index;
}

BOOL WINAPI ExecuteAbortOwnedImageListAppend(UINT_PTR owner,UINT_PTR transaction)
{
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct image_pair *pair=owned_pair(owner,tid);
    struct staged_alpha_append *append=owned_append(pair,transaction);
    if (append) pair->pending=NULL;
    RtlLeaveCriticalSection(&registry_lock);
    if (!append) return FALSE;
    free_alpha_append(append);
    return TRUE;
}
