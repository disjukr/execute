/* Native AMD64 regression for the real USER32/GDI32 text pipeline.
 * No metrics, font loading, clipping or raster behavior is supplied by this fixture. */
#include <windows.h>
#include <stdint.h>

enum { WIDTH=160, HEIGHT=80 };
static BYTE font_bytes[4096];
static DWORD reference[WIDTH*HEIGHT];

static void require(BOOL condition, UINT code)
{
    if (!condition) ExitProcess(code);
}

static void clear_dib(DWORD *pixels)
{
    for (UINT i=0;i<WIDTH*HEIGHT;++i) ((volatile DWORD *)pixels)[i]=0x00ffffff;
}

static DWORD rgb(const DWORD *pixels, int x, int y)
{
    return ((const volatile DWORD *)pixels)[y*WIDTH+x]&0xffffff;
}

static void flush_native_gdi(void)
{
    /* Guest DIB writes are synchronous. Native Windows may batch text. */
    typedef BOOL (WINAPI *flush_fn)(void);
    const HMODULE gdi=GetModuleHandleW(L"gdi32.dll");
    const flush_fn flush=gdi ? (flush_fn)GetProcAddress(gdi,"GdiFlush") : NULL;
    if (flush) require(flush(),24);
}

static void layout_test(HDC dc, TEXTMETRICW tm)
{
    WCHAR mixed[]=L"A한", crlf[]=L"AA\r\n한", prefix[]=L"&A", tab[]=L"A\t한";
    SIZE mixed_extent, single_extent, double_extent, korean_extent;
    require(GetTextExtentPoint32W(dc,mixed,2,&mixed_extent) &&
            GetTextExtentPoint32W(dc,mixed,1,&single_extent) &&
            GetTextExtentPoint32W(dc,crlf,2,&double_extent) &&
            GetTextExtentPoint32W(dc,mixed+1,1,&korean_extent) &&
            single_extent.cx>0 && korean_extent.cx>0 && tm.tmHeight>0 && tm.tmAveCharWidth>0,8);

    RECT bounds={7,11,147,60};
    DRAWTEXTPARAMS params={.cbSize=sizeof(params),.iLeftMargin=3,.iRightMargin=5};
    require(DrawTextExW(dc,mixed,-1,&bounds,DT_SINGLELINE|DT_CALCRECT|DT_NOPREFIX,&params)==tm.tmHeight &&
            bounds.left==7 && bounds.top==11 && bounds.right==7+mixed_extent.cx+8 &&
            bounds.bottom==11+tm.tmHeight && params.uiLengthDrawn==2,9);

    bounds=(RECT){7,11,147,60};
    params.iLeftMargin=params.iRightMargin=0;
    const LONG widest=double_extent.cx>korean_extent.cx ? double_extent.cx : korean_extent.cx;
    require(DrawTextExW(dc,crlf,-1,&bounds,DT_CALCRECT|DT_NOPREFIX,&params)==2*tm.tmHeight &&
            bounds.right==7+widest && bounds.bottom==11+2*tm.tmHeight && params.uiLengthDrawn==5,10);

    bounds=(RECT){7,11,147,60};
    require(DrawTextExW(dc,prefix,-1,&bounds,DT_CALCRECT|DT_SINGLELINE|DT_HIDEPREFIX,&params)==tm.tmHeight &&
            bounds.right==7+single_extent.cx && params.uiLengthDrawn==2,11);

    params.iTabLength=4;
    bounds=(RECT){7,11,147,60};
    const INT tabstep=tm.tmAveCharWidth*params.iTabLength;
    const INT tabend=(single_extent.cx/tabstep+1)*tabstep+korean_extent.cx;
    require(DrawTextExW(dc,tab,-1,&bounds,DT_CALCRECT|DT_SINGLELINE|DT_EXPANDTABS|DT_TABSTOP|DT_NOPREFIX,&params)==tm.tmHeight &&
            bounds.right==7+tabend && params.uiLengthDrawn==3,12);

    params.cbSize=sizeof(params)-1;
    params.uiLengthDrawn=0x12345678;
    bounds=(RECT){7,11,147,60};
    require(!DrawTextExW(dc,mixed,-1,&bounds,DT_CALCRECT,&params) && params.uiLengthDrawn==0x12345678 &&
            bounds.right==147 && bounds.bottom==60 &&
            !DrawTextExW(NULL,mixed,-1,&bounds,DT_CALCRECT,NULL) &&
            !DrawTextExW(dc,NULL,-1,&bounds,DT_CALCRECT,NULL),13);
}

