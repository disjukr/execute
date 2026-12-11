static HWND queue_probe_window;
static int queue_callback_count;
static int queue_notify_count;
static LRESULT CALLBACK queue_probe_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_APP+1 && w==37 && l==-42) queue_notify_count++;
    if (msg==WM_APP) return w+(LRESULT)l;
    return DefWindowProcW(hwnd,msg,w,l);
}
static void CALLBACK queue_probe_reply(HWND hwnd,UINT msg,ULONG_PTR data,LRESULT result)
{
    if (hwnd!=queue_probe_window || msg!=WM_APP || data!=0x12345678 || result!=700) ExitProcess(65);
    queue_callback_count++;
}
static void check_user32_message_queue(void)
{
    if (!IsGUIThread(TRUE) || !IsGUIThread(FALSE)) ExitProcess(60);
    if (GetQueueStatus(0x40000000) || GetLastError()!=ERROR_INVALID_FLAGS) ExitProcess(61);
    if (GetQueueStatus(QS_POSTMESSAGE)) ExitProcess(62);
    if (!PostMessageW(NULL,WM_APP,0,0)) ExitProcess(63);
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
    WNDCLASSW cls={.lpfnWndProc=queue_probe_proc,.lpszClassName=L"Queue and callback"};
    if (!RegisterClassW(&cls)) ExitProcess(67);
    queue_probe_window=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,5,5,80,60,NULL,NULL,NULL,NULL);
    if (!queue_probe_window || !SendMessageCallbackW(queue_probe_window,WM_APP,601,99,queue_probe_reply,0x12345678) ||
        queue_callback_count!=1 || SendMessageCallbackW(queue_probe_window,WM_SETTEXT,0,(LPARAM)L"ignored",queue_probe_reply,0) ||
        GetLastError()!=ERROR_MESSAGE_SYNC_ONLY) ExitProcess(68);
    if (!SendMessageCallbackW(queue_probe_window,WM_APP+1,37,-42,NULL,1) || queue_notify_count ||
        !(HIWORD(GetQueueStatus(QS_SENDMESSAGE))&QS_SENDMESSAGE) ||
        PeekMessageW(&message,NULL,WM_APP,WM_APP,PM_NOREMOVE) || queue_notify_count!=1 ||
        HIWORD(GetQueueStatus(QS_SENDMESSAGE)) || !DestroyWindow(queue_probe_window)) ExitProcess(69);
}
