/* Wine win32u/window.c batches and merges WINDOWPOS entries by HWND.
 * The compact backend commits through same-thread SetWindowPos. */
struct deferred_window_positions {
    struct deferred_window_positions *next;
    HDWP handle;
    WINDOWPOS *positions;
    UINT count,capacity;
};

static SRWLOCK deferred_positions_lock;
static struct deferred_window_positions *deferred_positions;
static UINT_PTR next_deferred_positions=1;

static struct deferred_window_positions **find_deferred_positions(HDWP handle)
{
    struct deferred_window_positions **link=&deferred_positions;
    while (*link && (*link)->handle!=handle) link=&(*link)->next;
    return link;
}

HDWP WINAPI BeginDeferWindowPos(INT count)
{
    if (count<0 || count>GUEST_WINDOW_SIBLING_LIMIT) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!count) count=8;
    HANDLE heap=GetProcessHeap();
    struct deferred_window_positions *batch=HeapAlloc(heap,HEAP_ZERO_MEMORY,sizeof(*batch));
    if (!batch) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    batch->capacity=count;
    batch->positions=HeapAlloc(heap,0,count*sizeof(*batch->positions));
    if (!batch->positions) {
        HeapFree(heap,0,batch);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    AcquireSRWLockExclusive(&deferred_positions_lock);
    HDWP handle=(HDWP)next_deferred_positions++;
    batch->handle=handle;
    batch->next=deferred_positions;
    deferred_positions=batch;
    ReleaseSRWLockExclusive(&deferred_positions_lock);
    return handle;
}

HDWP WINAPI DeferWindowPos(HDWP handle,HWND hwnd,HWND after,INT x,INT y,INT cx,INT cy,UINT flags)
{
    const DWORD tid=GetWindowThreadProcessId(hwnd,NULL);
    if (!tid) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    /* A child position does not activate its top-level parent. Accept the
     * same no-z-order child moves that SetWindowPos can commit. */
    if (tid!=GetCurrentThreadId() || !(flags&SWP_NOZORDER) || (flags&~WINDOW_POSITION_ALLOWED) ||
        (!(flags&SWP_NOACTIVATE) && (GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))!=WS_CHILD)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }

    AcquireSRWLockExclusive(&deferred_positions_lock);
    struct deferred_window_positions *batch=*find_deferred_positions(handle);
    if (!batch) {
        ReleaseSRWLockExclusive(&deferred_positions_lock);
        SetLastError(ERROR_INVALID_DWP_HANDLE);
        return NULL;
    }
    for (UINT i=0;i<batch->count;i++) {
        WINDOWPOS *entry=&batch->positions[i];
        if (entry->hwnd!=hwnd) continue;
        if (!(flags&SWP_NOMOVE)) { entry->x=x; entry->y=y; }
        if (!(flags&SWP_NOSIZE)) { entry->cx=cx; entry->cy=cy; }
        entry->flags &= flags | ~(SWP_NOSIZE|SWP_NOMOVE|SWP_NOZORDER|SWP_NOREDRAW|
                                  SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_NOOWNERZORDER);
        ReleaseSRWLockExclusive(&deferred_positions_lock);
        return handle;
    }
    if (batch->count==batch->capacity) {
        const UINT capacity=min(batch->capacity*2,GUEST_WINDOW_SIBLING_LIMIT);
        WINDOWPOS *positions=capacity>batch->capacity ? HeapReAlloc(GetProcessHeap(),0,batch->positions,
            capacity*sizeof(*positions)) : NULL;
        if (!positions) {
            ReleaseSRWLockExclusive(&deferred_positions_lock);
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
        batch->capacity=capacity;
        batch->positions=positions;
    }
    batch->positions[batch->count++]=(WINDOWPOS){hwnd,after,x,y,cx,cy,flags};
    ReleaseSRWLockExclusive(&deferred_positions_lock);
    return handle;
}

BOOL WINAPI EndDeferWindowPos(HDWP handle)
{
    AcquireSRWLockExclusive(&deferred_positions_lock);
    struct deferred_window_positions **link=find_deferred_positions(handle),*batch=*link;
    if (batch) *link=batch->next;
    ReleaseSRWLockExclusive(&deferred_positions_lock);
    if (!batch) { SetLastError(ERROR_INVALID_DWP_HANDLE); return FALSE; }

    /* The handle is consumed before any application window procedure runs. */
    BOOL success=TRUE;
    for (UINT i=0;i<batch->count;i++) {
        const WINDOWPOS *entry=&batch->positions[i];
        if (!SetWindowPos(entry->hwnd,entry->hwndInsertAfter,entry->x,entry->y,entry->cx,entry->cy,entry->flags))
            success=FALSE;
    }
    HeapFree(GetProcessHeap(),0,batch->positions);
    HeapFree(GetProcessHeap(),0,batch);
    return success;
}
