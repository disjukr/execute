/* Compact backend for Wine ntdll/threadpool.c's timer queue. Guest condition
 * variables replace the native two-timer wait and idle worker events. */
#define _KERNEL32_
#include <windows.h>
#include <ntstatus.h>
#include <wine/list.h>
#include "../../process/process-services.h"

#ifdef _WIN64
__declspec(dllimport) NTSTATUS WINAPI NtQuerySystemTime(LARGE_INTEGER *);
__declspec(dllimport) NTSTATUS WINAPI NtQueryPerformanceCounter(LARGE_INTEGER *,LARGE_INTEGER *);
__declspec(dllimport) NTSTATUS WINAPI RtlSleepConditionVariableSRW(CONDITION_VARIABLE *,SRWLOCK *,LARGE_INTEGER *,ULONG);
__declspec(dllimport) void WINAPI RtlWakeConditionVariable(CONDITION_VARIABLE *);
__declspec(dllimport) void WINAPI RtlWakeAllConditionVariable(CONDITION_VARIABLE *);
__declspec(dllimport) void WINAPI RtlAcquireSRWLockExclusive(SRWLOCK *);
__declspec(dllimport) void WINAPI RtlReleaseSRWLockExclusive(SRWLOCK *);
__declspec(dllimport) HANDLE WINAPI start_timer_thread(LPSECURITY_ATTRIBUTES,SIZE_T,LPTHREAD_START_ROUTINE,LPVOID,DWORD,LPDWORD)
    __asm__("CreateThread");
__declspec(dllimport) BOOL WINAPI close_timer_thread(HANDLE) __asm__("CloseHandle");
__declspec(dllimport) HANDLE WINAPI timer_process_heap(void) __asm__("GetProcessHeap");
__declspec(dllimport) LPVOID WINAPI timer_heap_alloc(HANDLE,DWORD,SIZE_T) __asm__("HeapAlloc");
__declspec(dllimport) BOOL WINAPI timer_heap_free(HANDLE,DWORD,LPVOID) __asm__("HeapFree");
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#else
#include "../wow64/threadpool.h"
#endif

#define TRACE(...) ((void)0)
#define assert(expression) do { if (!(expression)) __builtin_trap(); } while (0)
enum { TP_OBJECT_TYPE_TIMER, TP_OBJECT_TYPE_SIMPLE, TP_OBJECT_TYPE_WAIT, TP_OBJECT_TYPE_WORK };
/* Windows starts each pool with a maximum of 500 workers. Applications can change it. */
enum { DEFAULT_MAX_WORKERS=500 };

struct cleanup_group {
    struct list members;
    unsigned references;
    BOOL closed;
};

struct callback_pool {
    struct list live_entry,work;
    CONDITION_VARIABLE work_available;
    DWORD min_workers,max_workers;
    unsigned references,workers,busy_workers,idle_workers,queued_work;
    BOOL closed;
};

/* Legacy timer queues share the scheduler and worker pool. Keep a
 * separate lifetime for each queue, including its pending callbacks. */
struct legacy_queue {
    struct list entry;
    unsigned references;
    HANDLE completion;
    CONDITION_VARIABLE finished;
};
static struct list legacy_queues=LIST_INIT(legacy_queues);

struct threadpool_object {
    struct callback_pool *pool;
    struct list live_entry;
    struct list group_entry;
    struct cleanup_group *group;
    PTP_CLEANUP_GROUP_CANCEL_CALLBACK cancel_callback;
    union {
        PTP_TIMER_CALLBACK callback;
        PTP_SIMPLE_CALLBACK simple_callback;
        PTP_WAIT_CALLBACK wait_callback;
        PTP_WORK_CALLBACK work_callback;
    };
    PTP_SIMPLE_CALLBACK finalizer;
    PVOID userdata;
    unsigned references,pending,running,type;
    BOOL shutdown,owner_closed;
    CONDITION_VARIABLE finished;
    struct {
        struct {
            struct list timer_entry;
            ULONGLONG timeout;
            DWORD period,window_length;
            BOOL timer_pending,timer_set;
            WAITORTIMERCALLBACK legacy_callback;
            struct legacy_queue *queue;
            HANDLE legacy_completion;
            BOOL legacy_long;
        } timer;
        struct {
            HANDLE changed, object, replacement;
            LONGLONG deadline, replacement_deadline;
            CONDITION_VARIABLE ack;
            BOOL *cancel_result;
            BOOL dispatcher_running;
            WAITORTIMERCALLBACK legacy_callback;
            HANDLE legacy_object,legacy_completion;
            DWORD legacy_timeout,legacy_flags;
        } wait;
    } u;
};

struct timer_work {
    struct list entry;
    struct threadpool_object *timer;
    TP_WAIT_RESULT result;
};

