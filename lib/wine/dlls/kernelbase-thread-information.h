__declspec(dllimport) NTSTATUS WINAPI NtSetInformationThread(HANDLE,ULONG,void *,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtQueryInformationThread(HANDLE,ULONG,void *,ULONG,ULONG *);

/* Use Wine's Win32-to-NT forwarding pattern for the dynamic-code class.
 * The guest has no page-priority, absolute-CPU, or throttling policy. */
static NTSTATUS get_thread_policy_class(THREAD_INFORMATION_CLASS type)
{
    switch (type) {
    case ThreadDynamicCodePolicy: return STATUS_SUCCESS;
    case ThreadMemoryPriority:
    case ThreadAbsoluteCpuPriority:
    case ThreadPowerThrottling: return STATUS_NOT_SUPPORTED;
    default: return STATUS_INVALID_PARAMETER;
    }
}

BOOL WINAPI SetThreadInformation(HANDLE thread,THREAD_INFORMATION_CLASS type,void *info,DWORD size)
{
    NTSTATUS status=get_thread_policy_class(type);
    if (!status) status=NtSetInformationThread(thread,42,info,size);
    return set_ntstatus(status);
}

BOOL WINAPI GetThreadInformation(HANDLE thread,THREAD_INFORMATION_CLASS type,void *info,DWORD size)
{
    NTSTATUS status=get_thread_policy_class(type);
    if (!status) status=NtQueryInformationThread(thread,42,info,size,NULL);
    return set_ntstatus(status);
}
