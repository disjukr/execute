#include <windows.h>
#include <intrin.h>
#include <wtsapi32.h>
#include <mmsystem.h>
#include "wow64-static-tls.h"
#include "process-image.h"
#include "volume-search.h"
#include "process-dep.h"
#include "feature-configuration.h"
#include "waitable-timer-probe.h"
#include "waitable-timer-deadline-probe.h"

static DWORD fls;
static volatile LONG destructors;
static volatile LONG shared_value __attribute__((section(".shared")))=17;

static void WINAPI destroy_slot(void *value)
{
    if ((DWORD)value==GetCurrentThreadId()) InterlockedIncrement(&destructors);
}

struct context {
    DWORD parent,index,teb,child,started,child_teb;
    HANDLE event;
    HMODULE late,child_module;
    CRITICAL_SECTION lock;
    LONG stage;
};
static DWORD WINAPI worker(void *param)
{
    struct context *ctx=param;
    if (InterlockedExchange(&shared_value,42)!=17) return 34;
    if (!static_data() || static_data()[1]!=GetCurrentThreadId() || static_data()[2]) return 24;
    static_data()[2]=99;
    DWORD id=GetCurrentThreadId();
    if (FlsGetValue(fls) || !FlsSetValue(fls,(void *)id) || (DWORD)FlsGetValue(fls)!=id) return 32;
    ctx->child_teb=__readfsdword(0x18);
    if (id==ctx->parent || id!=ctx->child || __readfsdword(0x18)==ctx->teb ||
        __readfsdword(0x24)!=id || !GetModuleHandleW(NULL)) return 10;
    HMODULE lib=GetModuleHandleW(L"kernel32");
    if (!lib || !GetProcAddress(lib,"CreateThread")) return 11;
    if (TlsGetValue(ctx->index) || !TlsSetValue(ctx->index,ctx)) return 12;
    LARGE_INTEGER hz,begin,end;
    SetLastError(0x8abcdeff);
    if (!QueryPerformanceFrequency(&hz) || hz.QuadPart<=0 ||
        !QueryPerformanceCounter(&begin) || GetCurrentProcessId()!=__readfsdword(0x20) ||
        GetLastError()!=0x8abcdeff) return 16;
    DWORD before=GetTickCount(), tick=timeGetTime(), after=GetTickCount();
    if (!QueryPerformanceCounter(&end) || end.QuadPart<begin.QuadPart) return 17;
    if ((LONG)(before-ctx->started)<0 || (LONG)(tick-before)<0 || (LONG)(after-tick)<0)
        return 15;
    InterlockedIncrement(&ctx->stage);
    if (!SetEvent(ctx->event)) return 13;
    EnterCriticalSection(&ctx->lock);
    if (ctx->stage!=2 || TlsGetValue(ctx->index)!=ctx) return 14;
    LeaveCriticalSection(&ctx->lock);
    /* This worker was already running when the parent loaded the DLL. */
    if (GetModuleHandleW(L"version")!=ctx->late ||
        !GetProcAddress(ctx->late,"GetFileVersionInfoW") ||
        LoadLibraryW(L"version.dll")!=ctx->late || !FreeLibrary(ctx->late)) return 37;
    ctx->child_module=LoadLibraryW(L"shlwapi.dll");
    if (!ctx->child_module) return 38;
    return 42;
}
static DWORD WINAPI quit(void *arg)
{
    ExitThread((DWORD)arg);
}
static DWORD WINAPI unload(void *module)
{
    FreeLibraryAndExitThread(module,44);
}
BOOL WINAPI WTSEnumerateProcessesExA(HANDLE,DWORD *,DWORD,char **,DWORD *);
static void check_process_list(void)
{
    struct { WTS_PROCESS_INFOW *rows; DWORD sentinel; } info={NULL,42};
    DWORD count=0;
    struct { WCHAR *data; DWORD sentinel; } session={NULL,73};
    if (WTSQuerySessionInformationW(NULL,WTS_CURRENT_SESSION,WTSConnectState,NULL,&count) ||
        GetLastError()!=ERROR_INVALID_USER_BUFFER ||
        !WTSQuerySessionInformationW(NULL,WTS_CURRENT_SESSION,WTSConnectState,&session.data,&count) ||
        session.sentinel!=73 || count!=sizeof(WTS_CONNECTSTATE_CLASS) ||
        *(WTS_CONNECTSTATE_CLASS *)session.data!=WTSActive) ExitProcess(37);
    WTSFreeMemory(session.data);
    char *client;
    if (!WTSQuerySessionInformationA(NULL,WTS_CURRENT_SESSION,WTSClientProtocolType,&client,&count) ||
        count!=sizeof(USHORT) || *(USHORT *)client!=0) ExitProcess(38);
    WTSFreeMemory(client);
    if (!WTSQuerySessionInformationW(NULL,WTS_CURRENT_SESSION,WTSSessionInfo,&session.data,&count) ||
        count!=sizeof(WTSINFOW) || ((WTSINFOW *)session.data)->State!=WTSActive ||
        ((WTSINFOW *)session.data)->WinStationName[0]!=L'C') ExitProcess(39);
    WTSFreeMemory(session.data);
    if (WTSEnumerateProcessesW(NULL,1,1,&info.rows,&count) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !WTSEnumerateProcessesW(NULL,0,1,&info.rows,&count) || !count || info.sentinel!=42) ExitProcess(34);
    BOOL found=FALSE;
    for (DWORD i=0;i<count;i++) {
        WTS_PROCESS_INFOW *row=&info.rows[i];
        if (!row->pProcessName || !IsValidSid(row->pUserSid)) ExitProcess(35);
        if (row->ProcessId==GetCurrentProcessId() && *row->pProcessName) found=TRUE;
    }
    WTSFreeMemory(info.rows);
    DWORD level=0;
    WTS_PROCESS_INFOA *rows;
    if (!found || !WTSEnumerateProcessesExA(NULL,&level,WTS_CURRENT_SESSION,(char **)&rows,&count) ||
        !count || !rows[0].pProcessName || !IsValidSid(rows[0].pUserSid) ||
        !WTSFreeMemoryExA(WTSTypeProcessInfoLevel0,rows,count)) ExitProcess(36);
}

