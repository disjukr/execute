#include <windows.h>

static HWND child;
static unsigned destroyed;

static LRESULT CALLBACK window_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (window==child && message==WM_NCDESTROY) ++destroyed;
    return DefWindowProcW(window,message,wparam,lparam);
}

static BOOL child_state(HWND parent)
{
    const DWORD style=WS_CHILD|WS_GROUP|WS_TABSTOP;
    const DWORD exstyle=WS_EX_LAYERED|WS_EX_NOREDIRECTIONBITMAP;
    RECT client,window;
    POINT origin={4,6};
    return GetParent(child)==parent && GetDlgCtrlID(child)==0 &&
        ((DWORD)GetWindowLongW(child,GWL_STYLE)&(style|WS_VISIBLE))==style &&
        ((DWORD)GetWindowLongW(child,GWL_EXSTYLE)&exstyle)==exstyle &&
        !IsWindowVisible(child) && GetClientRect(child,&client) &&
        !client.left && !client.top && client.right==16 && client.bottom==18 &&
        ClientToScreen(parent,&origin) && GetWindowRect(child,&window) &&
        window.left==origin.x && window.top==origin.y &&
        window.right==origin.x+16 && window.bottom==origin.y+18;
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,
                         .lpszClassName=L"Execute layered child probe"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,7,9,40,40,
                                NULL,NULL,instance,NULL);
    if (!parent) ExitProcess(2);
    child=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOREDIRECTIONBITMAP,cls.lpszClassName,L"",
                          WS_CHILD|WS_GROUP|WS_TABSTOP,4,6,16,18,parent,NULL,instance,NULL);
    if (!child) ExitProcess(0x10000|GetLastError());
    if (!child_state(parent)) ExitProcess(3);
    if (SetLayeredWindowAttributes(parent,0,127,LWA_ALPHA) ||
        GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(4);
    if (!SetLayeredWindowAttributes(child,0,0,LWA_ALPHA) ||
        !SetLayeredWindowAttributes(child,0,127,LWA_ALPHA) ||
        !SetLayeredWindowAttributes(child,0,255,LWA_ALPHA) || !child_state(parent))
        ExitProcess(5);
    if (!DestroyWindow(child) || IsWindow(child) || destroyed!=1 ||
        SetLayeredWindowAttributes(child,0,127,LWA_ALPHA) ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        !DestroyWindow(parent) || IsWindow(parent))
        ExitProcess(6);
    ExitProcess(42);
}
