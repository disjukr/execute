#include <windows.h>

__declspec(dllimport) BOOL WINAPI GdiAlphaBlend(HDC,int,int,int,int,HDC,int,int,int,int,BLENDFUNCTION);
__declspec(dllimport) int _cputs(const char *);

#define CHECK(test,code) do { if (!(test)) return code; } while (0)
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l)
{
    return DefWindowProcW(h,m,w,l);
}
static HBITMAP dib(HDC dc,DWORD **pixels,int w,int h)
{
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=w,
        .biHeight=-h,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *bits=NULL;
    HBITMAP out=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    *pixels=bits;
    return out;
}
static DWORD *selected(HDC dc,HBITMAP *bitmap,int w,int h)
{
    DIBSECTION out;
    *bitmap=GetCurrentObject(dc,OBJ_BITMAP);
    if (!*bitmap || GetObjectW(*bitmap,sizeof(out),&out)!=sizeof(out) ||
        out.dsBmih.biWidth!=w || out.dsBmih.biHeight!=-h ||
        out.dsBm.bmWidthBytes!=w*4 || out.dsBmih.biCompression!=BI_RGB ||
        out.dsBm.bmBitsPixel!=32 || out.dshSection) return NULL;
    return out.dsBm.bmBits;
}
DWORD WINAPI start(void)
{
    const WCHAR name[]=L"Same Wine GDI HWND";
    const WNDCLASSW wc={.lpszClassName=name,.lpfnWndProc=proc};
    CHECK(RegisterClassW(&wc),31);
    HWND target=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,20,25,40,32,0,0,0,0);
    CHECK(target && InvalidateRect(target,NULL,FALSE),32);
    PAINTSTRUCT paint;
    const HDC display=BeginPaint(target,&paint);
    CHECK(display && ((ULONG_PTR)display&0x7f0000u)==0x410000u &&
          paint.rcPaint.right==40 && paint.rcPaint.bottom==32,33);
    HBITMAP first;
    DWORD *pixels=selected(display,&first,40,32);
    CHECK(pixels && pixels[0]==0xff000000,34);
    const HDC src=CreateCompatibleDC(display);
    DWORD *colour;
    HBITMAP tile=dib(src,&colour,3,1);
    CHECK(src && tile && colour && SelectObject(src,tile),35);
    colour[0]=0xfff52146; colour[1]=0x000e2ac7; colour[2]=0x5a353535;
    pixels[2]=0xffaa5522;
    const BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    CHECK(BitBlt(display,0,0,2,1,src,0,0,SRCCOPY) &&
          GdiAlphaBlend(display,2,0,1,1,src,2,0,1,1,blend),36);
    CHECK(pixels[0]==0xfff52146 && pixels[1]==0x000e2ac7 &&
          pixels[2]==0xffa36c4b && EndPaint(target,&paint) && pixels[1]==0x000e2ac7,37);
    _cputs("frame-first");
    const MSG resize={.hwnd=target,.message=0x80000001,.lParam=MAKELPARAM(56,44)};
    CHECK(DispatchMessageW(&resize) && BeginPaint(target,&paint)==display &&
          paint.rcPaint.right==56 && paint.rcPaint.bottom==44,38);
    HBITMAP second;
    pixels=selected(display,&second,56,44);
    BITMAP obsolete;
    CHECK(pixels && first!=second && !GetObjectW(first,sizeof(obsolete),&obsolete) &&
          pixels[0]==0xff000000,39);
    pixels[0]=0x0035d00b; /* Presentation forces opaque; the DIB stays literal. */
    CHECK(EndPaint(target,&paint) && pixels[0]==0x0035d00b,40);
    _cputs("frame-resized");
    DWORD *outside_bits;
    HBITMAP outside=dib(display,&outside_bits,1,1);
    CHECK(outside && outside_bits && SelectObject(display,outside)==second &&
          !BeginPaint(target,&paint) && !EndPaint(target,&paint) &&
          SelectObject(display,second)==outside && DeleteObject(outside),41);
    CHECK(DestroyWindow(target) && !BeginPaint(target,&paint) &&
          !GetCurrentObject(display,OBJ_BITMAP) && !GetObjectW(second,sizeof(obsolete),&obsolete),43);
    HWND next=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,22,26,40,32,0,0,0,0);
    HBITMAP next_bitmap;
    CHECK(next && next!=target && BeginPaint(next,&paint) &&
          paint.hdc!=display && (pixels=selected(paint.hdc,&next_bitmap,40,32)) &&
          next_bitmap!=second && pixels[0]==0xff000000,44);
    CHECK(DestroyWindow(next) && DeleteDC(src) && DeleteObject(tile),45);
    return 42;
}
