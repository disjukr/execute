static HWND hook_probe_window;
static HHOOK hook_probe_tail,hook_probe_head,hook_probe_before,hook_probe_after;
static unsigned hook_probe_sequence;
static LRESULT CALLBACK hook_probe_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_APP+1) {
        if (hook_probe_sequence!=4 || w!=17 || l!=29) ExitProcess(180);
        hook_probe_sequence=5;
        return 46;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
static LRESULT CALLBACK hook_probe_on_tail(INT code,WPARAM wp,LPARAM lp)
{
    MSG *msg=(MSG *)lp;
    if (code!=HC_ACTION || !(wp&PM_REMOVE) || hook_probe_sequence!=1 || msg->message!=WM_APP) ExitProcess(181);
    msg->wParam=100;
    hook_probe_sequence=2;
    return 0x456;
}
static LRESULT CALLBACK hook_probe_on_head(INT code,WPARAM wp,LPARAM lp)
{
    if (hook_probe_sequence || !UnhookWindowsHookEx(hook_probe_head)) ExitProcess(182);
    hook_probe_sequence=1;
    if (CallNextHookEx(NULL,code,wp,lp)!=0x456 || hook_probe_sequence!=2) ExitProcess(183);
    hook_probe_sequence=3;
    return 0;
}
static LRESULT CALLBACK hook_probe_on_before(INT code,WPARAM wp,LPARAM lp)
{
    CWPSTRUCT *msg=(CWPSTRUCT *)lp;
    if (code!=HC_ACTION || !wp || hook_probe_sequence!=3 || msg->hwnd!=hook_probe_window || msg->message!=WM_APP+1 ||
        msg->wParam!=17 || msg->lParam!=29) ExitProcess(184);
    msg->wParam=19;
    hook_probe_sequence=4;
    return CallNextHookEx(hook_probe_before,code,wp,lp);
}
static LRESULT CALLBACK hook_probe_on_after(INT code,WPARAM wp,LPARAM lp)
{
    CWPRETSTRUCT *msg=(CWPRETSTRUCT *)lp;
    if (code!=HC_ACTION || !wp || hook_probe_sequence!=5 || msg->hwnd!=hook_probe_window || msg->lResult!=46 || msg->wParam!=17) ExitProcess(185);
    hook_probe_sequence=6;
    return CallNextHookEx(hook_probe_after,code,wp,lp);
}
static void check_user32_message_hooks(void)
{
    WNDCLASSW cls={.lpfnWndProc=hook_probe_proc,.lpszClassName=L"Hooks"};
    if (!RegisterClassW(&cls)) ExitProcess(186);
    hook_probe_window=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,10,15,80,60,NULL,NULL,NULL,NULL);
    if (!hook_probe_window) ExitProcess(187);
    const DWORD tid=GetCurrentThreadId();
    hook_probe_tail=SetWindowsHookExW(WH_GETMESSAGE,hook_probe_on_tail,NULL,tid);
    hook_probe_head=SetWindowsHookExW(WH_GETMESSAGE,hook_probe_on_head,NULL,tid);
    hook_probe_before=SetWindowsHookExW(WH_CALLWNDPROC,hook_probe_on_before,NULL,tid);
    hook_probe_after=SetWindowsHookExW(WH_CALLWNDPROCRET,hook_probe_on_after,NULL,tid);
    if (!hook_probe_tail || !hook_probe_head || !hook_probe_before || !hook_probe_after || !PostMessageW(hook_probe_window,WM_APP,2,0)) ExitProcess(188);
    MSG message;
    if (!PeekMessageW(&message,hook_probe_window,WM_APP,WM_APP,PM_REMOVE) || message.wParam!=100 ||
        hook_probe_sequence!=3 || UnhookWindowsHookEx(hook_probe_head) || GetLastError()!=ERROR_INVALID_HOOK_HANDLE) ExitProcess(189);
    if (SendMessageW(hook_probe_window,WM_APP+1,17,29)!=46 || hook_probe_sequence!=6) ExitProcess(190);
    if (!UnhookWindowsHookEx(hook_probe_tail) || !UnhookWindowsHookEx(hook_probe_before) || !UnhookWindowsHookEx(hook_probe_after) ||
        CallNextHookEx(NULL,HC_ACTION,0,0) || !DestroyWindow(hook_probe_window)) ExitProcess(191);
}
