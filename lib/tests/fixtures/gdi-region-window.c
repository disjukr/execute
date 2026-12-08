#include <windows.h>

static void draw_regions(HDC dc)
{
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
        !DeleteObject(background) || !DeleteObject(shape) || !DeleteObject(hole)) ExitProcess(3);
}

static LRESULT CALLBACK paint_window(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_CLOSE) ExitProcess(42);
    if (message != WM_PAINT) return DefWindowProcW(hwnd,message,wparam,lparam);
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    draw_regions(dc);

    /* Draw the same pattern into a bottom-up selected DIB before presenting it. */
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=80,.biHeight=64,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC memory=CreateCompatibleDC(dc);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(memory,&info,DIB_RGB_COLORS,&bits,NULL,0);
    if (!memory || !bitmap || !bits) ExitProcess(6);
    HGDIOBJ stock=SelectObject(memory,bitmap);
    if (!stock) ExitProcess(7);
    draw_regions(memory);
    if (!StretchBlt(dc,80,0,80,64,memory,0,0,80,64,SRCCOPY) ||
        SelectObject(memory,stock)!=bitmap || !DeleteObject(bitmap) ||
        !DeleteDC(memory) || !EndPaint(hwnd,&paint)) ExitProcess(8);
    return 0;
}
void start(void)
{
    WNDCLASSW cls={0};
    cls.lpfnWndProc=paint_window;
    cls.lpszClassName=L"RegionPaintFixture";
    if (!RegisterClassW(&cls) ||
        !CreateWindowExW(0,cls.lpszClassName,L"Region Paint",
                         WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,180,90,
                         NULL,NULL,NULL,NULL)) ExitProcess(4);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(5);
}