static struct {
    SRWLOCK lock;
    CONDITION_VARIABLE changed;
    struct list abs_timers,rel_timers,live_timers;
    BOOL scheduler;
} timerqueue={.abs_timers=LIST_INIT(timerqueue.abs_timers),.rel_timers=LIST_INIT(timerqueue.rel_timers),
    .live_timers=LIST_INIT(timerqueue.live_timers)};

static struct callback_pool default_pool={.work=LIST_INIT(default_pool.work),.max_workers=DEFAULT_MAX_WORKERS};
static struct list live_pools=LIST_INIT(live_pools);

static void timer_lock(void) { RtlAcquireSRWLockExclusive(&timerqueue.lock); }
static void timer_unlock(void) { RtlReleaseSRWLockExclusive(&timerqueue.lock); }

static struct threadpool_object *impl_from_TP_TIMER(TP_TIMER *timer)
{
    return (struct threadpool_object *)timer;
}

static ULONGLONG relative_timer_clock(void)
{
    LARGE_INTEGER now,frequency;
    NtQueryPerformanceCounter(&now,&frequency);
    return (now.QuadPart/frequency.QuadPart)*10000000ull+
        (now.QuadPart%frequency.QuadPart)*10000000ull/frequency.QuadPart;
}

static void update_timers(ULONGLONG unused)
{
    RtlWakeConditionVariable(&timerqueue.changed);
}

static void release_group(struct cleanup_group *group)
{
    if (!--group->references) timer_heap_free(timer_process_heap(),0,group);
}

static void release_pool(struct callback_pool *pool)
{
    if (pool!=&default_pool && !--pool->references) timer_heap_free(timer_process_heap(),0,pool);
}

static void release_timer_queue(struct legacy_queue *queue)
{
    if (!--queue->references) {
        HANDLE completion=queue->completion;
        timer_heap_free(timer_process_heap(),0,queue);
        if (completion) SetEvent(completion);
    } else if (queue->references==1) RtlWakeAllConditionVariable(&queue->finished);
}

static void release_timer(struct threadpool_object *timer)
{
    if (--timer->references) return;
    if (timer->group) {
        list_remove(&timer->group_entry);
        release_group(timer->group);
    }
    if (timer->pool) release_pool(timer->pool);
    HANDLE completion=timer->type==TP_OBJECT_TYPE_TIMER ? timer->u.timer.legacy_completion :
                      timer->type==TP_OBJECT_TYPE_WAIT ? timer->u.wait.legacy_completion : NULL;
    struct legacy_queue *queue=timer->type==TP_OBJECT_TYPE_TIMER ? timer->u.timer.queue : NULL;
    timer_heap_free(timer_process_heap(),0,timer);
    if (completion) SetEvent(completion);
    if (queue) release_timer_queue(queue);
}

struct callback_instance {
    struct callback_pool *pool;
    HMODULE library;
    DWORD thread_id;
    BOOL may_run_long;
};

static DWORD WINAPI run_timer_work(void *argument)
{
    struct callback_pool *pool=argument;
    timer_lock();
    for (;;) {
        if (pool->workers>pool->max_workers) break;
        if (list_empty(&pool->work)) {
            if (pool->closed) break;
            LARGE_INTEGER idle={.QuadPart=-50000000};
            pool->idle_workers++;
            NTSTATUS status=RtlSleepConditionVariableSRW(&pool->work_available,&timerqueue.lock,
                pool->workers>pool->min_workers ? &idle : NULL,0);
            pool->idle_workers--;
            if (status==STATUS_TIMEOUT && list_empty(&pool->work) && pool->workers>pool->min_workers) break;
            continue;
        }
        struct timer_work *work=LIST_ENTRY(list_head(&pool->work),struct timer_work,entry);
        struct threadpool_object *timer=work->timer;
        list_remove(&work->entry);
        pool->queued_work--;
        timer->pending--;
        timer->running++;
        pool->busy_workers++;
        timer_unlock();

        /* Callback-instance actions belong to the broader threadpool API.
         * This guest instance is distinct for every concurrent invocation. */
        struct callback_instance instance={.pool=pool,.thread_id=GetCurrentThreadId()};
        PTP_CALLBACK_INSTANCE callback_instance=(PTP_CALLBACK_INSTANCE)&instance;
        if (timer->type==TP_OBJECT_TYPE_SIMPLE) timer->simple_callback(callback_instance,timer->userdata);
        else if (timer->type==TP_OBJECT_TYPE_WAIT)
            timer->wait_callback(callback_instance,timer->userdata,(PTP_WAIT)timer,work->result);
        else if (timer->type==TP_OBJECT_TYPE_WORK)
            timer->work_callback(callback_instance,timer->userdata,(PTP_WORK)timer);
        else timer->callback(callback_instance,timer->userdata,(PTP_TIMER)timer);
        if (timer->finalizer) timer->finalizer(callback_instance,timer->userdata);
        if (instance.library) FreeLibrary(instance.library);

        timer_lock();
        pool->busy_workers--;
        timer->running--;
        if (!timer->pending && !timer->running) RtlWakeAllConditionVariable(&timer->finished);
        release_timer(timer);
        timer_heap_free(timer_process_heap(),0,work);
    }
    pool->workers--;
    release_pool(pool);
    timer_unlock();
    return 0;
}

