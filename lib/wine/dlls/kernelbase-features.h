/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Execute has no staged feature overrides in either the boot or runtime
 * store. Callers use their compiled defaults when an ID is absent. */
ULONGLONG WINAPI ExecuteRtlQueryFeatureConfigurationChangeStamp(void)
{
#ifdef _WIN64
    const KUSER_SHARED_DATA *shared=(const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA;
    return shared->FeatureConfigurationChangeStamp.LowPart;
#else
    /* KUSER_SHARED_DATA has the same field offset in both views. */
    return *(volatile const DWORD *)(EXECUTE_SHARED_USER_DATA + 0xa90);
#endif
}

NTSTATUS WINAPI ExecuteRtlQueryFeatureConfiguration(ULONG id,ULONG type,ULONGLONG *stamp,void *config)
{
    if (type>1 || !stamp || !config) return STATUS_INVALID_PARAMETER;
    *stamp=ExecuteRtlQueryFeatureConfigurationChangeStamp();
    return STATUS_NOT_FOUND;
}

NTSTATUS WINAPI ExecuteRtlQueryAllFeatureConfigurations(ULONG type,ULONGLONG *stamp,void *configs,SIZE_T *count)
{
    if (type>1 || !count) return STATUS_INVALID_PARAMETER;
    if (stamp) *stamp=ExecuteRtlQueryFeatureConfigurationChangeStamp();
    *count=0;
    return STATUS_SUCCESS;
}

typedef void (NTAPI *feature_change_callback)(void *);
struct feature_watch {
    struct feature_watch *next;
    feature_change_callback callback;
    void *context;
    PTP_WORK work;
    LONG thread;
};
static RTL_SRWLOCK feature_watch_lock;
static struct feature_watch *feature_watches;

static void CALLBACK feature_changed(PTP_CALLBACK_INSTANCE instance,void *arg,PTP_WORK work)
{
    struct feature_watch *watch=arg;
    InterlockedExchange(&watch->thread,GetCurrentThreadId());
    /* The callback may unregister itself and free the watch. */
    watch->callback(watch->context);
}

NTSTATUS WINAPI ExecuteRtlRegisterFeatureConfigurationChangeNotification(feature_change_callback callback,
        void *context,const ULONGLONG *observed,HANDLE *handle)
{
    if (!callback || !handle) return STATUS_INVALID_PARAMETER;
    struct feature_watch *watch=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*watch));
    if (!watch) return STATUS_NO_MEMORY;
    watch->callback=callback;
    watch->context=context;
    /* The guest revision is stable. A stale stamp already differs at
     * registration and requires a single asynchronous notification. */
    if (observed && *observed!=ExecuteRtlQueryFeatureConfigurationChangeStamp()) {
        watch->work=CreateThreadpoolWork(feature_changed,watch,NULL);
        if (!watch->work) {
            HeapFree(GetProcessHeap(),0,watch);
            return STATUS_NO_MEMORY;
        }
    }
    RtlAcquireSRWLockExclusive(&feature_watch_lock);
    watch->next=feature_watches;
    feature_watches=watch;
    *handle=watch;
    if (watch->work) SubmitThreadpoolWork(watch->work);
    RtlReleaseSRWLockExclusive(&feature_watch_lock);
    return STATUS_SUCCESS;
}

BOOLEAN WINAPI ExecuteRtlUnregisterFeatureConfigurationChangeNotification(HANDLE handle)
{
    RtlAcquireSRWLockExclusive(&feature_watch_lock);
    struct feature_watch **link=&feature_watches,*watch;
    while ((watch=*link) && watch!=handle) link=&watch->next;
    if (watch) *link=watch->next;
    RtlReleaseSRWLockExclusive(&feature_watch_lock);
    if (!watch) return FALSE;
    if (watch->work) {
        if ((DWORD)InterlockedCompareExchange(&watch->thread,0,0)!=GetCurrentThreadId())
            WaitForThreadpoolWorkCallbacks(watch->work,TRUE);
        CloseThreadpoolWork(watch->work);
    }
    HeapFree(GetProcessHeap(),0,watch);
    return TRUE;
}
