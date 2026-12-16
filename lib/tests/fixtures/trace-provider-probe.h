static ULONG WINAPI trace_request(ULONG code,void *context,ULONG *size,void *buffer)
{
    ExitProcess(78);
}

typedef ULONG (WINAPI *trace_activity)(ULONG, GUID *);

static const ULONGLONG energy_saver_state=0x41c6013da3bc2075ull;
static const ULONGLONG dx_database_state=0x41c61629a3bd0075ull;
static const GUID query_state_type={0x93f8ef06,0xca4e,0x47be,{0x90,0xd3,0x61,0x95,0x5e,0x3f,0xaf,0x80}};

struct query_state_result
{
    ULONG stamp,calls;
};

static LONG WINAPI query_state_callback(ULONGLONG name,ULONG stamp,const GUID *type,void *context,
                                         const void *data,ULONG size)
{
    struct query_state_result *result=context;
    if (type!=&query_state_type || result->stamp!=stamp || !data) ExitProcess(560);
    if (name==energy_saver_state) {
        const ULONG *values=data;
        if (stamp!=1 || size!=8 || values[0]!=1 || values[1]!=~0u) ExitProcess(561);
    } else if (name!=dx_database_state || stamp || size) ExitProcess(562);
    ++result->calls;
    return (LONG)0xc000000d;
}

static void check_query_wnf(HMODULE ntdll)
{
    LONG (WINAPI *query)(ULONG *,ULONGLONG,__typeof__(&query_state_callback),void *,const GUID *)=
        (void *)required(ntdll,"RtlQueryWnfStateData");
    LONG (WINAPI *scoped)(ULONG *,ULONGLONG,const void *,__typeof__(&query_state_callback),void *,const GUID *)=
        (void *)required(ntdll,"RtlQueryWnfStateDataWithExplicitScope");
    struct query_state_result result={11,0};
    if (query(&result.stamp,energy_saver_state,query_state_callback,&result,&query_state_type)!=(LONG)0xc000000d ||
        result.stamp!=1 || result.calls!=1) ExitProcess(563);
    if (scoped(&result.stamp,dx_database_state,NULL,query_state_callback,&result,&query_state_type)!=(LONG)0xc000000d ||
        result.stamp || result.calls!=2) ExitProcess(564);
    if (scoped(&result.stamp,energy_saver_state,&result,query_state_callback,&result,&query_state_type)!=(LONG)0xc00000bb ||
        query(&result.stamp,energy_saver_state+1,query_state_callback,&result,&query_state_type)!=(LONG)0xc00000bb ||
        result.stamp || result.calls!=2) ExitProcess(565);
}

static BOOL same_activity(const GUID *left, const GUID *right)
{
    const BYTE *a = (const BYTE *)left, *b = (const BYTE *)right;
    for (unsigned i = 0; i < sizeof(*left); i++)
        if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static DWORD WINAPI check_new_thread_activity(void *control)
{
    GUID id, zero = {0};
    return ((trace_activity)control)(1, &id) || !same_activity(&id, &zero);
}

static void check_classic_trace(HMODULE module, const GUID *provider)
{
    trace_activity activity = (void *)required(module, "EventActivityIdControl");
    ULONG (WINAPI *flags)(ULONGLONG) = (void *)required(module, "GetTraceEnableFlags");
    UCHAR (WINAPI *level)(ULONGLONG) = (void *)required(module, "GetTraceEnableLevel");
    ULONGLONG (WINAPI *logger)(void *) = (void *)required(module, "GetTraceLoggerHandle");
    ULONG (WINAPI *event)(ULONGLONG, void *) = (void *)required(module, "TraceEvent");
    ULONG (__cdecl *message)(ULONGLONG, ULONG, const GUID *, ULONG, ...) =
        (void *)required(module, "TraceMessage");
    GUID original, id = *provider, next, current;
    if (activity(1, &original) || activity(2, &id) ||
        activity(3, &next) || activity(1, &current) || !same_activity(&current, provider) ||
        same_activity(&next, provider) || (next.Data3 & 0xf000) != 0x4000 ||
        (next.Data4[0] & 0xc0) != 0x80)
        ExitProcess(433);
    id = next;
    if (activity(4, &id) || !same_activity(&id, provider) ||
        activity(5, &id) || !same_activity(&id, &next) ||
        activity(1, &current) || same_activity(&current, &next) ||
        activity(6, &id) != ERROR_INVALID_PARAMETER)
        ExitProcess(434);
    HANDLE thread = CreateThread(NULL, 0, check_new_thread_activity, (void *)activity, 0, NULL);
    DWORD result;
    if (!thread || WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &result) || result || activity(1, &id) ||
        !same_activity(&id, &current) || activity(2, &original))
        ExitProcess(435);
    CloseHandle(thread);
    struct {
        ULONG size, provider;
        ULONGLONG context;
        BYTE rest[32];
    } callback = {sizeof(callback), 0, 0x1234567800050001ULL, {0}};
    if (logger(&callback) != callback.context || flags(callback.context) != 0x12345678 ||
        level(callback.context) != 5 || logger(NULL) != ~(ULONGLONG)0 ||
        GetLastError() != ERROR_INVALID_PARAMETER || event(0, NULL) != ERROR_INVALID_PARAMETER ||
        event(0, &callback) != ERROR_INVALID_HANDLE ||
        message(0, 0, provider, 0, NULL) != ERROR_INVALID_HANDLE)
        ExitProcess(436);
}