static BOOL start_timer_worker(struct callback_pool *pool)
{
    HANDLE thread=start_timer_thread(NULL,0,run_timer_work,pool,0,NULL);
    if (!thread) return FALSE;
    if (pool!=&default_pool) pool->references++;
    pool->workers++;
    close_timer_thread(thread);
    return TRUE;
}

#include "kernelbase-threadpool-pool.h"

BOOL WINAPI CallbackMayRunLong(PTP_CALLBACK_INSTANCE handle)
{
    struct callback_instance *instance=(struct callback_instance *)handle;
    if (!instance || instance->thread_id!=GetCurrentThreadId()) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (instance->may_run_long) return TRUE;
    BOOL ready=TRUE;
    timer_lock();
    struct callback_pool *pool=instance->pool;
    if (pool->busy_workers==pool->workers) {
        if (pool->closed || pool->workers>=pool->max_workers) {
            SetLastError(ERROR_MAX_THRDS_REACHED);
            ready=FALSE;
        } else ready=start_timer_worker(pool);
    }
    instance->may_run_long=TRUE;
    timer_unlock();
    return ready;
}

void WINAPI FreeLibraryWhenCallbackReturns(PTP_CALLBACK_INSTANCE handle,HMODULE library)
{
    struct callback_instance *instance=(struct callback_instance *)handle;
    if (instance && !instance->library) instance->library=library;
}

/* Like Wine's tp_object_submit, keep the object referenced until the queued
 * callback is run or explicitly canceled by a waiter. */
static BOOL queue_threadpool_callback(struct threadpool_object *timer,TP_WAIT_RESULT result)
{
    struct callback_pool *pool=timer->pool;
    if (pool->closed) return FALSE;
    struct timer_work *work=timer_heap_alloc(timer_process_heap(),0,sizeof(*work));
    if (!work) return FALSE;
    if (pool->workers<pool->max_workers && pool->queued_work>=pool->idle_workers &&
        !start_timer_worker(pool) && !pool->workers) {
        timer_heap_free(timer_process_heap(),0,work);
        return FALSE;
    }
    work->timer=timer;
    work->result=result;
    timer->references++;
    timer->pending++;
    pool->queued_work++;
    list_add_tail(&pool->work,&work->entry);
    RtlWakeConditionVariable(&pool->work_available);
    return TRUE;
}

static void tp_object_submit(struct threadpool_object *timer,BOOL unused)
{
    queue_threadpool_callback(timer,0);
}

#include "wine-threadpool-timer.inc"

static DWORD WINAPI timer_dispatcher(void *unused)
{
    timer_lock();
    while (!list_empty(&timerqueue.live_timers)) {
        LARGE_INTEGER wall;
        NtQuerySystemTime(&wall);
        const ULONGLONG relative=relative_timer_clock();
        submit_expired_timers(&timerqueue.abs_timers,wall.QuadPart,relative);
        submit_expired_timers(&timerqueue.rel_timers,relative,relative);

        LARGE_INTEGER wait;
        const ULONGLONG next_abs=get_next_timeout(&timerqueue.abs_timers);
        const ULONGLONG next_rel=get_next_timeout(&timerqueue.rel_timers);
        ULONGLONG delay=MAXLONGLONG;
        if (!list_empty(&timerqueue.abs_timers)) {
            delay=next_abs>(ULONGLONG)wall.QuadPart ? next_abs-wall.QuadPart : 1;
            /* The UTC clock can be adjusted independently of monotonic waits. */
            if (delay>10000000) delay=10000000;
        }
        if (!list_empty(&timerqueue.rel_timers)) {
            const ULONGLONG relative_delay=next_rel>relative ? next_rel-relative : 1;
            if (relative_delay<delay) delay=relative_delay;
        }
        wait.QuadPart=-(LONGLONG)delay;
        RtlSleepConditionVariableSRW(&timerqueue.changed,&timerqueue.lock,delay==MAXLONGLONG ? NULL : &wait,0);
    }
    timerqueue.scheduler=FALSE;
    timer_unlock();
    return 0;
}

