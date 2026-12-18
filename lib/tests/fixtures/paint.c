#include <windows.h>

struct paint_view {
    HWND hwnd;
    BOOL pressed;
    POINT mark;
    BOOL focused,key_down;
    unsigned click_step;
#ifndef _WIN64
    WPARAM placement_key;
#endif
};
static struct paint_view views[]={{NULL,FALSE,{120,80}},{NULL,FALSE,{90,60}}};
static HBRUSH background, accent, focus_color;
#ifndef _WIN64
static HBRUSH placement_key_color;
#endif
static unsigned open_windows;

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM w,LPARAM l)
{
    if (message==WM_NCCREATE) {
        struct paint_view *view=((CREATESTRUCTW *)l)->lpCreateParams;
        view->hwnd=hwnd;
        ++open_windows;
        return TRUE;
    }
    struct paint_view *view=NULL;
    for (unsigned i=0;i<2;++i) if (views[i].hwnd==hwnd) view=&views[i];
    if (!view) return DefWindowProcW(hwnd,message,w,l);
    switch (message) {
    case WM_MOUSEACTIVATE:
        view->click_step=HIWORD(l)==WM_LBUTTONDOWN ? 1 : 0;
        return MA_ACTIVATE;
    case WM_NCACTIVATE:
        if (w && view->click_step==1) view->click_step=2;
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(w)==WA_CLICKACTIVE && view->click_step==2) view->click_step=3;
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        view->focused=message==WM_SETFOCUS;
        if (!view->focused) view->click_step=0;
        else if (view->click_step==3) view->click_step=4;
        view->key_down=FALSE;
#ifndef _WIN64
        view->placement_key=0;
#endif
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_KEYDOWN:
    case WM_KEYUP:
        if (GetFocus()!=hwnd) ExitProcess(3);
#ifndef _WIN64
        if (w==VK_F2 || w==VK_F3) {
            if (view!=&views[w==VK_F3]) ExitProcess(3);
            if (message==WM_KEYDOWN) {
                view->placement_key=w;
                view->key_down=TRUE;
                InvalidateRect(hwnd,NULL,FALSE);
            } else {
                if (view->placement_key!=w) ExitProcess(3);
                view->placement_key=0;
                view->key_down=FALSE;
                InvalidateRect(hwnd,NULL,FALSE);
                /* Visibility can transfer focus. Complete both physical key
                 * transitions while the originating guest still owns focus. */
                ShowWindow(views[1].hwnd,w==VK_F2 ? SW_SHOW : SW_HIDE);
            }
            return 0;
        }
#endif
        view->key_down=message==WM_KEYDOWN;
        if (view->key_down && w==VK_RIGHT) view->mark.x+=8;
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        if (view->click_step==4) view->click_step=5;
        view->mark=(POINT){(short)LOWORD(l),(short)HIWORD(l)};
        view->pressed=!view->pressed;
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if (!dc) ExitProcess(2);
        RECT tile={view->mark.x-18,view->mark.y-18,view->mark.x+18,view->mark.y+18};
        FillRect(dc,&ps.rcPaint,view->pressed ? accent : background);
        FillRect(dc,&tile,view->pressed ? background : accent);
        if (view->focused) {
            RECT strip={0,0,ps.rcPaint.right,4};
            HBRUSH strip_color=view->key_down ? background : focus_color;
#ifndef _WIN64
            if (view->placement_key) strip_color=placement_key_color;
#endif
            FillRect(dc,&strip,strip_color);
            if (view->click_step==5) {
                RECT activated={0,4,4,8};
                FillRect(dc,&activated,focus_color);
            }
        }
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_DESTROY:
        view->hwnd=NULL;
        if (!--open_windows) PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd,message,w,l);
    }
}
void start(void)
{
    background=CreateSolidBrush(RGB(28,49,76));
    accent=CreateSolidBrush(RGB(244,163,74));
    focus_color=CreateSolidBrush(RGB(90,210,145));
#ifndef _WIN64
    placement_key_color=CreateSolidBrush(RGB(70,136,211));
#endif
    WNDCLASSW cls={.lpfnWndProc=window_proc,.lpszClassName=L"ExecutePaint"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    for (unsigned i=0;i<2;++i) {
        DWORD style=WS_POPUP|WS_VISIBLE;
#ifndef _WIN64
        if (i) style=WS_OVERLAPPEDWINDOW; /* Show later, after the desktop changes size. */
#endif
        if (!CreateWindowExW(0,cls.lpszClassName,i ? L"Paint B" : L"Paint A",style,
            i ? CW_USEDEFAULT : 367,i ? 0 : -7,i ? 180 : 240,i ? 120 : 160,NULL,NULL,NULL,&views[i])) ExitProcess(1);
    }
    MSG msg;
    int result;
#ifndef _WIN64
    for (;;) {
        if (!PeekMessageA(&msg,NULL,0,0,PM_REMOVE)) continue;
        if (msg.message==WM_QUIT) { result=0; break; }
        DispatchMessageW(&msg);
    }
#else
    while ((result=GetMessageW(&msg,NULL,0,0))>0) DispatchMessageW(&msg);
#endif
    ExitProcess(result<0 ? 2 : (unsigned)msg.wParam);
}