static void check_trace_provider(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"), adv=LoadLibraryW(L"advapi32.dll");
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    LONG (WINAPI *log_codepath)(const DWORD *)=(void *)required(ntdll,"RtlLogUnexpectedCodepath");
    const DWORD codepath[]={0x87654321,0x1234,0xabcdef};
    SetLastError(123);
    if (log_codepath(codepath) || log_codepath(NULL)!=(LONG)0xc0000005 || GetLastError()!=123)
        ExitProcess(510);
    ULONG (WINAPI *reg)(const GUID *,void *,void *,ULONGLONG *)=(void *)required(base,"EventRegister");
    ULONG (WINAPI *drop)(ULONGLONG)=(void *)required(base,"EventUnregister");
    ULONG (WINAPI *set)(ULONGLONG,ULONG,void *,ULONG)=(void *)required(adv,"EventSetInformation");
    ULONG (WINAPI *write)(ULONGLONG,const void *,const GUID *,const GUID *,ULONG,void *)=
        (void *)required(adv,"EventWriteTransfer");
    ULONG (WINAPI *event_write)(ULONGLONG,const void *,ULONG,void *)=
        (void *)required(base,"EventWrite");
    if ((FARPROC)event_write!=required(ntdll,"EtwEventWrite")) ExitProcess(549);
    GUID id={0x2591a730,0x8119,0x4007,{0x98,0xbb,1,2,3,4,5,6}};
    ULONG (WINAPI *write_unregistered)(const GUID *,const void *,ULONG,const void *)=
        (void *)required(ntdll,"EtwEventWriteNoRegistration");
    BYTE event_descriptor[16]={0};
    if (write_unregistered(&id,event_descriptor,0,NULL)!=ERROR_WMI_GUID_NOT_FOUND ||
        write_unregistered(&id,NULL,0,NULL)!=ERROR_INVALID_PARAMETER)
        ExitProcess(550);
    BOOLEAN (WINAPI *enabled)(ULONGLONG,const void *)=(void *)required(base,"EventEnabled");
    BOOLEAN (WINAPI *provider_enabled)(ULONGLONG,BYTE,ULONGLONG)=(void *)required(adv,"EventProviderEnabled");
    if ((FARPROC)enabled!=required(ntdll,"EtwEventEnabled") ||
        (FARPROC)enabled!=required(adv,"EventEnabled") ||
        (FARPROC)provider_enabled!=required(ntdll,"EtwEventProviderEnabled") ||
        (FARPROC)provider_enabled!=required(base,"EventProviderEnabled")) ExitProcess(551);
    ULONGLONG a=0,b=0;
    BYTE traits[]={5,0,'p','1',0}, descriptor[16]={0};
    if (reg(&id,NULL,NULL,&a) || reg(&id,NULL,NULL,&b) || !a || !b || a==b ||
        enabled(a,descriptor) || provider_enabled(a,4,1) ||
        set(a,2,traits,sizeof(traits)) || write(a,descriptor,NULL,NULL,0,NULL) || event_write(a,descriptor,1,NULL) ||
        event_write(a,NULL,0,NULL)!=ERROR_INVALID_PARAMETER || drop(a) ||
        event_write(a,descriptor,0,NULL)!=ERROR_INVALID_HANDLE ||
        write(a,descriptor,NULL,NULL,0,NULL)!=ERROR_INVALID_HANDLE ||
        drop(a)!=ERROR_INVALID_HANDLE || write(b,descriptor,NULL,NULL,0,NULL) || drop(b))
        ExitProcess(77);
    check_query_wnf(ntdll);
    struct trace_class { const GUID *guid; HANDLE handle; } classes[2]={{&id,NULL},{&id,NULL}};
    static const char *classic_exports[]={"RegisterTraceGuidsW","UnregisterTraceGuids","GetTraceLoggerHandle",
        "GetTraceEnableLevel","GetTraceEnableFlags","TraceMessage","EventActivityIdControl","TraceEvent"};
    for (unsigned i=0;i<ARRAYSIZE(classic_exports);++i)
        if (required(base,classic_exports[i])!=required(adv,classic_exports[i])) ExitProcess(2115);
    ULONG (WINAPI *reg_classic)(__typeof__(&trace_request),void *,const GUID *,ULONG,
        struct trace_class *,LPCWSTR,LPCWSTR,ULONGLONG *)=(void *)required(base,"RegisterTraceGuidsW");
    ULONG (WINAPI *drop_classic)(ULONGLONG)=(void *)required(adv,"UnregisterTraceGuids");
    if (reg_classic(trace_request,NULL,&id,2,classes,NULL,NULL,&a) || !a ||
        !classes[0].handle || !classes[1].handle || classes[0].handle==classes[1].handle ||
        drop(a)!=ERROR_INVALID_HANDLE || drop_classic(a) || drop_classic(a)!=ERROR_INVALID_HANDLE)
        ExitProcess(79);
    HMODULE sechost=LoadLibraryW(L"sechost.dll");
    ULONG (WINAPI *reg_ansi)(__typeof__(&trace_request),void *,const GUID *,ULONG,
        struct trace_class *,LPCSTR,LPCSTR,ULONGLONG *)=(void *)required(sechost,"RegisterTraceGuidsA");
    classes[0].handle=NULL;
    b=0;
    if ((FARPROC)reg_ansi!=required(adv,"RegisterTraceGuidsA") ||
        (FARPROC)reg_ansi!=required(ntdll,"EtwRegisterTraceGuidsA") ||
        reg_ansi(NULL,NULL,&id,1,classes,NULL,NULL,&b)!=ERROR_INVALID_PARAMETER ||
        reg_ansi(trace_request,NULL,&id,1,classes,NULL,NULL,&b) || !b || b==a ||
        !classes[0].handle || drop(b)!=ERROR_INVALID_HANDLE || drop_classic(b) ||
        drop_classic(b)!=ERROR_INVALID_HANDLE) ExitProcess(2116);
    FreeLibrary(sechost);
    FreeLibrary(ntdll);
    check_classic_trace(base, &id);
}
