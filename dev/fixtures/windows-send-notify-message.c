#include <windows.h>

static const UINT notice=WM_APP+21;
static const WPARAM worker_wparam=0x1234567887654321ULL;
static const LPARAM worker_lparam=-0x123456789LL;
static BOOL (WINAPI *notify)(HWND,UINT,WPARAM,LPARAM);
static DWORD receiver_tid;
static unsigned received;

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message==notice) {
        if (GetCurrentThreadId()!=receiver_tid ||
            (received==0 && (wparam!=10 || lparam!=20)) ||
            (received==1 && (wparam!=worker_wparam || lparam!=worker_lparam)) ||
            received>1)
            ExitProcess(7);
        ++received;
        return 0; /* The sender reports success even if the procedure returns zero. */
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

static DWORD WINAPI send_from_worker(void *window)
{
    if (notify(window,notice,worker_wparam,worker_lparam)) return 0;
    return 0x10000|GetLastError();
}

void start(void)
{
    notify=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SendNotifyMessageW");
    if (!notify) ExitProcess(1);
    receiver_tid=GetCurrentThreadId();
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,.lpszClassName=L"Execute notify probe"};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,NULL,instance,NULL);
    if (!window || !notify(window,notice,10,20) || received!=1) ExitProcess(3);
    if (notify(window,WM_SETTEXT,0,(LPARAM)L"pointer message") ||
        GetLastError()!=ERROR_MESSAGE_SYNC_ONLY) ExitProcess(4);

    HANDLE worker=CreateThread(NULL,0,send_from_worker,window,0,NULL);
    DWORD worker_result=1;
    if (!worker || WaitForSingleObject(worker,3000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&worker_result) || !CloseHandle(worker))
        ExitProcess(5);
    if (worker_result) ExitProcess(worker_result);
    MSG message;
    if (received!=1 || !(HIWORD(GetQueueStatus(QS_SENDMESSAGE))&QS_SENDMESSAGE) ||
        PeekMessageW(&message,window,notice,notice,PM_REMOVE) || received!=2 ||
        HIWORD(GetQueueStatus(QS_SENDMESSAGE)) || !DestroyWindow(window))
        ExitProcess(6);
    ExitProcess(42);
}
