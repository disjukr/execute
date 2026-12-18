static HWND queue_probe_window;
static HWND queue_secondary;
static DWORD queue_main_tid;
static int queue_callback_count;
static int queue_notify_count;
static LRESULT CALLBACK queue_probe_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_APP+5) {
        if (hwnd!=queue_secondary || GetCurrentThreadId()==queue_main_tid ||
            w!=0x123456789abcdef0ULL || l!=-0x123456789LL) ExitProcess(181);
        return SendMessageW(queue_probe_window,WM_APP+6,w,l);
    }
    if (msg==WM_APP+6) {
        if (hwnd!=queue_probe_window || GetCurrentThreadId()!=queue_main_tid) ExitProcess(182);
        return (LRESULT)(w+l);
    }
    if (msg==WM_APP+1 && w==37 && l==-42) queue_notify_count++;
    if (msg==WM_APP) return w+(LRESULT)l;
    return DefWindowProcW(hwnd,msg,w,l);
}
static void CALLBACK queue_probe_reply(HWND hwnd,UINT msg,ULONG_PTR data,LRESULT result)
{
    if (hwnd!=queue_probe_window || msg!=WM_APP || data!=0x12345678 || result!=700) ExitProcess(65);
    queue_callback_count++;
}
static DWORD WINAPI queue_probe_worker(void *ready)
{
    MSG message;
    queue_secondary=CreateWindowExW(0,L"Queue and callback",L"",WS_POPUP,5,5,80,60,NULL,NULL,NULL,NULL);
    if (!queue_secondary) ExitProcess(183);
    /* A dirty child beneath a hidden parent keeps QS_PAINT set without
     * yielding a WM_PAINT. GetMessage must still wake for the next send. */
    HWND child=CreateWindowExW(0,L"Queue and callback",L"",WS_CHILD|WS_VISIBLE,
                                0,0,40,20,queue_secondary,NULL,NULL,NULL);
    if (!child || !InvalidateRect(child,NULL,FALSE) ||
        !(HIWORD(GetQueueStatus(QS_PAINT))&QS_PAINT) ||
        PeekMessageW(&message,NULL,WM_PAINT,WM_PAINT,PM_NOREMOVE)) ExitProcess(185);
    if (!IsGUIThread(TRUE) || !SetEvent(ready)) ExitProcess(73);
    if (GetMessageW(&message,NULL,0,0)!=1 ||
        message.hwnd || message.message!=WM_APP+4 ||
        message.wParam!=(WPARAM)0x123456789abcdef0ULL || message.lParam!=(LPARAM)-0x123456789LL)
        ExitProcess(74);
    if (!DestroyWindow(child) || !DestroyWindow(queue_secondary)) ExitProcess(184);
    return 42;
}