static BOOL validate_callback_environment(BOOL has_callback,PTP_CALLBACK_ENVIRON environment)
{
    if (!has_callback || (environment && environment->Version!=1 && environment->Version!=3)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (environment && (environment->RaceDll ||
        environment->ActivationContext || (environment->u.Flags&~1u))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return TRUE;
}

static BOOL bind_callback_environment(struct threadpool_object *object,PTP_CALLBACK_ENVIRON environment)
{
    if (!bind_callback_pool(object,environment)) return FALSE;
    if (!environment || !environment->CleanupGroup) return TRUE;
    struct cleanup_group *group=(struct cleanup_group *)environment->CleanupGroup;
    if (group->closed) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    object->group=group;
    object->cancel_callback=environment->CleanupGroupCancelCallback;
    group->references++;
    list_add_tail(&group->members,&object->group_entry);
    return TRUE;
}

PTP_CLEANUP_GROUP WINAPI CreateThreadpoolCleanupGroup(void)
{
    struct cleanup_group *group=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*group));
    if (!group) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    list_init(&group->members);
    group->references=1;
    return (PTP_CLEANUP_GROUP)group;
}

void WINAPI CloseThreadpoolCleanupGroup(PTP_CLEANUP_GROUP handle)
{
    struct cleanup_group *group=(struct cleanup_group *)handle;
    timer_lock();
    if (!group->closed) {
        group->closed=TRUE;
        release_group(group);
    }
    timer_unlock();
}

BOOL WINAPI TrySubmitThreadpoolCallback(PTP_SIMPLE_CALLBACK callback,PVOID userdata,
                                       PTP_CALLBACK_ENVIRON environment)
{
    if (!validate_callback_environment(callback!=NULL,environment)) return FALSE;

    struct threadpool_object *object=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*object));
    if (!object) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    object->type=TP_OBJECT_TYPE_SIMPLE;
    object->simple_callback=callback;
    object->userdata=userdata;
    object->finalizer=environment ? environment->FinalizationCallback : NULL;
    object->references=1;
    timer_lock();
    if (!bind_callback_environment(object,environment)) {
        release_timer(object);
        timer_unlock();
        return FALSE;
    }
    BOOL queued=queue_threadpool_callback(object,0);
    release_timer(object);
    timer_unlock();
    if (!queued) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return queued;
}

/* Wine RtlQueueWorkItem adapts the legacy callback to a simple pool callback. */
struct legacy_work_item {
    LPTHREAD_START_ROUTINE callback;
    void *context;
};

static void CALLBACK process_legacy_work_item(PTP_CALLBACK_INSTANCE instance,void *userdata)
{
    struct legacy_work_item *item=userdata;
    item->callback(item->context);
    timer_heap_free(timer_process_heap(),0,item);
}

BOOL WINAPI QueueUserWorkItem(LPTHREAD_START_ROUTINE callback,void *context,ULONG flags)
{
    if (!callback) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags & ~WT_EXECUTELONGFUNCTION) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }

    HANDLE heap=timer_process_heap();
    struct legacy_work_item *item=timer_heap_alloc(heap,0,sizeof(*item));
    if (!item) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    item->callback=callback;
    item->context=context;
    TP_CALLBACK_ENVIRON environment={.Version=1};
    environment.u.Flags=(flags & WT_EXECUTELONGFUNCTION)!=0;
    if (TrySubmitThreadpoolCallback(process_legacy_work_item,item,&environment)) return TRUE;

    DWORD error=GetLastError();
    timer_heap_free(heap,0,item);
    SetLastError(error);
    return FALSE;
}

PTP_TIMER WINAPI CreateThreadpoolTimer(PTP_TIMER_CALLBACK callback,PVOID userdata,PTP_CALLBACK_ENVIRON environment)
{
    if (!validate_callback_environment(callback!=NULL,environment)) return NULL;
    struct threadpool_object *timer=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*timer));
    if (!timer) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    timer->callback=callback;
    timer->userdata=userdata;
    timer->finalizer=environment ? environment->FinalizationCallback : NULL;
    timer->type=TP_OBJECT_TYPE_TIMER;
    timer->references=1;
    timer_lock();
    if (!bind_callback_environment(timer,environment)) { release_timer(timer); timer_unlock(); return NULL; }
    if (!timerqueue.scheduler) {
        HANDLE thread=start_timer_thread(NULL,0,timer_dispatcher,NULL,0,NULL);
        if (!thread) { release_timer(timer); timer_unlock(); return NULL; }
        timerqueue.scheduler=TRUE;
        close_timer_thread(thread);
    }
    list_add_tail(&timerqueue.live_timers,&timer->live_entry);
    timer_unlock();
    return (PTP_TIMER)timer;
}

BOOL WINAPI SetThreadpoolTimerEx(PTP_TIMER timer,PFILETIME due,DWORD period,DWORD window)
{
    LARGE_INTEGER deadline;
    if (due) {
        /* FILETIME is only DWORD-aligned. */
        deadline.QuadPart=(ULONGLONG)due->dwHighDateTime<<32|due->dwLowDateTime;
    }
    timer_lock();
    BOOL previous=tp_set_timer_locked(timer,due ? &deadline : NULL,period,window);
    timer_unlock();
    return previous;
}

void WINAPI SetThreadpoolTimer(PTP_TIMER timer,PFILETIME due,DWORD period,DWORD window)
{
    SetThreadpoolTimerEx(timer,due,period,window);
}

