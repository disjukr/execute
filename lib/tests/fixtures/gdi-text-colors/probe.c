#include <windows.h>

#define REQUIRE(condition,code) do { if (!(condition)) ExitProcess(code); } while (0)

struct surface {
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ prior_bitmap,prior_font;
    DWORD *pixels;
};

static struct surface make_surface(HFONT font,COLORREF canvas)
{
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=64,.biHeight=-48,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    struct surface s={.dc=CreateCompatibleDC(NULL)};
    void *bits=NULL;
    REQUIRE(s.dc,1);
    s.bitmap=CreateDIBSection(s.dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    s.pixels=bits;
    REQUIRE(s.bitmap && bits,2);
    s.prior_bitmap=SelectObject(s.dc,s.bitmap);
    s.prior_font=SelectObject(s.dc,font);
    HBRUSH brush=CreateSolidBrush(canvas);
    HGDIOBJ prior_brush=SelectObject(s.dc,brush);
    REQUIRE(s.prior_bitmap && s.prior_font && brush && prior_brush &&
        PatBlt(s.dc,0,0,64,48,PATCOPY) && SelectObject(s.dc,prior_brush)==brush &&
        DeleteObject(brush),3);
    return s;
}

static BOOL pixel_is(const struct surface *s,INT x,INT y,COLORREF rgb)
{
    DWORD bgr=((DWORD)GetRValue(rgb)<<16)|((DWORD)GetGValue(rgb)<<8)|GetBValue(rgb);
    return GetPixel(s->dc,x,y)==rgb && (s->pixels[y*64+x]&0xffffff)==bgr;
}

static void dispose_surface(struct surface s,HFONT font)
{
    REQUIRE(SelectObject(s.dc,s.prior_font)==font &&
        SelectObject(s.dc,s.prior_bitmap)==s.bitmap && DeleteObject(s.bitmap) && DeleteDC(s.dc),14);
}

void start(void)
{
    static BYTE font_bytes[65536];
    HANDLE file=CreateFileW(L"C:\\Fixtures\\execute-metrics.ttf",GENERIC_READ,FILE_SHARE_READ,
        NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    DWORD bytes=0,count=0;
    REQUIRE(file!=INVALID_HANDLE_VALUE && ReadFile(file,font_bytes,sizeof(font_bytes),&bytes,NULL) &&
        CloseHandle(file),15);
    HANDLE resource=AddFontMemResourceEx(font_bytes,bytes,NULL,&count);
    LOGFONTW logical={.lfHeight=-32,.lfWeight=FW_NORMAL,.lfCharSet=DEFAULT_CHARSET,
        .lfQuality=NONANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&logical);
    REQUIRE(resource && count==1 && font,16);

    const COLORREF black=RGB(0,0,0),white=RGB(255,255,255),canvas=RGB(27,51,74);
    const COLORREF ink=RGB(183,43,87),paper=RGB(21,199,103),peer_ink=RGB(74,117,211),
        peer_paper=RGB(233,151,56);
    struct surface a=make_surface(font,canvas),b=make_surface(font,canvas);
    SetLastError(0x4321);
    REQUIRE(GetTextColor(a.dc)==black && GetBkColor(a.dc)==white &&
        GetTextColor(b.dc)==black && GetBkColor(b.dc)==white && GetLastError()==0x4321,4);
    REQUIRE(SetTextColor(a.dc,ink)==black && SetBkColor(a.dc,paper)==white &&
        GetTextColor(a.dc)==ink && GetBkColor(a.dc)==paper && GetLastError()==0x4321,5);
    REQUIRE(GetTextColor(b.dc)==black && GetBkColor(b.dc)==white &&
        SetTextColor(b.dc,peer_ink)==black && SetBkColor(b.dc,peer_paper)==white &&
        GetTextColor(a.dc)==ink && GetBkColor(a.dc)==paper && GetLastError()==0x4321,6);

    REQUIRE(SetBkMode(a.dc,OPAQUE) && SetBkMode(b.dc,TRANSPARENT) &&
        TextOutW(a.dc,4,4,L"A",1) && TextOutW(b.dc,4,4,L"A",1),7);
    REQUIRE(pixel_is(&a,4,4,paper) && pixel_is(&b,4,4,canvas) &&
        pixel_is(&a,0,0,canvas) && pixel_is(&b,0,0,canvas),8);
    BOOL ink_found=FALSE;
    for (INT y=4;y<40;y++) for (INT x=4;x<34;x++)
        if (pixel_is(&a,x,y,ink)) {
            REQUIRE(pixel_is(&b,x,y,peer_ink),9);
            ink_found=TRUE;
        }
    REQUIRE(ink_found,9);

    const RECT fill={40,10,52,20};
    REQUIRE(ExtTextOutW(b.dc,0,0,ETO_OPAQUE,&fill,NULL,0,NULL) &&
        pixel_is(&b,40,10,peer_paper) && pixel_is(&b,51,19,peer_paper) &&
        pixel_is(&b,39,10,canvas) && pixel_is(&a,40,10,canvas),10);

    /* Wine stores the entire COLORREF; all-one bits can also be a value. */
    SetLastError(0x4321);
    REQUIRE(SetTextColor(a.dc,CLR_INVALID)==ink && GetTextColor(a.dc)==CLR_INVALID &&
        SetTextColor(a.dc,black)==CLR_INVALID && GetTextColor(a.dc)==black &&
        SetBkColor(a.dc,CLR_INVALID)==paper && GetBkColor(a.dc)==CLR_INVALID &&
        SetBkColor(a.dc,white)==CLR_INVALID && GetBkColor(a.dc)==white &&
        GetLastError()==0x4321,11);
    REQUIRE(TextOutW(a.dc,4,4,L" ",1) && pixel_is(&a,4,4,white) &&
        GetTextColor(b.dc)==peer_ink && GetBkColor(b.dc)==peer_paper,12);

    /* Pin Wine's invalid-HDC asymmetry separately from COLORREF values. */
    SetLastError(0x4321);
    REQUIRE(GetTextColor(NULL)==0 && GetLastError()==ERROR_INVALID_HANDLE,13);
    SetLastError(0x4321);
    REQUIRE(GetBkColor(NULL)==CLR_INVALID && GetLastError()==ERROR_INVALID_HANDLE,13);
    SetLastError(0x4321);
    REQUIRE(SetTextColor(NULL,ink)==CLR_INVALID && GetLastError()==ERROR_INVALID_HANDLE,13);
    SetLastError(0x4321);
    REQUIRE(SetBkColor(NULL,paper)==CLR_INVALID && GetLastError()==ERROR_INVALID_HANDLE,13);
    SetLastError(0x4321);
    REQUIRE(GetTextColor((HDC)a.bitmap)==0 && GetLastError()==ERROR_INVALID_HANDLE,13);

    dispose_surface(a,font);
    dispose_surface(b,font);
    REQUIRE(DeleteObject(font) && RemoveFontMemResourceEx(resource),17);
    ExitProcess(42);
}
