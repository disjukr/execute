/* Pool lifetime and worker limits mirror Wine's TpAllocPool, TpReleasePool
 * and TpSetPool{Min,Max}Threads using the guest worker scheduler. */
static struct callback_pool *find_pool(PTP_POOL handle)
{
    struct callback_pool *pool;
    LIST_FOR_EACH_ENTRY(pool,&live_pools,struct callback_pool,live_entry)
        if ((PTP_POOL)pool==handle) return pool;
    return NULL;
}

PTP_POOL WINAPI CreateThreadpool(PVOID reserved)
{
    /* Wine accepts the unused reserved argument. */
    struct callback_pool *pool=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*pool));
    if (!pool) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    list_init(&pool->work);
    pool->max_workers=MAX_TIMER_WORKERS;
    pool->references=1;
    timer_lock();
    list_add_tail(&live_pools,&pool->live_entry);
    timer_unlock();
    return (PTP_POOL)pool;
}

void WINAPI CloseThreadpool(PTP_POOL handle)
{
    timer_lock();
    struct callback_pool *pool=find_pool(handle);
    if (pool) {
        list_remove(&pool->live_entry);
        pool->closed=TRUE;
        RtlWakeAllConditionVariable(&pool->work_available);
        release_pool(pool);
    }
    timer_unlock();
}

void WINAPI SetThreadpoolThreadMaximum(PTP_POOL handle,DWORD maximum)
{
    timer_lock();
    struct callback_pool *pool=find_pool(handle);
    if (pool) {
        pool->max_workers=maximum ? min(maximum,MAX_TIMER_WORKERS) : 1;
        pool->min_workers=min(pool->min_workers,pool->max_workers);
        RtlWakeAllConditionVariable(&pool->work_available);
    }
    timer_unlock();
}

BOOL WINAPI SetThreadpoolThreadMinimum(PTP_POOL handle,DWORD minimum)
{
    if (minimum>MAX_TIMER_WORKERS) {
        SetLastError(ERROR_MAX_THRDS_REACHED);
        return FALSE;
    }
    timer_lock();
    struct callback_pool *pool=find_pool(handle);
    if (!pool) {
        timer_unlock();
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    while (pool->workers<minimum) {
        if (!start_timer_worker(pool)) {
            timer_unlock();
            return FALSE;
        }
    }
    pool->min_workers=minimum;
    pool->max_workers=max(pool->max_workers,minimum);
    RtlWakeAllConditionVariable(&pool->work_available);
    timer_unlock();
    return TRUE;
}

/* The object reference keeps the pool valid after its owner closes it. */
static BOOL bind_callback_pool(struct threadpool_object *object,PTP_CALLBACK_ENVIRON environment)
{
    PTP_POOL handle=environment ? environment->Pool : NULL;
    if (!handle) {
        object->pool=&default_pool;
        return TRUE;
    }
    struct callback_pool *pool=find_pool(handle);
    if (!pool) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    object->pool=pool;
    pool->references++;
    return TRUE;
}
