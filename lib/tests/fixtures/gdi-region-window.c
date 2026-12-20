#include <windows.h>
#include "user32-update-region-probe.h"

__declspec(dllimport) INT WINAPI GetDCDpiScaleValue(HDC);

static void draw_regions(HDC dc)
{
    if (GetDCDpiScaleValue(dc)!=1 || GetDeviceCaps(dc,LOGPIXELSX)!=96)
        ExitProcess(223);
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

static void draw_masked_icon(HDC dst,HDC source,DWORD *bottom_up,int x)
{
    /* Source top rows are the last two rows in this 80 x 64 bottom-up DIB. */
    DWORD *a=bottom_up+63*80,*b=bottom_up+62*80;
    a[0]=b[1]=0;
    a[1]=b[0]=0x00ffffffu;
    if (!BitBlt(dst,x,2,2,2,source,0,0,SRCAND)) ExitProcess(9);
    a[0]=0x00d06010u;
    b[1]=0x001040e0u;
    a[1]=b[0]=0;
    if (!BitBlt(dst,x,2,2,2,source,0,0,SRCPAINT)) ExitProcess(10);
}
static void draw_bitmap_brush(HDC dst)
{
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dst,&info,DIB_RGB_COLORS,&bits,NULL,0);
    if (!bitmap || !bits) ExitProcess(11);
    DWORD *tile=bits;
    tile[0]=0xff123456; tile[1]=0xff789abc;
    tile[2]=0xffff5500; tile[3]=0xff00aaee;
    HBRUSH brush=CreatePatternBrush(bitmap);
    HDC source=CreateCompatibleDC(dst);
    HGDIOBJ stock=SelectObject(source,bitmap);
    if (!brush || !source || !stock) ExitProcess(12);
    /* A different live source supplies the S input; the selected brush
     * still supplies the original immutable P input. */
    tile[0]=0xff0fff3c; tile[1]=0xfff0cc0f;
    HGDIOBJ old=SelectObject(dst,brush);
    if (!old || !SetBrushOrgEx(dst,35,7,NULL) ||
        IntersectClipRect(dst,35,6,40,10)!=SIMPLEREGION ||
        ExcludeClipRect(dst,36,7,37,8)!=COMPLEXREGION ||
        !PatBlt(dst,34,6,7,4,PATCOPY) ||
        !PatBlt(dst,38,7,1,1,PATINVERT) ||
        SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        !BitBlt(dst,42,7,1,1,source,0,0,MERGECOPY) ||
        !BitBlt(dst,43,7,1,1,source,1,0,PATPAINT) ||
        SelectObject(dst,old)!=brush || !DeleteObject(brush) ||
        SelectObject(source,stock)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(source)) ExitProcess(13);
}
static void draw_pixels(HDC dst)
{
    COLORREF base=RGB(0x11,0x22,0x33), first=RGB(0x6a,0xbc,0xde), pen=RGB(0x0f,0x30,0x55);
    if (GetPixel(dst,51,8)!=base ||
        SetPixel(dst,50,8,first)!=first || GetPixel(dst,50,8)!=first ||
        IntersectClipRect(dst,50,8,51,9)!=SIMPLEREGION ||
        SetROP2(dst,R2_XORPEN)!=R2_COPYPEN || GetROP2(dst)!=R2_XORPEN ||
        SetPixel(dst,50,8,pen)!=pen || GetPixel(dst,50,8)!=(first^pen) ||
        !SetPixelV(dst,51,8,pen) || GetPixel(dst,51,8)!=base ||
        SetROP2(dst,R2_COPYPEN)!=R2_XORPEN || SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        !SetPixelV(dst,52,8,RGB(4,5,6)) || GetPixel(dst,52,8)!=RGB(4,5,6)) ExitProcess(14);
}
static void draw_stroke(HDC dst)
{
    HPEN pen=CreatePen(PS_SOLID,1,RGB(0x91,0x82,0x73));
    HPEN old=SelectObject(dst,pen);
    POINT p;
    if (!pen || old!=GetStockObject(BLACK_PEN) ||
        IntersectClipRect(dst,55,10,62,14)!=SIMPLEREGION ||
        ExcludeClipRect(dst,57,11,58,12)!=COMPLEXREGION ||
        SetROP2(dst,R2_XORPEN)!=R2_COPYPEN ||
        !MoveToEx(dst,55,10,NULL) || !LineTo(dst,61,13) ||
        !GetCurrentPositionEx(dst,&p) || p.x!=61 || p.y!=13 ||
        SetROP2(dst,R2_COPYPEN)!=R2_XORPEN || SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        SelectObject(dst,old)!=pen || !DeleteObject(pen)) ExitProcess(15);
}
static void draw_polylines(HDC dst)
{
    HPEN pen=CreatePen(PS_SOLID,1,RGB(0x91,0x82,0x73));
    HPEN old=SelectObject(dst,pen);
    const POINT line[]={{63,20},{66,20},{66,23}};
    const POINT next[]={{70,22},{70,24}};
    POINT cursor;
    if (!pen || old!=GetStockObject(BLACK_PEN) ||
        IntersectClipRect(dst,62,19,71,25)!=SIMPLEREGION ||
        ExcludeClipRect(dst,66,21,67,22)!=COMPLEXREGION ||
        SetROP2(dst,R2_XORPEN)!=R2_COPYPEN ||
        !MoveToEx(dst,68,22,NULL) || !Polyline(dst,line,3) ||
        !GetCurrentPositionEx(dst,&cursor) || cursor.x!=68 || cursor.y!=22 ||
        !PolylineTo(dst,next,2) ||
        !GetCurrentPositionEx(dst,&cursor) || cursor.x!=70 || cursor.y!=24 ||
        SetROP2(dst,R2_COPYPEN)!=R2_XORPEN || SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        SelectObject(dst,old)!=pen || !DeleteObject(pen)) ExitProcess(16);
}
static void draw_rectangle(HDC dst)
{
    HPEN pen=CreatePen(PS_SOLID,1,RGB(0x91,0x82,0x73));
    HBRUSH brush=CreateSolidBrush(RGB(0x12,0x34,0x56));
    HPEN old_pen=SelectObject(dst,pen);
    HBRUSH old_brush=SelectObject(dst,brush);
    if (!pen || !brush || !old_pen || !old_brush ||
        IntersectClipRect(dst,35,40,44,48)!=SIMPLEREGION ||
        ExcludeClipRect(dst,38,43,39,44)!=COMPLEXREGION ||
        SetROP2(dst,R2_XORPEN)!=R2_COPYPEN ||
        !Rectangle(dst,36,41,43,47) ||
        SetROP2(dst,R2_COPYPEN)!=R2_XORPEN || SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        SelectObject(dst,old_pen)!=pen || !DeleteObject(pen) ||
        SelectObject(dst,old_brush)!=brush || !DeleteObject(brush)) ExitProcess(17);
}
static void draw_compatible_bitmap(HDC dst,BOOL dib)
{
    HDC dc=CreateCompatibleDC(dst);
    HBITMAP bitmap=CreateCompatibleBitmap(dst,5,3);
    HGDIOBJ stock=SelectObject(dc,bitmap);
    DIBSECTION info;
    int info_size=GetObjectW(bitmap,sizeof(info),&info);
    if (!dc || !bitmap || !stock || info.dsBm.bmWidth!=5 || info.dsBm.bmHeight!=3 ||
        info.dsBm.bmBitsPixel!=32 ||
        info_size!=(dib ? sizeof(DIBSECTION) : sizeof(BITMAP)) ||
        !!info.dsBm.bmBits!=dib) ExitProcess(18);
    HRGN color_tile=CreateRectRgn(1,1,4,3);
    HBRUSH color=CreateSolidBrush(RGB(0x38,0x99,0x71));
    if (!color_tile || !color || !FillRgn(dc,color_tile,color) ||
        !SetPixelV(dc,3,2,RGB(0x68,0x24,0xac)) ||
        !BitBlt(dst,8,40,5,3,dc,0,0,SRCCOPY) ||
        !DeleteObject(color) || !DeleteObject(color_tile) ||
        SelectObject(dc,stock)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(dc)) ExitProcess(19);
}
static void draw_mapped(HDC dst)
{
    POINT location={2,2};
    HBRUSH brush=CreateSolidBrush(RGB(90,135,202)), old=SelectObject(dst,brush);
    if (!brush || !old || SetMapMode(dst,MM_ANISOTROPIC)!=MM_TEXT ||
        !SetWindowExtEx(dst,2,2,NULL) || !SetViewportExtEx(dst,4,-4,NULL) ||
        !SetViewportOrgEx(dst,48,42,NULL) ||
        !LPtoDP(dst,&location,1) || location.x!=52 || location.y!=38 ||
        IntersectClipRect(dst,1,1,4,3)!=SIMPLEREGION ||
        ExcludeClipRect(dst,3,2,4,3)!=COMPLEXREGION ||
        !PatBlt(dst,1,1,3,2,PATCOPY) || !SetPixelV(dst,2,2,RGB(231,71,61)) ||
        SetMapMode(dst,MM_TEXT)!=MM_ANISOTROPIC || !SetViewportOrgEx(dst,0,0,NULL) ||
        SelectClipRgn(dst,NULL)!=SIMPLEREGION ||
        SelectObject(dst,old)!=brush || !DeleteObject(brush)) ExitProcess(20);
}
static void draw_mapped_bitmap(HDC dst)
{
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=8,.biHeight=-3,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC source=CreateCompatibleDC(dst);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(source,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ stock=SelectObject(source,bitmap);
    if (!source || !bitmap || !bits || !stock ||
        !SetPixelV(source,5,1,RGB(225,82,45)) || !SetPixelV(source,4,1,RGB(19,157,123)) ||
        !SetPixelV(source,3,1,RGB(80,92,218)) ||
        SetMapMode(source,MM_ANISOTROPIC)!=MM_TEXT || !SetWindowExtEx(source,2,2,NULL) ||
        !SetViewportExtEx(source,-2,2,NULL) || !SetViewportOrgEx(source,5,1,NULL) ||
        SetMapMode(dst,MM_ANISOTROPIC)!=MM_TEXT || !SetWindowExtEx(dst,2,2,NULL) ||
        !SetViewportExtEx(dst,4,-4,NULL) || !SetViewportOrgEx(dst,60,46,NULL) ||
        !StretchBlt(dst,0,0,3,1,source,0,0,3,1,SRCCOPY) ||
        SetMapMode(dst,MM_TEXT)!=MM_ANISOTROPIC || !SetViewportOrgEx(dst,0,0,NULL) ||
        SelectObject(source,stock)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(source)) ExitProcess(21);
}
static void draw_shrunk_bitmap(HDC dst)
{
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=5,.biHeight=5,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC source=CreateCompatibleDC(dst);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(source,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ stock=SelectObject(source,bitmap);
    if (!source || !bitmap || !bits || !stock) ExitProcess(22);
    for (int y=0;y<5;y++) for (int x=0;x<5;x++)
        if (!SetPixelV(source,x,y,RGB(40+10*x,70+15*y,112))) ExitProcess(22);
    if (SetMapMode(source,MM_ANISOTROPIC)!=MM_TEXT || !SetViewportExtEx(source,-1,1,NULL) ||
        !SetViewportOrgEx(source,4,0,NULL) ||
        SetMapMode(dst,MM_ANISOTROPIC)!=MM_TEXT || !SetViewportExtEx(dst,1,-1,NULL) ||
        !SetViewportOrgEx(dst,20,42,NULL) || SetStretchBltMode(dst,COLORONCOLOR)!=BLACKONWHITE ||
        !StretchBlt(dst,0,0,3,3,source,0,0,5,5,SRCCOPY) ||
        SetStretchBltMode(dst,BLACKONWHITE)!=COLORONCOLOR || SetMapMode(dst,MM_TEXT)!=MM_ANISOTROPIC ||
        !SetViewportOrgEx(dst,0,0,NULL) || SelectObject(source,stock)!=bitmap ||
        !DeleteObject(bitmap) || !DeleteDC(source)) ExitProcess(23);
}
static void draw_partial_blit(HDC dst)
{
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,.biHeight=2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC source=CreateCompatibleDC(dst);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(source,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ stock=SelectObject(source,bitmap);
    if (!source || !bitmap || !bits || !stock ||
        !SetPixelV(source,1,0,RGB(29,119,230)) || !SetPixelV(source,2,0,RGB(245,132,49)) ||
        !SetPixelV(source,1,1,RGB(95,211,61)) || !SetPixelV(source,2,1,RGB(211,41,172)) ||
        SetMapMode(source,MM_ANISOTROPIC)!=MM_TEXT || !SetViewportExtEx(source,-1,1,NULL) ||
        !SetViewportOrgEx(source,3,0,NULL) ||
        SetMapMode(dst,MM_ANISOTROPIC)!=MM_TEXT || !SetViewportExtEx(dst,-1,1,NULL) ||
        !SetViewportOrgEx(dst,74,44,NULL) ||
        !BitBlt(dst,0,0,3,2,source,0,0,SRCCOPY) ||
        SetMapMode(dst,MM_TEXT)!=MM_ANISOTROPIC || !SetViewportOrgEx(dst,0,0,NULL) ||
        SelectObject(source,stock)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(source)) ExitProcess(24);
}
static void draw_readback(HDC dst)
{
    HDC source=CreateCompatibleDC(dst), target=CreateCompatibleDC(dst);
    HBITMAP original=CreateCompatibleBitmap(dst,2,2);
    HGDIOBJ stock_src=SelectObject(source,original);
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    void *pixels=NULL;
    HBITMAP readback=CreateDIBSection(target,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    HGDIOBJ stock_dst=SelectObject(target,readback);
    if (!source || !target || !original || !readback || !pixels || !stock_src || !stock_dst ||
        !SetPixelV(source,0,0,RGB(216,59,73)) || !SetPixelV(source,1,0,RGB(85,187,37)) ||
        !SetPixelV(source,0,1,RGB(59,83,219)) || !SetPixelV(source,1,1,RGB(217,175,51)) ||
        GetDIBits(dst,original,0,2,pixels,&info,DIB_RGB_COLORS)!=2 ||
        !BitBlt(dst,72,30,2,2,target,0,0,SRCCOPY) ||
        SelectObject(source,stock_src)!=original || SelectObject(target,stock_dst)!=readback ||
        !DeleteObject(original) || !DeleteObject(readback) || !DeleteDC(source) || !DeleteDC(target))
        ExitProcess(25);
}
static void draw_background_modes(HDC dc)
{
    HBRUSH hatch=CreateHatchBrush(HS_HORIZONTAL,RGB(140,60,20));
    HGDIOBJ previous=SelectObject(dc,hatch);
    POINT origin;
    if (!hatch || !previous || GetLayout(dc)!=0 || GetBkMode(dc)!=OPAQUE ||
        !SetBrushOrgEx(dc,0,0,&origin) ||
        SetBkMode(dc,TRANSPARENT)!=OPAQUE || !PatBlt(dc,0,40,6,4,PATCOPY) ||
        SetBkMode(dc,OPAQUE)!=TRANSPARENT || !PatBlt(dc,27,40,7,4,PATCOPY) ||
        !SetBrushOrgEx(dc,origin.x,origin.y,NULL) || SelectObject(dc,previous)!=hatch || !DeleteObject(hatch)) ExitProcess(26);
}
static LRESULT CALLBACK paint_window(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_CLOSE) ExitProcess(42);
    if (message != WM_PAINT) return DefWindowProcW(hwnd,message,wparam,lparam);
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    draw_regions(dc);
    draw_bitmap_brush(dc);
    draw_pixels(dc);
    draw_stroke(dc);
    draw_polylines(dc);
    draw_rectangle(dc);
    draw_compatible_bitmap(dc,FALSE);
    draw_mapped(dc);
    draw_mapped_bitmap(dc);
    draw_shrunk_bitmap(dc);
    draw_partial_blit(dc);
    draw_readback(dc);
    draw_background_modes(dc);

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
    draw_bitmap_brush(memory);
    draw_pixels(memory);
    draw_stroke(memory);
    draw_polylines(memory);
    draw_rectangle(memory);
    draw_compatible_bitmap(memory,TRUE);
    draw_mapped(memory);
    draw_mapped_bitmap(memory);
    draw_shrunk_bitmap(memory);
    draw_partial_blit(memory);
    draw_readback(memory);
    draw_background_modes(memory);
    if (!BitBlt(dc,80,0,80,64,memory,0,0,SRCCOPY)) ExitProcess(8);
    draw_masked_icon(dc,memory,bits,30);
    draw_masked_icon(dc,memory,bits,110);
    if (SelectObject(memory,stock)!=bitmap || !DeleteObject(bitmap) ||
        !DeleteDC(memory) || !EndPaint(hwnd,&paint)) ExitProcess(8);
    return 0;
}
void start(void)
{
    WNDCLASSW cls={0};
    cls.lpfnWndProc=paint_window;
    cls.lpszClassName=L"RegionPaintFixture";
    if (!RegisterClassW(&cls)) ExitProcess(4);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"Region Paint",
                              WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,180,90,
                              NULL,NULL,NULL,NULL);
    if (!hwnd) ExitProcess(4);
    check_update_regions(hwnd);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(5);
}
