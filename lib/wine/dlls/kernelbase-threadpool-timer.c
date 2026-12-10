/* Compact backend for Wine ntdll/threadpool.c's timer queue. Guest condition
 * variables replace the native two-timer wait and idle worker events. */
#define _KERNEL32_
#include <windows.h>
#include <ntstatus.h>
#include <wine/list.h>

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

#define TRACE(...) ((void)0)
#define assert(expression) do { if (!(expression)) __builtin_trap(); } while (0)
enum { TP_OBJECT_TYPE_TIMER, MAX_TIMER_WORKERS=32 };

struct threadpool_object {
    struct list live_entry;
    PTP_TIMER_CALLBACK callback;
    PTP_SIMPLE_CALLBACK finalizer;
    PVOID userdata;
    unsigned references,pending,running,type;
    BOOL shutdown;
    CONDITION_VARIABLE finished;
    struct {
        struct {
            struct list timer_entry;
            ULONGLONG timeout;
            DWORD period,window_length;
            BOOL timer_pending,timer_set;
        } timer;
    } u;
};

struct timer_work {
    struct list entry;
    struct threadpool_object *timer;
};

static struct {
    SRWLOCK lock;
    CONDITION_VARIABLE changed,work_available;
    struct list abs_timers,rel_timers,live_timers,work;
    unsigned workers,idle_workers,queued_work;
    BOOL scheduler;
} timerqueue={.abs_timers=LIST_INIT(timerqueue.abs_timers),.rel_timers=LIST_INIT(timerqueue.rel_timers),
    .live_timers=LIST_INIT(timerqueue.live_timers),.work=LIST_INIT(timerqueue.work)};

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

static void release_timer(struct threadpool_object *timer)
{
    if (!--timer->references) timer_heap_free(timer_process_heap(),0,timer);
}

static DWORD WINAPI run_timer_work(void *unused)
{
    timer_lock();
    for (;;) {
        while (list_empty(&timerqueue.work)) {
            LARGE_INTEGER idle={.QuadPart=-50000000};
            timerqueue.idle_workers++;
            NTSTATUS status=RtlSleepConditionVariableSRW(&timerqueue.work_available,&timerqueue.lock,&idle,0);
            timerqueue.idle_workers--;
            if (status && list_empty(&timerqueue.work)) {
                timerqueue.workers--;
                timer_unlock();
                return 0;
            }
        }
        struct timer_work *work=LIST_ENTRY(list_head(&timerqueue.work),struct timer_work,entry);
        struct threadpool_object *timer=work->timer;
        list_remove(&work->entry);
        timerqueue.queued_work--;
        timer->pending--;
        timer->running++;
        timer_unlock();

        /* Callback-instance actions belong to the broader threadpool API.
         * This guest instance is distinct for every concurrent invocation. */
        struct { struct threadpool_object *object; } instance={timer};
        PTP_CALLBACK_INSTANCE callback_instance=(PTP_CALLBACK_INSTANCE)&instance;
        timer->callback(callback_instance,timer->userdata,(PTP_TIMER)timer);
        if (timer->finalizer) timer->finalizer(callback_instance,timer->userdata);

        timer_lock();
        timer->running--;
        if (!timer->pending && !timer->running) RtlWakeAllConditionVariable(&timer->finished);
        release_timer(timer);
        timer_heap_free(timer_process_heap(),0,work);
    }
}

static BOOL start_timer_worker(void)
{
    HANDLE thread=start_timer_thread(NULL,0,run_timer_work,NULL,0,NULL);
    if (!thread) return FALSE;
    timerqueue.workers++;
    close_timer_thread(thread);
    return TRUE;
}

/* Like Wine's tp_object_submit, keep the object referenced until the queued
 * callback is run or explicitly canceled by a waiter. */
static void tp_object_submit(struct threadpool_object *timer,BOOL unused)
{
    struct timer_work *work=timer_heap_alloc(timer_process_heap(),0,sizeof(*work));
    if (!work) return;
    if (timerqueue.workers<MAX_TIMER_WORKERS && timerqueue.queued_work>=timerqueue.idle_workers &&
        !start_timer_worker() && !timerqueue.workers) {
        timer_heap_free(timer_process_heap(),0,work);
        return;
    }
    work->timer=timer;
    timer->references++;
    timer->pending++;
    timerqueue.queued_work++;
    list_add_tail(&timerqueue.work,&work->entry);
    RtlWakeConditionVariable(&timerqueue.work_available);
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

PTP_TIMER WINAPI CreateThreadpoolTimer(PTP_TIMER_CALLBACK callback,PVOID userdata,PTP_CALLBACK_ENVIRON environment)
{
    if (!callback || (environment && environment->Version!=1 && environment->Version!=3)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (environment && (environment->Pool || environment->CleanupGroup || environment->RaceDll ||
        environment->ActivationContext || (environment->u.Flags&~1u))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct threadpool_object *timer=timer_heap_alloc(timer_process_heap(),HEAP_ZERO_MEMORY,sizeof(*timer));
    if (!timer) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    timer->callback=callback;
    timer->userdata=userdata;
    timer->finalizer=environment ? environment->FinalizationCallback : NULL;
    timer->type=TP_OBJECT_TYPE_TIMER;
    timer->references=1;
    timer_lock();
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
    return tp_set_timer(timer,due ? &deadline : NULL,period,window);
}

void WINAPI SetThreadpoolTimer(PTP_TIMER timer,PFILETIME due,DWORD period,DWORD window)
{
    SetThreadpoolTimerEx(timer,due,period,window);
}

void WINAPI WaitForThreadpoolTimerCallbacks(PTP_TIMER handle,BOOL cancel_pending)
{
    struct threadpool_object *timer=impl_from_TP_TIMER(handle);
    timer_lock();
    timer->references++;
    if (cancel_pending && timer->pending) {
        struct timer_work *work,*next;
        LIST_FOR_EACH_ENTRY_SAFE(work,next,&timerqueue.work,struct timer_work,entry) {
            if (work->timer!=timer) continue;
            list_remove(&work->entry);
            timerqueue.queued_work--;
            timer->pending--;
            release_timer(timer);
            timer_heap_free(timer_process_heap(),0,work);
        }
    }
    if (!timer->pending && !timer->running) RtlWakeAllConditionVariable(&timer->finished);
    while (timer->pending || timer->running)
        RtlSleepConditionVariableSRW(&timer->finished,&timerqueue.lock,NULL,0);
    release_timer(timer);
    timer_unlock();
}

void WINAPI CloseThreadpoolTimer(PTP_TIMER handle)
{
    struct threadpool_object *timer=impl_from_TP_TIMER(handle);
    timer_lock();
    if (timer->u.timer.timer_pending) {
        list_remove(&timer->u.timer.timer_entry);
        timer->u.timer.timer_pending=FALSE;
    }
    timer->shutdown=TRUE;
    list_remove(&timer->live_entry);
    release_timer(timer);
    update_timers(0);
    timer_unlock();
}
