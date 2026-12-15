/* SPDX-License-Identifier: GPL-2.0-or-later */

typedef BOOL (WINAPI *sleep_condition_cs_fn)(CONDITION_VARIABLE *,CRITICAL_SECTION *,DWORD);

struct sync_probe_state
{
    CONDITION_VARIABLE condition;
    CRITICAL_SECTION lock;
    BOOL ready;
};

static DWORD WINAPI sync_probe_thread(void *argument)
{
    struct sync_probe_state *state=argument;
    EnterCriticalSection(&state->lock);
    state->ready=TRUE;
    WakeConditionVariable(&state->condition);
    LeaveCriticalSection(&state->lock);
    return 0;
}

static void check_object_attributes(void)
{
    struct object_name { USHORT length,capacity; WCHAR *buffer; };
    struct object_attributes {
        ULONG length;
        HANDLE root;
        struct object_name *name;
        ULONG flags;
        void *security,*qos;
    };
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"), ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *format)(struct object_attributes *,const SECURITY_ATTRIBUTES *,struct object_name *,
                          struct object_attributes **)=
        (void *)required(base,"BaseFormatObjectAttributes");
    LONG (WINAPI *create)(HANDLE *,ULONG,struct object_attributes *,ULONG,BOOLEAN)=
        (void *)required(ntdll,"NtCreateEvent");
    BOOL (WINAPI *quirk)(DWORD)=(void *)required(base,"QuirkIsEnabled");
    struct object_attributes attributes={0};
    struct object_attributes *result=&attributes;
    if (format(NULL,NULL,NULL,&result) || result || quirk(0x100005)) ExitProcess(550);

    SECURITY_ATTRIBUTES security={sizeof(security),NULL,TRUE};
    if (format(&attributes,&security,NULL,&result) || result!=&attributes ||
        attributes.length!=sizeof(attributes) || attributes.root || attributes.name ||
        attributes.flags!=2 || attributes.security || attributes.qos) ExitProcess(551);

    WCHAR text[]=L"Execute.NativeSyncProbe";
    struct object_name name={sizeof(text)-sizeof(WCHAR),sizeof(text),text};
    if (format(&attributes,NULL,&name,&result) || result!=&attributes || !attributes.root ||
        attributes.name!=&name || attributes.flags!=0x80) ExitProcess(552);
    HANDLE native=NULL;
    if (create(&native,EVENT_ALL_ACCESS,result,0,TRUE) || !native) ExitProcess(553);
    HANDLE win32=CreateEventW(NULL,TRUE,FALSE,text);
    if (!win32 || GetLastError()!=ERROR_ALREADY_EXISTS ||
        WaitForSingleObject(win32,0)!=WAIT_OBJECT_0 || !ResetEvent(native) ||
        WaitForSingleObject(win32,0)!=WAIT_TIMEOUT) ExitProcess(554);
    CloseHandle(win32);
    CloseHandle(native);
}

static void check_win32_sync(void)
{
    HMODULE module=GetModuleHandleW(L"kernel32.dll");
    SRWLOCK lock=SRWLOCK_INIT;
    BOOLEAN (WINAPI *try_shared)(SRWLOCK *)=(void *)required(module,"TryAcquireSRWLockShared");
    BOOLEAN (WINAPI *try_exclusive)(SRWLOCK *)=(void *)required(module,"TryAcquireSRWLockExclusive");
    if ((FARPROC)try_shared!=required(GetModuleHandleW(L"ntdll.dll"),"RtlTryAcquireSRWLockShared") ||
        (FARPROC)try_shared!=required(GetModuleHandleW(L"kernelbase.dll"),"TryAcquireSRWLockShared") ||
        !try_shared(&lock) || !try_shared(&lock) || try_exclusive(&lock)) ExitProcess(2315);
    ReleaseSRWLockShared(&lock);
    if (try_exclusive(&lock)) ExitProcess(2316);
    ReleaseSRWLockShared(&lock);
    if (!try_exclusive(&lock) || try_shared(&lock)) ExitProcess(2317);
    ReleaseSRWLockExclusive(&lock);

    HANDLE (WINAPI *create_event)(SECURITY_ATTRIBUTES *,BOOL,BOOL,LPCSTR)=
        (void *)required(module,"CreateEventA");
    DWORD (WINAPI *sleep_ex)(DWORD,BOOL)=(void *)required(module,"SleepEx");
    DWORD (WINAPI *set_spin)(CRITICAL_SECTION *,DWORD)=(void *)required(module,"SetCriticalSectionSpinCount");
    sleep_condition_cs_fn sleep_condition=(void *)required(module,"SleepConditionVariableCS");
    struct sync_probe_state state={0};
    InitializeCriticalSection(&state.lock);
    ULONG_PTR previous=state.lock.SpinCount;
    if (set_spin(&state.lock,17)!=previous) ExitProcess(540);
    ULONG_PTR selected=state.lock.SpinCount;
    if ((selected!=0 && selected!=17) || set_spin(&state.lock,0)!=selected ||
        state.lock.SpinCount) ExitProcess(540);
    EnterCriticalSection(&state.lock);
    if (sleep_condition(&state.condition,&state.lock,20) || GetLastError()!=ERROR_TIMEOUT ||
        state.lock.RecursionCount!=1) ExitProcess(541);
    HANDLE worker=CreateThread(NULL,0,sync_probe_thread,&state,0,NULL);
    if (!worker) ExitProcess(542);
    while (!state.ready)
        if (!sleep_condition(&state.condition,&state.lock,5000)) ExitProcess(543);
    LeaveCriticalSection(&state.lock);
    if (WaitForSingleObject(worker,5000)!=WAIT_OBJECT_0 || !CloseHandle(worker)) ExitProcess(544);
    DeleteCriticalSection(&state.lock);

    for (BOOL alertable=FALSE; alertable<=TRUE; ++alertable) {
        SetLastError(12345);
        ULONGLONG start=GetTickCount64();
        if (sleep_ex(20,alertable) || GetLastError()!=12345 ||
            GetTickCount64()-start<15) ExitProcess(545+alertable);
    }

    HANDLE event=create_event(NULL,TRUE,TRUE,"Execute.Win32SyncProbe");
    if (!event || GetLastError()!=ERROR_SUCCESS || WaitForSingleObject(event,0)!=WAIT_OBJECT_0)
        ExitProcess(547);
    HANDLE other=CreateEventW(NULL,FALSE,FALSE,L"Execute.Win32SyncProbe");
    if (!other || GetLastError()!=ERROR_ALREADY_EXISTS ||
        WaitForSingleObject(other,0)!=WAIT_OBJECT_0 || !ResetEvent(other) ||
        WaitForSingleObject(event,0)!=WAIT_TIMEOUT) ExitProcess(548);
    CloseHandle(other);
    CloseHandle(event);
    check_object_attributes();
}
