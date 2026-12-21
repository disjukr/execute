/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <commctrl.h>

static HWND horizontal,vertical;
static unsigned events;

static LRESULT WINAPI parent_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_HSCROLL && (HWND)lp==horizontal)
        events|=1u<<LOWORD(wp);
    if (msg==WM_VSCROLL && (HWND)lp==vertical)
        events|=1u<<(16+LOWORD(wp));
    return DefWindowProcW(window,msg,wp,lp);
}

void start(void)
{
    WNDCLASSW cls={.lpfnWndProc=parent_proc,.lpszClassName=L"TrackbarParent",
                   .hInstance=GetModuleHandleW(NULL)};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"Trackbars",WS_OVERLAPPEDWINDOW,
        20,20,400,250,NULL,NULL,cls.hInstance,NULL);
    if (!hwnd) ExitProcess(2);
    horizontal=CreateWindowExW(0,TRACKBAR_CLASSW,NULL,WS_CHILD|WS_VISIBLE|TBS_AUTOTICKS,
        0,0,300,40,hwnd,(HMENU)1,cls.hInstance,NULL);
    vertical=CreateWindowExW(0,TRACKBAR_CLASSW,NULL,WS_CHILD|WS_VISIBLE|TBS_VERT|TBS_NOTICKS,
        315,0,30,160,hwnd,(HMENU)2,cls.hInstance,NULL);
    if (!horizontal || !vertical) ExitProcess(3);
    SendMessageW(horizontal,TBM_SETRANGE,TRUE,MAKELONG(0,50));
    SendMessageW(horizontal,TBM_SETLINESIZE,0,2);
    SendMessageW(horizontal,TBM_SETPOS,TRUE,12);
    if (SendMessageW(horizontal,TBM_GETPOS,0,0)!=12 ||
        SendMessageW(horizontal,TBM_GETRANGEMAX,0,0)!=50 ||
        SendMessageW(horizontal,TBM_GETLINESIZE,0,0)!=2 ||
        SendMessageW(horizontal,TBM_GETTIC,0,0)!=1) ExitProcess(4);
    SendMessageW(horizontal,WM_KEYDOWN,VK_RIGHT,0);
    SendMessageW(horizontal,WM_KEYUP,VK_RIGHT,0);
    if (SendMessageW(horizontal,TBM_GETPOS,0,0)!=14 ||
        !(events&(1u<<TB_LINEDOWN)) || !(events&(1u<<TB_ENDTRACK))) ExitProcess(5);
    SendMessageW(vertical,TBM_SETRANGEMIN,FALSE,-10);
    SendMessageW(vertical,TBM_SETPOS,TRUE,-30);
    if ((LONG)SendMessageW(vertical,TBM_GETPOS,0,0)!=-10) ExitProcess(6);
    SendMessageW(vertical,WM_KEYDOWN,VK_DOWN,0);
    SendMessageW(vertical,WM_KEYUP,VK_DOWN,0);
    if ((LONG)SendMessageW(vertical,TBM_GETPOS,0,0)!=-9 ||
        !(events&(1u<<(16+TB_LINEDOWN))) || !(events&(1u<<(16+TB_ENDTRACK)))) ExitProcess(7);
    RECT thumb={0};
    SendMessageW(horizontal,TBM_GETTHUMBRECT,0,(LPARAM)&thumb);
    if (thumb.left>=thumb.right || thumb.top>=thumb.bottom) ExitProcess(8);
    int x=(thumb.left+thumb.right)/2,y=(thumb.top+thumb.bottom)/2;
    events=0;
    SendMessageW(horizontal,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
    if (GetCapture()!=horizontal) ExitProcess(9);
    SendMessageW(horizontal,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x+70,y));
    SendMessageW(horizontal,WM_LBUTTONUP,0,MAKELPARAM(x+70,y));
    if (SendMessageW(horizontal,TBM_GETPOS,0,0)<=14 || GetCapture() ||
        !(events&(1u<<TB_THUMBTRACK)) || !(events&(1u<<TB_THUMBPOSITION)) ||
        !(events&(1u<<TB_ENDTRACK))) ExitProcess(10);
    if (!DestroyWindow(hwnd)) ExitProcess(11);
    ExitProcess(42);
}