static void cancel_threadpool_callbacks(struct threadpool_object *timer)
{
    if (timer->pending) {
        struct timer_work *work,*next;
        LIST_FOR_EACH_ENTRY_SAFE(work,next,&timer->pool->work,struct timer_work,entry) {
            if (work->timer!=timer) continue;
            list_remove(&work->entry);
            timer->pool->queued_work--;
            timer->pending--;
            release_timer(timer);
            timer_heap_free(timer_process_heap(),0,work);
        }
    }
    if (!timer->pending && !timer->running) RtlWakeAllConditionVariable(&timer->finished);
}

static void wait_for_threadpool_callbacks(struct threadpool_object *timer,BOOL cancel_pending)
{
    timer_lock();
    timer->references++;
    if (cancel_pending) cancel_threadpool_callbacks(timer);
    while (timer->pending || timer->running)
        RtlSleepConditionVariableSRW(&timer->finished,&timerqueue.lock,NULL,0);
    release_timer(timer);
    timer_unlock();
}

PTP_WORK WINAPI CreateThreadpoolWork(PTP_WORK_CALLBACK callback,PVOID userdata,PTP_CALLBACK_ENVIRON environment)
{
    if (!validate_callback_environment(callback!=NULL,environment)) return NULL;
    struct threadpool_object *work=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*work));
    if (!work) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    work->type=TP_OBJECT_TYPE_WORK;
    work->work_callback=callback;
    work->userdata=userdata;
    work->finalizer=environment ? environment->FinalizationCallback : NULL;
    work->references=1;
    timer_lock();
    BOOL bound=bind_callback_environment(work,environment);
    if (!bound) release_timer(work);
    timer_unlock();
    if (!bound) return NULL;
    return (PTP_WORK)work;
}

void WINAPI SubmitThreadpoolWork(PTP_WORK handle)
{
    struct threadpool_object *work=(struct threadpool_object *)handle;
    timer_lock();
    if (!work->shutdown && !queue_threadpool_callback(work,0)) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    timer_unlock();
}

void WINAPI WaitForThreadpoolWorkCallbacks(PTP_WORK handle,BOOL cancel_pending)
{
    wait_for_threadpool_callbacks((struct threadpool_object *)handle,cancel_pending);
}

static void prepare_threadpool_shutdown(struct threadpool_object *object)
{
    if (object->shutdown) return;
    object->shutdown=TRUE;
    if (object->type==TP_OBJECT_TYPE_TIMER) {
        if (object->u.timer.timer_pending) {
            list_remove(&object->u.timer.timer_entry);
            object->u.timer.timer_pending=FALSE;
        }
        list_remove(&object->live_entry);
        update_timers(0);
    } else if (object->type==TP_OBJECT_TYPE_WAIT) SetEvent(object->u.wait.changed);
}

static void close_threadpool_object(struct threadpool_object *object)
{
    timer_lock();
    prepare_threadpool_shutdown(object);
    if (!object->owner_closed) {
        object->owner_closed=TRUE;
        release_timer(object);
    }
    timer_unlock();
}

void WINAPI CloseThreadpoolCleanupGroupMembers(PTP_CLEANUP_GROUP handle,BOOL cancel_pending,PVOID cleanup_data)
{
    struct cleanup_group *group=(struct cleanup_group *)handle;
    struct list members=LIST_INIT(members);
    struct threadpool_object *object,*next;

    /* Wine snapshots the group, stops callback sources, cancels the queued
       callbacks as a batch, then waits and invokes cleanup outside the lock. */
    timer_lock();
    list_move_tail(&members,&group->members);
    LIST_FOR_EACH_ENTRY(object,&members,struct threadpool_object,group_entry) {
        object->references++;
        object->group=NULL;
        release_group(group);
        prepare_threadpool_shutdown(object);
        if (cancel_pending) cancel_threadpool_callbacks(object);
    }
    LIST_FOR_EACH_ENTRY_SAFE(object,next,&members,struct threadpool_object,group_entry) {
        while (object->pending || object->running ||
               (object->type==TP_OBJECT_TYPE_WAIT && object->u.wait.dispatcher_running))
            RtlSleepConditionVariableSRW(&object->finished,&timerqueue.lock,NULL,0);
        PTP_CLEANUP_GROUP_CANCEL_CALLBACK callback=cancel_pending && !object->owner_closed ?
            object->cancel_callback : NULL;
        if (object->type!=TP_OBJECT_TYPE_SIMPLE && !object->owner_closed) {
            object->owner_closed=TRUE;
            release_timer(object);
        }
        if (callback) {
            timer_unlock();
            callback(object->userdata,cleanup_data);
            timer_lock();
        }
        list_remove(&object->group_entry);
        release_timer(object);
    }
    timer_unlock();
}

