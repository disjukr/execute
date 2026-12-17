#include <windows.h>
#include <wingdi.h>

int _cputs(const char *);
static const BLENDFUNCTION alpha={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
static const COLORREF background=RGB(170,85,34);
static BOOL painted;
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)
#define BLEND(d,x,y,w,h,s,sx,sy) GdiAlphaBlend(d,x,y,w,h,s,sx,sy,w,h,alpha)

static void paint_alpha(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC paint=BeginPaint(hwnd,&ps);
    CHECK(paint && ps.rcPaint.right>=10 && ps.rcPaint.bottom>=6,1);
    HBRUSH brush=CreateSolidBrush(background);
    CHECK(brush,2);
    HGDIOBJ oldbrush=SelectObject(paint,brush);
    /* The final destination row remains genuinely A=0 in the live window. */
    CHECK(oldbrush && PatBlt(paint,0,0,10,5,PATCOPY),3);
    SelectObject(paint,oldbrush);
    CHECK(DeleteObject(brush),4);

    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=5,.biHeight=3,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    HDC src=CreateCompatibleDC(paint);
    DWORD *pixels=NULL;
    HBITMAP bitmap=CreateDIBSection(src,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    HGDIOBJ original=SelectObject(src,bitmap);
    CHECK(src && bitmap && pixels && original,5);
    /* DIB is bottom-up, with nonzero logical source origin and a full
     * guard row preceding the requested span. The window is RGBA. */
    pixels[14]=0x000000ffu;
    pixels[6]=0x80800000u; pixels[7]=0xff0000ffu; pixels[8]=0x5a0f1e3cu; pixels[9]=0xff1e140au;
    pixels[1]=0x00000000u; pixels[2]=0xffaaaaaau; pixels[3]=0xff00ff40u; pixels[4]=0x4028091eu;

#ifdef ORDINARY_GDI
    const BLENDFUNCTION half={AC_SRC_OVER,0,128,AC_SRC_ALPHA};
    /* Leave an untouched transparent pixel beside a partially opaque one. */
    CHECK(GdiAlphaBlend(paint,5,5,2,1,src,1,1,1,1,half) &&
        BLEND(paint,9,5,1,1,src,1,2),6);
    CHECK(!BLEND(paint,5,2,4,2,src,2,1) && GetPixel(paint,5,2)==background,7);
#else
    /* Request crosses opaque row y=4 and transparent row y=5. A whole
     * earlier source pixel would have changed row 4 under partial writes. */
    CHECK(!BLEND(paint,6,4,2,2,src,1,1) && GetPixel(paint,6,4)==background,6);
    DWORD save=pixels[4];
    pixels[4]=0x02000003u; /* Last sampled pixel is not premultiplied. */
    CHECK(!BLEND(paint,5,2,4,2,src,1,1) && GetPixel(paint,5,2)==background,7);
    pixels[4]=save;
    CHECK(!BLEND(paint,7,1,4,2,src,1,1) && !BLEND(paint,5,2,4,2,src,2,1) &&
        !BLEND(paint,5,2,1,1,paint,0,0) && !BLEND(src,1,1,1,1,paint,0,0),8);
    const BLENDFUNCTION wrong={AC_SRC_OVER,0,128,AC_SRC_ALPHA};
    CHECK(!GdiAlphaBlend(paint,5,2,2,2,src,1,1,1,2,alpha) &&
        !GdiAlphaBlend(paint,5,2,2,2,src,1,1,2,2,wrong),9);
    CHECK(SetViewportOrgEx(src,1,0,NULL) && !BLEND(paint,5,2,4,2,src,1,1) &&
        SetViewportOrgEx(src,0,0,NULL),10);

#endif
    HRGN left=CreateRectRgn(1,1,2,3),right=CreateRectRgn(3,1,5,3),clip=CreateRectRgn(0,0,0,0);
    CHECK(left && right && clip && CombineRgn(clip,left,right,RGN_OR)==COMPLEXREGION &&
        SelectClipRgn(paint,clip)==COMPLEXREGION,11);
    CHECK(BLEND(paint,1,1,4,2,src,1,1),12);
    CHECK(SelectClipRgn(paint,NULL)!=ERROR && DeleteObject(left) && DeleteObject(right) &&
        DeleteObject(clip),13);
    CHECK(GetPixel(paint,1,1)==RGB(213,42,17) && GetPixel(paint,2,1)==background &&
        GetPixel(paint,3,2)==RGB(0,255,64) && GetPixel(paint,4,2)==RGB(167,73,55),14);

#ifdef ORDINARY_GDI
    CHECK(SelectObject(src,original)==bitmap && DeleteObject(bitmap) && DeleteDC(src),15);
#else
    /* A compatible bitmap is not admitted as an owned DIB section. */
    HBITMAP compatible=CreateCompatibleBitmap(paint,2,2);
    CHECK(compatible && SelectObject(src,compatible)==bitmap &&
        !BLEND(paint,5,2,1,1,src,0,0) && SelectObject(src,original)==compatible &&
        DeleteObject(compatible) && DeleteObject(bitmap) && DeleteDC(src),15);
#endif
    CHECK(EndPaint(hwnd,&ps),16);
}

static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_PAINT) {
        if (!painted) {
            paint_alpha(hwnd);
            painted=TRUE;
            _cputs("alpha-painted");
        }
        return 0;
    }
    if (msg==WM_CLOSE) {
        DestroyWindow(hwnd);
        PostQuitMessage(42);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

void start(void)
{
    static const WCHAR name[]=L"Execute.Compact.Alpha";
    WNDCLASSW clazz={.lpfnWndProc=wndproc,.lpszClassName=name};
    CHECK(RegisterClassW(&clazz),20);
    CHECK(CreateWindowExW(0,name,L"Compact alpha receipt",WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU,
        0,0,10,40,NULL,NULL,NULL,NULL),21);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess((UINT)msg.wParam);
}