static void check_user32_message_queue(void)
{
    if (!IsGUIThread(TRUE) || !IsGUIThread(FALSE)) ExitProcess(60);
    if (ChangeWindowMessageFilter(0x10000,MSGFLT_ADD) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        ChangeWindowMessageFilter(WM_APP,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        ChangeWindowMessageFilter(WM_APP,MSGFLT_ADD) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        ChangeWindowMessageFilter(WM_APP,MSGFLT_REMOVE) || GetLastError()!=ERROR_NOT_SUPPORTED)
        ExitProcess(59);
    if (GetQueueStatus(0x40000000) || GetLastError()!=ERROR_INVALID_FLAGS) ExitProcess(61);
    if (GetQueueStatus(QS_POSTMESSAGE)) ExitProcess(62);
    if (!PostMessageW(NULL,WM_APP,0,0) || GetInputState()) ExitProcess(63);
    DWORD status=GetQueueStatus(QS_POSTMESSAGE);
    if (LOWORD(status)!=QS_POSTMESSAGE || HIWORD(status)!=QS_POSTMESSAGE ||
        GetQueueStatus(QS_POSTMESSAGE)!=MAKELONG(0,QS_POSTMESSAGE)) ExitProcess(64);
    if (MsgWaitForMultipleObjectsEx(0,NULL,0,QS_POSTMESSAGE,0)!=WAIT_TIMEOUT ||
        MsgWaitForMultipleObjectsEx(0,NULL,0,QS_POSTMESSAGE,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0) ExitProcess(70);
    HANDLE event=CreateEventW(NULL,FALSE,TRUE,NULL);
    if (!event || MsgWaitForMultipleObjectsEx(1,&event,0,QS_POSTMESSAGE,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0 ||
        MsgWaitForMultipleObjectsEx(1,&event,0,QS_POSTMESSAGE,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0+1 ||
        MsgWaitForMultipleObjectsEx(1,&event,5,QS_POSTMESSAGE,MWMO_WAITALL|MWMO_INPUTAVAILABLE)!=WAIT_TIMEOUT) ExitProcess(71);
    if (!SetEvent(event) || MsgWaitForMultipleObjectsEx(1,&event,0,QS_POSTMESSAGE,MWMO_WAITALL|MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0 ||
        !CloseHandle(event)) ExitProcess(72);
    MSG message;
    if (!PeekMessageW(&message,NULL,WM_APP,WM_APP,PM_REMOVE) || GetQueueStatus(QS_POSTMESSAGE)) ExitProcess(66);
    SetLastError(123);
    if (GetAsyncKeyState(-1) || GetAsyncKeyState(256) || GetLastError()!=123 ||
        !PostThreadMessageW(GetCurrentThreadId(),WM_APP+4,37,-42) ||
        !PeekMessageW(&message,(HWND)(LONG_PTR)-1,WM_APP+4,WM_APP+4,PM_REMOVE) ||
        message.hwnd || message.wParam!=37 || message.lParam!=-42 ||
        PostThreadMessageW(GetCurrentThreadId(),WM_SETTEXT,0,(LPARAM)L"pointer") ||
        GetLastError()!=ERROR_MESSAGE_SYNC_ONLY ||
        PostThreadMessageW(~0u,WM_APP+4,0,0) || GetLastError()!=ERROR_INVALID_THREAD_ID)
        ExitProcess(75);
    WNDCLASSW cls={.lpfnWndProc=queue_probe_proc,.lpszClassName=L"Queue and callback"};
    if (!RegisterClassW(&cls)) ExitProcess(67);
    queue_main_tid=GetCurrentThreadId();
    queue_probe_window=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,5,5,80,60,NULL,NULL,NULL,NULL);
    HANDLE ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    DWORD tid,worker_result;
    HANDLE worker=ready ? CreateThread(NULL,0,queue_probe_worker,ready,0,&tid) : NULL;
    if (!worker || WaitForSingleObject(ready,3000)!=WAIT_OBJECT_0 ||
        SendMessageW(queue_secondary,WM_APP+5,0x123456789abcdef0ULL,-0x123456789LL)!=
            (LRESULT)(0x123456789abcdef0ULL-0x123456789LL) ||
        SendMessageW(queue_secondary,WM_APP,600,100)!=700 ||
        !PostThreadMessageW(tid,WM_APP+4,(WPARAM)0x123456789abcdef0ULL,(LPARAM)-0x123456789LL) ||
        WaitForSingleObject(worker,3000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&worker_result) || worker_result!=42 ||
        !CloseHandle(worker) || !CloseHandle(ready))
        ExitProcess(76);
    HMODULE user32=GetModuleHandleW(L"user32.dll");
    UINT_PTR (WINAPI *delegate)(HWND,void *,void *,void *,void *,void *)=
        (void *)GetProcAddress(user32,(LPCSTR)2503);
    BOOL (WINAPI *handle_delegated)(void *)=(void *)GetProcAddress(user32,(LPCSTR)2505);
    BOOL (WINAPI *touchpad_capable)(BOOL)=(void *)GetProcAddress(user32,(LPCSTR)2546);
    INT (WINAPI *schedule_dispatch)(HWND)=(void *)GetProcAddress(user32,(LPCSTR)2582);
    if (!schedule_dispatch || schedule_dispatch(NULL) || schedule_dispatch(queue_probe_window)!=2)
        ExitProcess(78);
    if (!queue_probe_window || !delegate || !handle_delegated || !touchpad_capable ||
        delegate(NULL,NULL,NULL,NULL,NULL,NULL) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        delegate(queue_probe_window,NULL,NULL,NULL,NULL,NULL) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        handle_delegated(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        touchpad_capable(FALSE) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        touchpad_capable(TRUE) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED)
        ExitProcess(77);
#ifdef _WIN64
    /* AMD64 callers pass the final two arguments as DWORDs in stack slots. */
    HWND delegate_tid=(HWND)(UINT_PTR)GetCurrentThreadId();
    if (!delegate(delegate_tid,(void *)DefWindowProcW,queue_probe_window,NULL,
                  (void *)(UINT_PTR)(0x100000000ull|QS_POINTER),(void *)0x100000000ull) ||
        delegate(delegate_tid,(void *)DefWindowProcW,queue_probe_window,NULL,(void *)QS_KEY,NULL))
        ExitProcess(177);
#endif
    if (!SendMessageCallbackW(queue_probe_window,WM_APP,601,99,queue_probe_reply,0x12345678) ||
        queue_callback_count!=1 || SendMessageCallbackW(queue_probe_window,WM_SETTEXT,0,(LPARAM)L"ignored",queue_probe_reply,0) ||
        GetLastError()!=ERROR_MESSAGE_SYNC_ONLY) ExitProcess(68);
    if (!SendMessageCallbackW(queue_probe_window,WM_APP+1,37,-42,NULL,1) || queue_notify_count ||
        !(HIWORD(GetQueueStatus(QS_SENDMESSAGE))&QS_SENDMESSAGE) ||
        PeekMessageW(&message,NULL,WM_APP,WM_APP,PM_NOREMOVE) || queue_notify_count!=1 ||
        HIWORD(GetQueueStatus(QS_SENDMESSAGE)) || !DestroyWindow(queue_probe_window)) ExitProcess(69);
    if (schedule_dispatch(queue_probe_window)) ExitProcess(79);
}