void WINAPI CloseThreadpoolWork(PTP_WORK handle)
{
    close_threadpool_object((struct threadpool_object *)handle);
}

void WINAPI WaitForThreadpoolTimerCallbacks(PTP_TIMER handle,BOOL cancel_pending)
{
    wait_for_threadpool_callbacks(impl_from_TP_TIMER(handle),cancel_pending);
}

void WINAPI CloseThreadpoolTimer(PTP_TIMER handle)
{
    close_threadpool_object(impl_from_TP_TIMER(handle));
}

static struct legacy_queue *find_timer_queue(HANDLE queue)
{
    struct legacy_queue *entry;
    LIST_FOR_EACH_ENTRY(entry,&legacy_queues,struct legacy_queue,entry)
        if ((HANDLE)entry==queue) return entry;
    return NULL;
}

static struct threadpool_object *find_queue_timer(HANDLE queue,HANDLE handle)
{
    struct threadpool_object *timer;
    LIST_FOR_EACH_ENTRY(timer,&timerqueue.live_timers,struct threadpool_object,live_entry)
        if (handle==(HANDLE)timer && timer->u.timer.legacy_callback &&
            queue==(HANDLE)timer->u.timer.queue) return timer;
    return NULL;
}

HANDLE WINAPI CreateTimerQueue(void)
{
    struct legacy_queue *queue=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*queue));
    if (!queue) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    queue->references=1;
    timer_lock();
    list_add_tail(&legacy_queues,&queue->entry);
    timer_unlock();
    return (HANDLE)queue;
}

BOOL WINAPI DeleteTimerQueueEx(HANDLE handle,HANDLE completion)
{
    timer_lock();
    struct legacy_queue *queue=find_timer_queue(handle);
    if (!queue) {
        timer_unlock();
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    list_remove(&queue->entry);
    struct threadpool_object *timer,*next;
    LIST_FOR_EACH_ENTRY_SAFE(timer,next,&timerqueue.live_timers,struct threadpool_object,live_entry) {
        if (timer->u.timer.queue!=queue) continue;
        prepare_threadpool_shutdown(timer);
        release_timer(timer);
    }
    /* Timers removed individually can also have outstanding callbacks.
     * Their queue references last until the final callback returns. */
    if (completion==INVALID_HANDLE_VALUE) {
        while (queue->references>1)
            RtlSleepConditionVariableSRW(&queue->finished,&timerqueue.lock,NULL,0);
    } else queue->completion=completion;
    BOOL pending=queue->references>1;
    release_timer_queue(queue);
    timer_unlock();
    if (pending) SetLastError(ERROR_IO_PENDING);
    return !pending;
}

BOOL WINAPI DeleteTimerQueue(HANDLE queue)
{
    return DeleteTimerQueueEx(queue,NULL);
}

static void CALLBACK run_legacy_queue_timer(PTP_CALLBACK_INSTANCE instance,void *context,PTP_TIMER handle)
{
    struct threadpool_object *timer=impl_from_TP_TIMER(handle);
    if (timer->u.timer.legacy_long) CallbackMayRunLong(instance);
    timer->u.timer.legacy_callback(context,TRUE);
}

BOOL WINAPI CreateTimerQueueTimer(PHANDLE out,HANDLE queue,WAITORTIMERCALLBACK callback,
                                 void *context,DWORD when,DWORD period,ULONG flags)
{
    if (!out || !callback) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags&~(WT_EXECUTEONLYONCE|WT_EXECUTELONGFUNCTION)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }

    PTP_TIMER handle=CreateThreadpoolTimer(run_legacy_queue_timer,context,NULL);
    if (!handle) return FALSE;
    struct threadpool_object *timer=impl_from_TP_TIMER(handle);
    timer_lock();
    if (queue) {
        struct legacy_queue *owner=find_timer_queue(queue);
        if (!owner) {
            prepare_threadpool_shutdown(timer);
            release_timer(timer);
            timer_unlock();
            SetLastError(ERROR_INVALID_HANDLE);
            return FALSE;
        }
        timer->u.timer.queue=owner;
        owner->references++;
    }
    timer->u.timer.legacy_callback=callback;
    timer->u.timer.legacy_long=(flags&WT_EXECUTELONGFUNCTION)!=0;
    LARGE_INTEGER deadline={.QuadPart=-(LONGLONG)when*10000};
    /* As in Wine's legacy queue, the period controls rearming. */
    *out=handle;
    tp_set_timer_locked(handle,&deadline,period,0);
    timer_unlock();
    return TRUE;
}

