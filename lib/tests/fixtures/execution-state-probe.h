/* Query outstanding requests before and after the owner exits, keeping
 * the thread handle open so that the object itself is still alive. */
static HANDLE execution_ready,execution_resume;
static EXECUTION_STATE (WINAPI *request_execution)(EXECUTION_STATE);

static DWORD WINAPI display_request(void *unused)
{
    if (request_execution(ES_CONTINUOUS|ES_DISPLAY_REQUIRED)!=ES_CONTINUOUS ||
        !SetEvent(execution_ready) || WaitForSingleObject(execution_resume,5000)!=WAIT_OBJECT_0)
        ExitProcess(371);
    return 0;
}

static void check_execution_state(void)
{
    HMODULE power=LoadLibraryW(L"powrprof.dll");
    LONG (WINAPI *query)(POWER_INFORMATION_LEVEL,void *,ULONG,void *,ULONG)=
        (void *)GetProcAddress(power,"CallNtPowerInformation");
    request_execution=(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetThreadExecutionState");
    const DWORD continuous=ES_CONTINUOUS|ES_SYSTEM_REQUIRED;
    DWORD state=0;
    if (!query || !request_execution || request_execution(continuous)!=ES_CONTINUOUS ||
        request_execution(ES_DISPLAY_REQUIRED)!=continuous ||
        request_execution(ES_CONTINUOUS|ES_USER_PRESENT) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        request_execution(ES_AWAYMODE_REQUIRED) ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) ||
        state!=(ES_USER_PRESENT|ES_SYSTEM_REQUIRED)) ExitProcess(372);
    execution_ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    execution_resume=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE thread=CreateThread(NULL,0,display_request,NULL,0,NULL);
    if (!execution_ready || !execution_resume || !thread ||
        WaitForSingleObject(execution_ready,5000)!=WAIT_OBJECT_0 ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) ||
        state!=(ES_USER_PRESENT|ES_SYSTEM_REQUIRED|ES_DISPLAY_REQUIRED) ||
        request_execution(ES_CONTINUOUS)!=continuous ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) ||
        state!=(ES_USER_PRESENT|ES_DISPLAY_REQUIRED)) ExitProcess(373);
    if (!SetEvent(execution_resume) || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) || state!=ES_USER_PRESENT)
        ExitProcess(374);
    CloseHandle(thread);
    CloseHandle(execution_ready);
    CloseHandle(execution_resume);

    REASON_CONTEXT reason={
        .Version=POWER_REQUEST_CONTEXT_VERSION,.Flags=POWER_REQUEST_CONTEXT_SIMPLE_STRING,
        .Reason.SimpleReasonString=L"Display request"
    };
    HANDLE request=PowerCreateRequest(&reason),copy;
    if (request==INVALID_HANDLE_VALUE ||
        !DuplicateHandle(GetCurrentProcess(),request,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !PowerSetRequest(request,PowerRequestDisplayRequired) ||
        !PowerSetRequest(copy,PowerRequestDisplayRequired) ||
        !PowerClearRequest(request,PowerRequestDisplayRequired) || !CloseHandle(request) ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) ||
        state!=(ES_USER_PRESENT|ES_DISPLAY_REQUIRED) || !CloseHandle(copy) ||
        query(SystemExecutionState,NULL,0,&state,sizeof(state)) || state!=ES_USER_PRESENT)
        ExitProcess(375);
    FreeLibrary(power);
}
