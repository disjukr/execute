#include <windows.h>

#define REQUIRE(condition,code) do { if (!(condition)) ExitProcess(code); } while (0)
static const COLORREF canvas=RGB(35,59,83);
static const COLORREF ink=RGB(183,43,87);
static HFONT face;
#ifdef _WIN64
static HANDLE font_resource;
#endif
static const WCHAR font_path[]=L"C:\\Fixture\\composite.ttf";

static void load_face(void)
{
#ifdef _WIN64
    static BYTE bytes[8192];
    DWORD size=0,count=0;
    HANDLE f=CreateFileW(font_path,GENERIC_READ,FILE_SHARE_READ,
        NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    REQUIRE(f!=INVALID_HANDLE_VALUE && ReadFile(f,bytes,sizeof(bytes),&size,NULL) && CloseHandle(f),1);
    font_resource=AddFontMemResourceEx(bytes,size,NULL,&count);
    REQUIRE(font_resource && count==1,2);
#else
    REQUIRE(AddFontResourceExW(font_path,FR_PRIVATE,NULL)==1,2);
#endif
    LOGFONTW logical={.lfHeight=-32,.lfWeight=FW_NORMAL,.lfCharSet=DEFAULT_CHARSET,
        .lfQuality=NONANTIALIASED_QUALITY,.lfFaceName=L"Execute Composite Fixture"};
    face=CreateFontIndirectW(&logical);
    REQUIRE(face,2);
}

static void released(void)
{
    REQUIRE(DeleteObject(face),3);
#ifdef _WIN64
    REQUIRE(RemoveFontMemResourceEx(font_resource),3);
#else
    REQUIRE(RemoveFontResourceExW(font_path,FR_PRIVATE,NULL),3);
#endif
}

static void paint_checked(HDC dc,const DWORD *pixels)
{
    HGDIOBJ old_font=SelectObject(dc,face);
    HBRUSH brush=CreateSolidBrush(canvas);
    HGDIOBJ old_brush=SelectObject(dc,brush);
    REQUIRE(old_font && old_brush && PatBlt(dc,0,0,72,48,PATCOPY),4);
    REQUIRE(SetTextColor(dc,ink)==RGB(0,0,0) && SetBkMode(dc,TRANSPARENT),5);
    TEXTMETRICW metrics;
    SIZE extent;
    /* C has a 25-pixel hmtx advance but uses the 20-pixel body metrics. */
    REQUIRE(GetTextMetricsW(dc,&metrics) && metrics.tmAscent==24 &&
        GetTextExtentPoint32W(dc,L"C",1,&extent) && extent.cx==20,6);

    /* E is a valid scaled composite. Neither a preceding simple glyph
     * nor the explicit opaque rectangle may be painted on rejection. */
    const RECT failure={52,1,72,42};
    REQUIRE(!ExtTextOutW(dc,52,4,ETO_OPAQUE,&failure,L"AE",2,NULL),7);
    for (int y=1;y<42;y++) for (int x=52;x<72;x++)
        REQUIRE(GetPixel(dc,x,y)==canvas,8);

    /* The simple reference glyph contains the exact translated outlines
     * inline; compare all pixels rather than trusting just two spots. */
    REQUIRE(TextOutW(dc,8,4,L"C",1) && TextOutW(dc,34,4,L"D",1),9);
    REQUIRE(GetPixel(dc,7,10)==ink && GetPixel(dc,12,22)==ink &&
        GetPixel(dc,9,13)==canvas && GetPixel(dc,21,22)==canvas,10);
    for (int y=0;y<36;y++) for (int x=4;x<24;x++) {
        COLORREF reference=GetPixel(dc,x+26,y);
        REQUIRE(GetPixel(dc,x,y)==reference,11);
        if (pixels) {
            DWORD bgr=((DWORD)GetRValue(reference)<<16)|((DWORD)GetGValue(reference)<<8)|
                       GetBValue(reference);
            REQUIRE((pixels[y*72+x]&0xffffff)==bgr,12);
        }
    }
    /* Clip away the translated accent in a separate draw, preserving
     * the bottom part of the body and the untouched surrounding DIB. */
    const RECT clip={11,36,21,46};
    REQUIRE(ExtTextOutW(dc,8,24,ETO_CLIPPED,&clip,L"C",1,NULL) &&
        GetPixel(dc,12,42)==ink && GetPixel(dc,7,30)==canvas &&
        GetPixel(dc,10,42)==canvas && GetPixel(dc,12,46)==canvas,13);
    REQUIRE(SelectObject(dc,old_font)==face && SelectObject(dc,old_brush)==brush &&
        DeleteObject(brush),14);
}

#ifdef PROBE_WINDOW
static LRESULT CALLBACK on_message(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        REQUIRE(dc,15);
        paint_checked(dc,NULL);
        REQUIRE(EndPaint(hwnd,&paint),16);
        return 0;
    }
    if (msg==WM_CLOSE) {
        REQUIRE(DestroyWindow(hwnd),17);
        return 0;
    }
    if (msg==WM_DESTROY) { PostQuitMessage(42); return 0; }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
#endif

void start(void)
{
    load_face();
#ifdef PROBE_WINDOW
    WNDCLASSW cls={.lpfnWndProc=on_message,.lpszClassName=L"CompositeTrueTypeWindow"};
    REQUIRE(RegisterClassW(&cls) && CreateWindowExW(0,cls.lpszClassName,L"Composite TrueType Guest",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,112,112,NULL,NULL,NULL,NULL),18);
    MSG msg;
    BOOL status;
    while ((status=GetMessageW(&msg,NULL,0,0))>0) DispatchMessageW(&msg);
    REQUIRE(status==0 && msg.wParam==42,19);
#else
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=72,.biHeight=-48,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ prior=SelectObject(dc,bitmap);
    REQUIRE(dc && bitmap && bits && prior,20);
    paint_checked(dc,bits);
    REQUIRE(SelectObject(dc,prior)==bitmap && DeleteObject(bitmap) && DeleteDC(dc),21);
#endif
    released();
    ExitProcess(42);
}
