#include <windows.h>

static HWND moving, discard;
static DWORD original_style, observed_style;
static unsigned before, after;
static unsigned phase;

static BOOL same_rect(const RECT *left,const RECT *right)
{
    return left->left==right->left && left->top==right->top &&
           left->right==right->right && left->bottom==right->bottom;
}

static void attach_child(HWND parent)
{
    RECT initial,attached;
    if (!GetWindowRect(moving,&initial) || IsWindowVisible(moving)) ExitProcess(3);
    original_style=GetWindowLongW(moving,GWL_STYLE);
    DWORD style=(original_style&~WS_POPUP)|WS_CHILD;
    if ((DWORD)SetWindowLongW(moving,GWL_STYLE,style)!=original_style || before!=1 || after!=1 ||
        observed_style!=(style|WS_CLIPSIBLINGS|WS_TABSTOP) ||
        (DWORD)GetWindowLongW(moving,GWL_STYLE)!=observed_style) ExitProcess(4);
    if (SetParent(moving,moving) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(5);
    if (SetParent(moving,parent)!=GetDesktopWindow() || GetParent(moving)!=parent ||
        GetAncestor(moving,GA_ROOT)!=parent || !GetWindowRect(moving,&attached) ||
        !same_rect(&initial,&attached) || IsWindowVisible(moving)) ExitProcess(6);
    ShowWindow(moving,SW_SHOW);
    if (!IsWindowVisible(moving) || !InvalidateRect(moving,NULL,FALSE)) ExitProcess(7);
    UpdateWindow(moving);
}

static void hide_child(void)
{
    RECT rect;
    if (!SetWindowPos(moving,HWND_BOTTOM,0,0,0,0,SWP_HIDEWINDOW) || IsWindowVisible(moving) ||
        !GetClientRect(moving,&rect) || rect.right || rect.bottom) ExitProcess(16);
}

static void restore_child(void)
{
    if (!SetWindowPos(moving,NULL,27,31,80,40,SWP_NOACTIVATE|SWP_NOZORDER)) ExitProcess(17);
    ShowWindow(moving,SW_SHOW);
    if (!IsWindowVisible(moving) || !InvalidateRect(moving,NULL,FALSE)) ExitProcess(18);
    UpdateWindow(moving);
}

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (discard && hwnd==discard && wparam==(WPARAM)GWL_STYLE) {
        if (message==WM_STYLECHANGING && !DestroyWindow(hwnd)) ExitProcess(13);
        if (message==WM_STYLECHANGED) ExitProcess(14);
    }
    if (hwnd==moving && wparam==(WPARAM)GWL_STYLE) {
        STYLESTRUCT *style=(STYLESTRUCT *)lparam;
        if (message==WM_STYLECHANGING) {
            if (style->styleOld!=original_style || !(style->styleNew&WS_CHILD) || before++) ExitProcess(8);
            style->styleNew|=WS_TABSTOP;
            return 0;
        }
        if (message==WM_STYLECHANGED) {
            if (style->styleOld!=original_style || before!=1 || after++) ExitProcess(9);
            observed_style=style->styleNew;
            return 0;
        }
    }
    if (hwnd==moving && message==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        HBRUSH brush=CreateSolidBrush(RGB(24,117,197));
        if (!dc || !brush || !FillRect(dc,&paint.rcPaint,brush) || !DeleteObject(brush)) ExitProcess(10);
        EndPaint(hwnd,&paint);
        return 0;
    }
    if (hwnd!=moving && message==WM_KEYDOWN && wparam==VK_SPACE) {
        switch (phase++) {
        case 0: attach_child(hwnd); break;
        case 1: hide_child(); break;
        case 2: restore_child(); break;
        default:
            if (!DestroyWindow(hwnd) || IsWindow(moving)) ExitProcess(11);
            ExitProcess(42);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,.lpszClassName=L"Execute Reparent Probe"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"Reparent parent",WS_POPUP|WS_VISIBLE,
                               64,48,240,160,NULL,NULL,instance,NULL);
    moving=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,cls.lpszClassName,L"Reparent child",WS_POPUP,
                          91,79,80,40,NULL,NULL,instance,NULL);
    HWND sibling=CreateWindowExW(0,cls.lpszClassName,L"Reparent sibling",WS_CHILD|WS_VISIBLE,
                               38,45,70,32,parent,NULL,instance,NULL);
    if (!parent || !moving || !sibling) ExitProcess(2);

    const WCHAR *args=GetCommandLineW();
    while (*args) ++args;
    if (args[-1]==L'1') {
        MSG message;
        while (GetMessageW(&message,NULL,0,0)>0) DispatchMessageW(&message);
        ExitProcess(12);
    }
    discard=CreateWindowExW(0,cls.lpszClassName,L"Discard on style change",WS_POPUP,
                            0,0,20,20,NULL,NULL,instance,NULL);
    if (!discard || SetWindowLongW(discard,GWL_STYLE,WS_POPUP|WS_CLIPSIBLINGS) ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || IsWindow(discard)) ExitProcess(15);
    attach_child(parent);
    hide_child();
    restore_child();
    if (!DestroyWindow(parent) || IsWindow(moving)) ExitProcess(11);
    ExitProcess(42);
}
