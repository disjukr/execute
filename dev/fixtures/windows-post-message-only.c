#include <windows.h>

static const UINT dispatch_message=0x60;
static const DWORD sentinel=0x1234;

struct result {
    HWND window;
    BOOL posted;
    DWORD error;
};

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

static DWORD WINAPI post_from_worker(void *context)
{
    struct result *result=context;
    SetLastError(sentinel);
    result->posted=PostMessageW(result->window,dispatch_message,1,0);
    result->error=GetLastError();
    return 0;
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,.lpszClassName=L"Execute post probe"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    struct result result={.window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,
                                                HWND_MESSAGE,NULL,instance,NULL)};
    if (!result.window) ExitProcess(2);
    HANDLE worker=CreateThread(NULL,0,post_from_worker,&result,0,NULL);
    if (!worker || WaitForSingleObject(worker,3000)!=WAIT_OBJECT_0 || !CloseHandle(worker))
        ExitProcess(3);
    if (!result.posted) ExitProcess(0x10000|result.error);
    if (result.error!=sentinel) ExitProcess(0x20000|result.error);
    MSG message;
    if (!PeekMessageW(&message,result.window,dispatch_message,dispatch_message,PM_REMOVE) ||
        message.hwnd!=result.window || message.message!=dispatch_message ||
        message.wParam!=1 || message.lParam || !DestroyWindow(result.window))
        ExitProcess(4);
    ExitProcess(42);
}