static void pixels_test(HDC dc,DWORD *pixels)
{
    WCHAR text[]=L"A한";
    const UINT flags=DT_SINGLELINE|DT_NOPREFIX;
    const int left=8,top=6;
    require(SetBkMode(dc,TRANSPARENT)>0,14);
    RECT rect={left,top,WIDTH,HEIGHT};
    clear_dib(pixels);
    require(DrawTextExW(dc,text,2,&rect,flags|DT_NOCLIP,NULL)>0,15);
    flush_native_gdi();
    int first=WIDTH,last=-1;
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x) {
        DWORD value=rgb(pixels,x,y);
        reference[y*WIDTH+x]=value;
        if (value!=0xffffff) {
            if (x<first) first=x;
            if (x>last) last=x;
        }
    }
    /* Require multiple columns of actual ink. The clip threshold comes
     * from both sides of the measured raster, never a presumed glyph box. */
    require(first>=left && first<last,16);
    const int split=first+(last-first+1)/2;
    rect=(RECT){left,top,split,HEIGHT};
    clear_dib(pixels);
    require(DrawTextExW(dc,text,2,&rect,flags,NULL)>0,17);
    flush_native_gdi();
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x)
        require(rgb(pixels,x,y)==(x>=left && x<split && y>=top ? reference[y*WIDTH+x] : 0xffffff),18);

    clear_dib(pixels);
    require(DrawTextExW(dc,text,2,&rect,flags|DT_NOCLIP,NULL)>0,19);
    flush_native_gdi();
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x)
        require(rgb(pixels,x,y)==reference[y*WIDTH+x],20);

    /* DT_NOCLIP omits the DrawText rectangle, not the existing GDI DC clip. */
    HRGN clip=CreateRectRgn(split,0,WIDTH,HEIGHT);
    require(clip && SelectClipRgn(dc,clip)==SIMPLEREGION,21);
    clear_dib(pixels);
    require(DrawTextExW(dc,text,2,&rect,flags|DT_NOCLIP,NULL)>0,22);
    flush_native_gdi();
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x)
        require(rgb(pixels,x,y)==(x>=split?reference[y*WIDTH+x]:0xffffff),23);
    require(SelectClipRgn(dc,NULL)==SIMPLEREGION && DeleteObject(clip),25);
}

void WINAPI start(void)
{
    HANDLE file=CreateFileW(L"C:\\Fixture\\ExecuteMetrics.ttf",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    DWORD bytes=0,face_count=0;
    require(file!=INVALID_HANDLE_VALUE && ReadFile(file,font_bytes,sizeof(font_bytes),&bytes,NULL) &&
            bytes>0 && bytes<sizeof(font_bytes) && CloseHandle(file),1);
    HANDLE resource=AddFontMemResourceEx(font_bytes,bytes,NULL,&face_count);
    require(resource && face_count==1,2);
    LOGFONTW description={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&description);
    HDC dc=CreateCompatibleDC(NULL);
    require(font && dc,3);
    const HGDIOBJ previous_font=SelectObject(dc,font);
    require(previous_font && previous_font!=HGDI_ERROR,4);
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=WIDTH,
                           .biHeight=-HEIGHT,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels=NULL;
    HBITMAP surface=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    require(surface && pixels,5);
    const HGDIOBJ previous_surface=SelectObject(dc,surface);
    require(previous_surface && previous_surface!=HGDI_ERROR,6);
    TEXTMETRICW metrics;
    require(GetTextMetricsW(dc,&metrics),7);

    layout_test(dc,metrics);
    pixels_test(dc,pixels);
    require(SelectObject(dc,previous_surface)==surface && SelectObject(dc,previous_font)==font &&
            DeleteObject(surface) && DeleteObject(font) && DeleteDC(dc) &&
            RemoveFontMemResourceEx(resource),26);
    ExitProcess(42);
}