static void check_topology(void)
{
    HMODULE native=LoadLibraryW(L"ntdll.dll");
    LONG (WINAPI *query)(ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(native,"NtQuerySystemInformation");
    DWORD64 (WINAPI *features)(DWORD64)=(void *)GetProcAddress(native,"RtlGetEnabledExtendedFeatures");
    ULONG (WINAPI *service_session)(void)=(void *)GetProcAddress(native,"RtlGetCurrentServiceSessionId");
    if (!service_session || service_session()) ExitProcess(59);
    if (SetThreadExecutionState(ES_CONTINUOUS|ES_DISPLAY_REQUIRED)!=ES_CONTINUOUS ||
        SetThreadExecutionState(ES_CONTINUOUS)!=(ES_CONTINUOUS|ES_DISPLAY_REQUIRED)) ExitProcess(682);
    ULONG64 thread_cycles=0,process_cycles=0;
    if (!QueryThreadCycleTime(GetCurrentThread(),&thread_cycles) || !thread_cycles ||
        !QueryProcessCycleTime(GetCurrentProcess(),&process_cycles) ||
        process_cycles<thread_cycles) ExitProcess(681);
    check_process_names();
    check_volume_search();
    check_process_dep();
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    DWORD bytes=0, required=0;
    if (!query || !features || GetEnabledXStateFeatures()!=features(~0ULL) || features(0)) ExitProcess(60);
    if (GetLogicalProcessorInformation(NULL,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        GetLogicalProcessorInformation(NULL,&bytes) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        !bytes || bytes%24 || query(73,NULL,0,&required)!=(LONG)0xc0000004 || required!=bytes)
        ExitProcess(61);
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION *items=HeapAlloc(GetProcessHeap(),0,bytes+4);
    if (!items) ExitProcess(62);
    *(DWORD *)items=0x1234abcd;
    *(DWORD *)((BYTE *)items+bytes)=0xfeed7654;
    required=bytes-1;
    if (GetLogicalProcessorInformation(items,&required) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        required!=bytes || *(DWORD *)items!=0x1234abcd || !GetLogicalProcessorInformation(items,&required) ||
        required!=bytes || *(DWORD *)((BYTE *)items+bytes)!=0xfeed7654) ExitProcess(63);
    DWORD cores=0, package=0, numa=0;
    for (DWORD i=0;i<bytes/sizeof(*items);i++) {
        DWORD mask=items[i].ProcessorMask;
        if (!mask || (mask&~info.dwActiveProcessorMask)) ExitProcess(64);
        if (items[i].Relationship==RelationProcessorCore) cores|=mask;
        if (items[i].Relationship==RelationNumaNode) numa|=mask;
        if (items[i].Relationship==RelationProcessorPackage) package|=mask;
    }
    if (cores!=info.dwActiveProcessorMask || package!=cores || numa!=cores) ExitProcess(65);
    HeapFree(GetProcessHeap(),0,items);
}

static void check_native_thread(HANDLE thread,DWORD id,DWORD teb)
{
    HMODULE native=LoadLibraryW(L"ntdll.dll");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(native,"NtQueryInformationThread");
    LONG (WINAPI *zw)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(native,"ZwQueryInformationThread");
    struct { DWORD status,teb,pid,tid,affinity,priority,base,guard; } info;
    ULONG used=0;
    info.guard=0x23456789;
    if (!query || !zw || query(thread,0,&info,sizeof(info),&used) || used!=28 ||
        info.status!=STILL_ACTIVE || info.teb!=teb || info.pid!=GetCurrentProcessId() ||
        info.tid!=id || !info.affinity || info.guard!=0x23456789) ExitProcess(66);
    info.teb=0x23456789;
    if (zw(thread,0,&info,4,&used) || used!=4 || info.teb!=0x23456789 ||
        query(GetCurrentProcess(),0,&info,28,NULL)!=(LONG)0xc0000008) ExitProcess(67);
    GROUP_AFFINITY group;
    if (query(thread,30,NULL,0,&used)!=(LONG)0xc0000004 || used!=sizeof(group) ||
        query(thread,30,&group,sizeof(group),&used) || used!=12 || group.Group ||
        group.Mask!=info.affinity || group.Reserved[0] || group.Reserved[1] || group.Reserved[2])
        ExitProcess(68);
}

static void check_snapshot(DWORD kind, DWORD other)
{
    HMODULE native=LoadLibraryW(L"ntdll.dll");
    LONG (WINAPI *query)(ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(native,"NtQuerySystemInformation");
    ULONG bytes=0;
    if (!query || query(kind,NULL,0,&bytes)!=(LONG)0xc0000004 || bytes<184+128) ExitProcess(51);
    BYTE *buffer=HeapAlloc(GetProcessHeap(),0,bytes+4);
    if (!buffer) ExitProcess(52);
    *(DWORD *)(buffer+bytes)=0xdead1234;
    ULONG used=0;
    if (query(kind,buffer,bytes,&used) || used!=bytes ||
        *(DWORD *)(buffer+bytes)!=0xdead1234) ExitProcess(53);
    BOOL current=FALSE,child=FALSE;
    for (BYTE *p=buffer;p+184<=buffer+used;) {
        DWORD next=*(DWORD *)p,count=*(DWORD *)(p+4);
        if (*(DWORD *)(p+68)==GetCurrentProcessId()) {
            BYTE *name=*(BYTE **)(p+60);
            DWORD stride=kind==5 ? 64 : 96;
            if (name!=p+184+stride*count || !*(USHORT *)(p+56) ||
                name+*(USHORT *)(p+58)>buffer+used || !*(WCHAR *)name) ExitProcess(54);
            for (DWORD i=0;i<count;i++) {
                BYTE *thread=p+184+i*stride;
                DWORD id=*(DWORD *)(thread+36);
                if (*(DWORD *)(thread+32)!=GetCurrentProcessId()) ExitProcess(55);
                current|=id==GetCurrentThreadId();
                child|=id==other;
            }
        }
        if (!next) break;
        if (next<184 || next%8 || next>buffer+used-p) ExitProcess(56);
        p+=next;
    }
    if (!current || !child) ExitProcess(57);
    HeapFree(GetProcessHeap(),0,buffer);
    FreeLibrary(native);
}

static volatile LONG fired;
static void CALLBACK on_timer(PTP_CALLBACK_INSTANCE instance,void *ready,PTP_TIMER timer)
{
    if (instance && timer) InterlockedIncrement(&fired);
    SetEvent(ready);
}

static void check_objects(void)
{
    struct { SECURITY_ATTRIBUTES sa; DWORD guard; } attrs={{sizeof(SECURITY_ATTRIBUTES),NULL,FALSE},42};
    HANDLE m=CreateMutexExW(&attrs.sa,NULL,CREATE_MUTEX_INITIAL_OWNER,MUTEX_ALL_ACCESS);
    HANDLE gate=CreateEventExA(NULL,NULL,CREATE_EVENT_INITIAL_SET,EVENT_ALL_ACCESS);
    HANDLE sem=CreateSemaphoreExW(&attrs.sa,1,2,NULL,0,SEMAPHORE_ALL_ACCESS);
    if (!m) ExitProcess(187);
    if (!gate) ExitProcess(188);
    if (!sem) ExitProcess(189);
    if (attrs.guard!=42 || !ReleaseMutex(m)) ExitProcess(190);
    if (WaitForSingleObject(gate,0)!=WAIT_OBJECT_0 || WaitForSingleObject(gate,0)!=WAIT_TIMEOUT)
        ExitProcess(191);
    if (WaitForSingleObject(sem,0)!=WAIT_OBJECT_0 || WaitForSingleObject(sem,0)!=WAIT_TIMEOUT ||
        !ReleaseSemaphore(sem,1,NULL)) ExitProcess(192);
    if (!CloseHandle(sem) || !CloseHandle(m) || !CloseHandle(gate)) ExitProcess(193);
}

static void check_pool(void)
{
    HANDLE ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    PTP_TIMER timer=CreateThreadpoolTimer(on_timer,ready,NULL);
    if (!ready || !timer) ExitProcess(51);
    LARGE_INTEGER time={.QuadPart=-100000};
    SetThreadpoolTimer(timer,(FILETIME *)&time,0,0);
    if (WaitForSingleObject(ready,5000)!=WAIT_OBJECT_0) ExitProcess(52);
    WaitForThreadpoolTimerCallbacks(timer,FALSE);
    if (fired!=1) ExitProcess(53);
    time.QuadPart=-10000000;
    SetThreadpoolTimer(timer,(FILETIME *)&time,0,0);
    if (!SetThreadpoolTimerEx(timer,NULL,0,0)) ExitProcess(54);
    WaitForThreadpoolTimerCallbacks(timer,TRUE);
    CloseThreadpoolTimer(timer);
    if (WaitForSingleObject(ready,30)!=WAIT_TIMEOUT || fired!=1) ExitProcess(55);
    CloseHandle(ready);
    CONDITION_VARIABLE cv;
    SRWLOCK lock=SRWLOCK_INIT;
    InitializeConditionVariable(&cv);
    AcquireSRWLockExclusive(&lock);
    if (SleepConditionVariableSRW(&cv,&lock,1,0) || GetLastError()!=ERROR_TIMEOUT ||
        TryAcquireSRWLockExclusive(&lock)) ExitProcess(56);
    ReleaseSRWLockExclusive(&lock);
}

void start(void)
{
    struct { LUID first,second; DWORD guard; } values;
    values.guard=0x17592;
    if (!AllocateLocallyUniqueId(&values.first) || !AllocateLocallyUniqueId(&values.second) ||
        (values.first.LowPart==values.second.LowPart && values.first.HighPart==values.second.HighPart) ||
        values.guard!=0x17592) ExitProcess(58);
    check_process_list();
    check_topology();
    struct context ctx;
    if (!static_data() || static_data()[1]!=GetCurrentThreadId() || tls_attach!=1) ExitProcess(25);
    static_data()[2]=41;
    ctx.parent=GetCurrentThreadId();
    fls=FlsAlloc(destroy_slot);
    if (fls==FLS_OUT_OF_INDEXES || FlsGetValue(fls) || GetLastError()!=ERROR_SUCCESS ||
        !FlsSetValue(fls,(void *)ctx.parent)) ExitProcess(31);
    ctx.teb=__readfsdword(0x18);
    check_native_thread(GetCurrentThread(),ctx.parent,ctx.teb);
    ctx.index=TlsAlloc();
    ctx.event=CreateEventW(NULL,FALSE,FALSE,NULL);
    ctx.stage=0;
    if (!ctx.event || ctx.index==TLS_OUT_OF_INDEXES || !TlsSetValue(ctx.index,(void *)1))
        ExitProcess(1);
    HMODULE base=LoadLibraryW(L"kernelbase.dll");
    void *(WINAPI *tls2)(DWORD)=(void *)GetProcAddress(base,"TlsGetValue2");
    void *(WINAPI *fls2)(DWORD)=(void *)GetProcAddress(base,"FlsGetValue2");
    SetLastError(0x1234);
    if (!tls2 || !fls2 || tls2(ctx.index)!=(void *)1 || fls2(fls)!=(void *)ctx.parent ||
        GetLastError()!=0x1234) ExitProcess(61);
    FreeLibrary(base);
    InitializeCriticalSection(&ctx.lock);
    EnterCriticalSection(&ctx.lock);
    Sleep(20);
    ctx.started=timeGetTime();
    HANDLE t=CreateThread(NULL,65536,worker,&ctx,CREATE_SUSPENDED,&ctx.child);
    if (!t || !ctx.child || ctx.child==ctx.parent) ExitProcess(2);
    check_snapshot(5,ctx.child);
    check_snapshot(57,ctx.child);
    DWORD code;
    if (GetThreadId(t)!=ctx.child || !GetExitCodeThread(t,&code) || code!=STILL_ACTIVE ||
        WaitForSingleObject(t,0)!=WAIT_TIMEOUT || ctx.stage || ResumeThread(t)!=1) ExitProcess(3);
    if (WaitForSingleObject(ctx.event,5000)!=WAIT_OBJECT_0) {
        ExitProcess(GetExitCodeThread(t,&code) && code!=STILL_ACTIVE ? code : 4);
    }
    ctx.late=LoadLibraryW(L"version.dll");
    check_native_thread(t,ctx.child,ctx.child_teb);
    /* A waiting PE32 worker has a Wine transition frame on the native side.
     * GetThreadContext must describe its PE32 stack, not the service stack. */
    if (SuspendThread(t)!=0) ExitProcess(81);
    CONTEXT context;
    context.ContextFlags=CONTEXT_CONTROL;
    context.Eax=0x12345678;
    if (!GetThreadContext(t,&context) || !context.Eip || !context.Esp ||
        context.Eax!=0x12345678 || context.SegCs!=0x23 || context.SegSs!=0x2b) ExitProcess(82);
    const NT_TIB *tib=(const NT_TIB *)ctx.child_teb;
    if (context.Esp<(DWORD)tib->StackLimit || context.Esp>=(DWORD)tib->StackBase) ExitProcess(83);
    DWORD ip=context.Eip,sp=context.Esp;
    context.ContextFlags=CONTEXT_ALL|0x40000000; /* CONTEXT_EXCEPTION_REQUEST */
    if (!GetThreadContext(t,&context) || context.Eip!=ip || context.Esp!=sp ||
        context.SegFs!=0x63 || (context.ContextFlags&0xc0000000)!=0xc0000000) ExitProcess(84);
    if (!GetThreadContext(t,&context) || context.Eip!=ip) ExitProcess(85);
    context.ContextFlags &= ~0x40000000u;
    if (!GetThreadContext(t,&context) || context.ContextFlags!=CONTEXT_ALL) ExitProcess(86);
    /* Managed runtimes reuse a snapshot including exception-report flags.
     * A partial update must not replace the stack or instruction pointer. */
    context.ContextFlags=CONTEXT_FULL|0x40000000;
    if (!GetThreadContext(t,&context)) ExitProcess(87);
    CONTEXT change;
    change.ContextFlags=CONTEXT_INTEGER;
    if (!GetThreadContext(t,&change)) ExitProcess(87);
    change.Ebx^=1;
    change.Eip=change.Esp=0;
    HANDLE reader=OpenThread(THREAD_GET_CONTEXT,FALSE,ctx.child);
    if (!reader || SetThreadContext(reader,&change) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !CloseHandle(reader)) ExitProcess(88);
    if (!SetThreadContext(t,&change)) ExitProcess(89);
    change.ContextFlags=CONTEXT_FULL;
    if (!GetThreadContext(t,&change) || change.Ebx!=(context.Ebx^1) ||
        change.Eip!=ip || change.Esp!=sp || change.Ebp!=context.Ebp) ExitProcess(90);
    if (!SetThreadContext(t,&context) || !GetThreadContext(t,&change) ||
        change.Ebx!=context.Ebx || ResumeThread(t)!=1) ExitProcess(91);
    if (!ctx.late || InterlockedIncrement(&ctx.stage)!=2) ExitProcess(5);
    LeaveCriticalSection(&ctx.lock);
    if (WaitForSingleObject(t,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(t,&code) || code!=42)
        ExitProcess(6);
    if (GetModuleHandleW(L"shlwapi.dll")!=ctx.child_module ||
        !GetProcAddress(ctx.child_module,"PathCombineW") || !FreeLibrary(ctx.child_module) ||
        !FreeLibrary(ctx.late) || GetModuleHandleW(L"version.dll")) ExitProcess(39);
    if (TlsGetValue(ctx.index)!=(void *)1 || !TlsFree(ctx.index)) ExitProcess(7);
    MEMORY_BASIC_INFORMATION image;
    if (shared_value!=42 || !VirtualQuery((void *)&shared_value,&image,sizeof(image)) ||
        image.Type!=MEM_IMAGE || image.Protect!=PAGE_READWRITE) ExitProcess(35);
    if (destructors!=1 || (DWORD)FlsGetValue(fls)!=ctx.parent ||
        !FlsFree(fls) || destructors!=2 || FlsFree(fls) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(33);
    DeleteCriticalSection(&ctx.lock);
    CloseHandle(t);
    CloseHandle(ctx.event);
    t=CreateThread(NULL,0,quit,(void *)43,0,NULL);
    if (!t || WaitForSingleObject(t,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(t,&code) ||
        code!=43 || !CloseHandle(t)) ExitProcess(8);
    /* One explicit reference belongs to the new worker, then repeat
     * with the last reference. Both releases are visible to the parent. */
    for (int i=0;i<2;i++) {
        HMODULE lib=LoadLibraryW(L"version.dll");
        if (!lib || (i==0 && LoadLibraryW(L"version.dll")!=lib)) ExitProcess(18);
        t=CreateThread(NULL,0,unload,lib,0,NULL);
        if (!t || WaitForSingleObject(t,5000)!=WAIT_OBJECT_0 ||
            !GetExitCodeThread(t,&code) || code!=44 || !CloseHandle(t)) ExitProcess(19);
        if (!i && (GetModuleHandleW(L"version")!=lib || !FreeLibrary(lib))) ExitProcess(20);
        if (GetModuleHandleW(L"version.dll") || GetProcAddress(lib,"GetFileVersionInfoA"))
            ExitProcess(21);
    }
    if (static_data()[2]!=41 || tls_attach!=5 || tls_detach!=4) ExitProcess(26);
    check_objects();
    check_pool();
    check_waitable_timers(GetModuleHandleW(L"kernel32.dll"));
    check_extreme_waitable_timer_deadlines();
    check_feature_configuration();
    ExitProcess(42);
}
