#include <windows.h>

static LRESULT CALLBACK paint_window(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_CLOSE) ExitProcess(42);
    if (message != WM_PAINT) return DefWindowProcW(hwnd,message,wparam,lparam);

    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    HRGN background=CreateRectRgn(0,0,80,64);
    HRGN hole=CreateRectRgn(10,10,22,22);
    HRGN shape=CreateRectRgn(4,4,28,28);
    HBRUSH base=CreateSolidBrush(RGB(0x11,0x22,0x33));
    HBRUSH fill=CreateSolidBrush(RGB(0x12,0x34,0x56));
    HBRUSH frame=CreateSolidBrush(RGB(0x10,0x70,0x20));
    if (!dc || !background || !hole || !shape || !base || !fill || !frame) ExitProcess(1);
    HGDIOBJ previous=SelectObject(dc,base);
    if (!previous || !PaintRgn(dc,background) ||
        CombineRgn(shape,shape,hole,RGN_DIFF)!=COMPLEXREGION ||
        IntersectClipRect(dc,6,0,30,32)!=SIMPLEREGION ||
        !FillRgn(dc,shape,fill) || !FrameRgn(dc,shape,frame,2,2) ||
        !SetRectRgn(hole,8,6,10,9) || !InvertRgn(dc,hole)) ExitProcess(2);
    if (SelectClipRgn(dc,NULL)!=SIMPLEREGION || SelectObject(dc,previous)!=base ||
        !DeleteObject(base) || !DeleteObject(fill) || !DeleteObject(frame) ||
        !DeleteObject(background) || !DeleteObject(shape) || !DeleteObject(hole) ||
        !EndPaint(hwnd,&paint)) ExitProcess(3);
    return 0;
}
void start(void)
{
    WNDCLASSW cls={0};
    cls.lpfnWndProc=paint_window;
    cls.lpszClassName=L"RegionPaintFixture";
    if (!RegisterClassW(&cls) ||
        !CreateWindowExW(0,cls.lpszClassName,L"Region Paint",
                         WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,100,90,
                         NULL,NULL,NULL,NULL)) ExitProcess(4);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(5);
}