BOOL WINAPI ChangeTimerQueueTimer(HANDLE queue,HANDLE handle,ULONG when,ULONG period)
{
    timer_lock();
    struct threadpool_object *timer=find_queue_timer(queue,handle);
    if (!timer) {
        timer_unlock();
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    /* Like RtlUpdateTimer, leave expired one-shot timers inactive. */
    if (timer->u.timer.timer_pending) {
        LARGE_INTEGER deadline={.QuadPart=-(LONGLONG)when*10000};
        tp_set_timer_locked((PTP_TIMER)timer,&deadline,period,0);
    }
    timer_unlock();
    return TRUE;
}

BOOL WINAPI DeleteTimerQueueTimer(HANDLE queue,HANDLE handle,HANDLE completion)
{
    timer_lock();
    struct threadpool_object *timer=find_queue_timer(queue,handle);
    if (!timer) {
        timer_unlock();
        SetLastError(queue || handle ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    /* Stop new expirations. Work already handed to the pool retains its
       reference and completes before the event or synchronous deletion. */
    prepare_threadpool_shutdown(timer);
    BOOL pending=timer->pending || timer->running;
    if (completion==INVALID_HANDLE_VALUE) {
        while (timer->pending || timer->running)
            RtlSleepConditionVariableSRW(&timer->finished,&timerqueue.lock,NULL,0);
        pending=FALSE;
    } else timer->u.timer.legacy_completion=completion;
    release_timer(timer);
    timer_unlock();
    if (pending) SetLastError(ERROR_IO_PENDING);
    return !pending;
}

/* Wine waits on the subscription and its update event together so changing
 * the subscription does not poll or consume a signal from the old handle. */
static DWORD WINAPI threadpool_wait_dispatcher(void *argument)
{
    struct threadpool_object *wait=argument;
    timer_lock();
    while (!wait->shutdown) {
        if (wait->u.wait.cancel_result) {
            *wait->u.wait.cancel_result=wait->u.wait.object!=NULL;
            wait->u.wait.cancel_result=NULL;
            wait->u.wait.object=wait->u.wait.replacement;
            wait->u.wait.deadline=wait->u.wait.replacement_deadline;
            ResetEvent(wait->u.wait.changed);
            RtlWakeAllConditionVariable(&wait->u.wait.ack);
        }
        struct { DWORD object,pad; LONGLONG deadline; } request={
            .object=wait->u.wait.deadline ? (ULONG_PTR)wait->u.wait.object : 0,
            .deadline=wait->u.wait.object ? wait->u.wait.deadline : MAXLONGLONG
        };
        timer_unlock();
        NTSTATUS status=GuiRequest(NULL,GUI_WAIT_PAIR,(ULONG_PTR)wait->u.wait.changed,(unsigned *)&request);
        timer_lock();
        if (!wait->shutdown && wait->u.wait.object && status!=STATUS_WAIT_0) {
            wait->u.wait.object=NULL;
            if (status==STATUS_WAIT_0+1 || status==STATUS_TIMEOUT)
                queue_threadpool_callback(wait,status==STATUS_WAIT_0+1 ? WAIT_OBJECT_0 : WAIT_TIMEOUT);
        }
    }
    if (wait->u.wait.cancel_result) {
        *wait->u.wait.cancel_result=FALSE;
        wait->u.wait.cancel_result=NULL;
        RtlWakeAllConditionVariable(&wait->u.wait.ack);
    }
    close_timer_thread(wait->u.wait.changed);
    wait->u.wait.dispatcher_running=FALSE;
    RtlWakeAllConditionVariable(&wait->finished);
    release_timer(wait);
    timer_unlock();
    return 0;
}

PTP_WAIT WINAPI CreateThreadpoolWait(PTP_WAIT_CALLBACK callback,PVOID userdata,PTP_CALLBACK_ENVIRON environment)
{
    if (!validate_callback_environment(callback!=NULL,environment)) return NULL;
    if (GuiRequest(NULL,GUI_WAIT_PAIR,0,NULL)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct threadpool_object *wait=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*wait));
    if (!wait) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    wait->type=TP_OBJECT_TYPE_WAIT;
    wait->wait_callback=callback;
    wait->userdata=userdata;
    wait->finalizer=environment ? environment->FinalizationCallback : NULL;
    wait->references=1;
    wait->u.wait.changed=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (wait->u.wait.changed) {
        timer_lock();
        HANDLE thread=bind_callback_environment(wait,environment) ?
            start_timer_thread(NULL,0,threadpool_wait_dispatcher,wait,0,NULL) : NULL;
        if (thread) {
            wait->references++;
            wait->u.wait.dispatcher_running=TRUE;
            timer_unlock();
            close_timer_thread(thread);
            return (PTP_WAIT)wait;
        }
        const DWORD error=GetLastError();
        close_timer_thread(wait->u.wait.changed);
        release_timer(wait);
        timer_unlock();
        SetLastError(error);
        return NULL;
    }
    DWORD error=GetLastError();
    timer_heap_free(timer_process_heap(),0,wait);
    SetLastError(error);
    return NULL;
}

BOOL WINAPI SetThreadpoolWaitEx(PTP_WAIT handle,HANDLE object,PFILETIME due,PVOID reserved)
{
    if (reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    LONGLONG deadline=MAXLONGLONG;
    if (due) {
        deadline=(ULONGLONG)due->dwHighDateTime<<32|due->dwLowDateTime;
    }
    struct threadpool_object *wait=(struct threadpool_object *)handle;
    BOOL canceled=FALSE;
    timer_lock();
    wait->references++;
    while (wait->u.wait.cancel_result)
        RtlSleepConditionVariableSRW(&wait->u.wait.ack,&timerqueue.lock,NULL,0);
    if (wait->shutdown) {
        release_timer(wait);
        timer_unlock();
        return FALSE;
    }
    wait->u.wait.cancel_result=&canceled;
    wait->u.wait.replacement=object;
    wait->u.wait.replacement_deadline=deadline;
    SetEvent(wait->u.wait.changed);
    while (wait->u.wait.cancel_result==&canceled)
        RtlSleepConditionVariableSRW(&wait->u.wait.ack,&timerqueue.lock,NULL,0);
    release_timer(wait);
    timer_unlock();
    return canceled;
}

void WINAPI SetThreadpoolWait(PTP_WAIT wait,HANDLE object,PFILETIME due)
{
    SetThreadpoolWaitEx(wait,object,due,NULL);
}

void WINAPI WaitForThreadpoolWaitCallbacks(PTP_WAIT handle,BOOL cancel_pending)
{
    wait_for_threadpool_callbacks((struct threadpool_object *)handle,cancel_pending);
}

void WINAPI CloseThreadpoolWait(PTP_WAIT handle)
{
    close_threadpool_object((struct threadpool_object *)handle);
}

/* RegisterWaitForSingleObject uses the same pair-wait dispatcher as TP_WAIT.
 * The pool owns a reference until the callback returns, even if it unregisters
 * itself. Serialize repeated notifications for a permanently signaled object. */
static struct list legacy_waits=LIST_INIT(legacy_waits);

static void arm_legacy_wait(struct threadpool_object *wait)
{
    LARGE_INTEGER deadline={.QuadPart=-(LONGLONG)wait->u.wait.legacy_timeout*10000};
    SetThreadpoolWait((PTP_WAIT)wait,wait->u.wait.legacy_object,
                      wait->u.wait.legacy_timeout==INFINITE ? NULL : (FILETIME *)&deadline);
}

static void CALLBACK run_legacy_wait(PTP_CALLBACK_INSTANCE instance,void *data,PTP_WAIT handle,TP_WAIT_RESULT result)
{
    struct threadpool_object *wait=(struct threadpool_object *)handle;
    wait->u.wait.legacy_callback(data,result==WAIT_TIMEOUT);
    if (!(wait->u.wait.legacy_flags&WT_EXECUTEONLYONCE)) arm_legacy_wait(wait);
}

BOOL WINAPI RegisterWaitForSingleObject(HANDLE *out,HANDLE object,WAITORTIMERCALLBACK callback,
                                       void *data,DWORD timeout,DWORD flags)
{
    if (!out || !object || !callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (flags&~(WT_EXECUTEONLYONCE|WT_EXECUTELONGFUNCTION|WT_EXECUTEINWAITTHREAD)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    PTP_WAIT handle=CreateThreadpoolWait(run_legacy_wait,data,NULL);
    if (!handle) return FALSE;
    struct threadpool_object *wait=(struct threadpool_object *)handle;
    wait->u.wait.legacy_callback=callback;
    wait->u.wait.legacy_object=object;
    wait->u.wait.legacy_timeout=timeout;
    wait->u.wait.legacy_flags=flags;
    timer_lock();
    list_add_tail(&legacy_waits,&wait->live_entry);
    *out=(HANDLE)wait;
    timer_unlock();
    arm_legacy_wait(wait);
    return TRUE;
}

BOOL WINAPI UnregisterWaitEx(HANDLE handle,HANDLE completion)
{
    struct threadpool_object *candidate,*wait=NULL;
    timer_lock();
    LIST_FOR_EACH_ENTRY(candidate,&legacy_waits,struct threadpool_object,live_entry)
        if ((HANDLE)candidate==handle) { wait=candidate; break; }
    if (!wait) { timer_unlock(); SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    list_remove(&wait->live_entry);
    prepare_threadpool_shutdown(wait);
    BOOL pending=wait->pending || wait->running;
    if (completion==INVALID_HANDLE_VALUE) {
        while (wait->pending || wait->running || wait->u.wait.dispatcher_running)
            RtlSleepConditionVariableSRW(&wait->finished,&timerqueue.lock,NULL,0);
        pending=FALSE;
    } else wait->u.wait.legacy_completion=completion;
    release_timer(wait);
    timer_unlock();
    if (pending) SetLastError(ERROR_IO_PENDING);
    return !pending;
}

BOOL WINAPI UnregisterWait(HANDLE handle)
{
    return UnregisterWaitEx(handle,NULL);
}
