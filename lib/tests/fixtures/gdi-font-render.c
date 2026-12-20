#include <windows.h>
#include <usp10.h>

__declspec(dllimport) HANDLE WINAPI AddFontMemResourceEx(PVOID,DWORD,PVOID,DWORD *);
__declspec(dllimport) BOOL WINAPI RemoveFontMemResourceEx(HANDLE);
static BYTE font_bytes[4096];
static HFONT face;
static HANDLE resource;

#if !defined(EXECUTE_GDI_TEXT_WINDOW) && !defined(EXECUTE_GDI_INSTALLED_FONTS)
/* The guest filesystem supplies our Hangul fixture in the installed-font
 * slot. Mixed text must keep the selected UI face and its Latin advances. */
static void check_linked_text(void)
{
    LOGFONTW request={.lfHeight=-20,.lfWeight=FW_NORMAL,
                      .lfCharSet=DEFAULT_CHARSET,.lfFaceName=L"Segoe UI"};
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=64,.biHeight=-40,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HFONT font=CreateFontIndirectW(&request);
    HGDIOBJ old_bitmap=SelectObject(dc,bitmap),old_font=SelectObject(dc,font);
    SIZE latin,hangul,both,measured;
    INT fit,widths[2];
    WCHAR family[LF_FACESIZE];
    if (!dc || !bits || !old_font || !old_bitmap ||
        !GetTextExtentPoint32W(dc,L"A",1,&latin) ||
        !GetTextExtentPoint32W(dc,L"한",1,&hangul) || !hangul.cx ||
        !GetTextExtentPoint32W(dc,L"A한",2,&both) ||
        both.cx!=latin.cx+hangul.cx || both.cy!=latin.cy ||
        !GetTextExtentExPointW(dc,L"A한",2,latin.cx,&fit,widths,&measured) ||
        fit!=1 || widths[0]!=latin.cx || measured.cx!=both.cx || measured.cy!=both.cy ||
        !TextOutW(dc,0,0,L"A한",2) || GetTextFaceW(dc,LF_FACESIZE,family)!=7 ||
        family[0]!='T' || family[5]!='a') ExitProcess(71);
    const DWORD *pixels=bits;
    UINT white=0,ink=0;
    if (both.cx>64 || both.cy>40) ExitProcess(72);
    for (int y=0;y<both.cy;++y) for (int x=latin.cx;x<both.cx;++x) {
        if ((pixels[y*64+x]&0xffffff)==0xffffff) ++white;
        else ++ink;
    }
    if (!white || !ink || SelectObject(dc,old_font)!=font || SelectObject(dc,old_bitmap)!=bitmap ||
        !DeleteObject(font) || !DeleteObject(bitmap) || !DeleteDC(dc)) ExitProcess(73);
}
#endif

static void check_ui_fonts(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc) ExitProcess(40);
    for (UINT bold=0;bold<2;bold++) {
        LOGFONTW request={.lfHeight=14,.lfWeight=bold ? FW_BOLD : FW_NORMAL,
                          .lfCharSet=DEFAULT_CHARSET,.lfFaceName=L"Segoe UI"};
        WCHAR name[LF_FACESIZE];
        char ansi[LF_FACESIZE];
        LOGFONTW logical;
        SIZE size;
        TEXTMETRICW tm;
        HFONT font=CreateFontIndirectW(&request);
        HFONT saved=SelectObject(dc,font);
        if (!saved || !GetTextMetricsW(dc,&tm) || tm.tmWeight!=request.lfWeight ||
            !tm.tmHeight || !GetTextExtentPoint32W(dc,L"Hello",5,&size) || size.cx<=0 ||
            GetObjectW(font,sizeof(logical),&logical)!=sizeof(logical) ||
            logical.lfFaceName[0]!='S' ||
#ifdef EXECUTE_GDI_INSTALLED_FONTS
            GetTextFaceW(dc,LF_FACESIZE,name)!=9 || name[0]!='S' || name[7]!='I' || name[8] ||
#else
            GetTextFaceW(dc,LF_FACESIZE,name)!=7 || name[0]!='T' || name[5]!='a' || name[6] ||
#endif
            GetTextFaceA(dc,0,NULL)!=GetTextFaceW(dc,0,NULL) ||
            GetTextFaceA(dc,LF_FACESIZE,ansi)!=GetTextFaceW(dc,0,NULL)-1 ||
            ansi[0]!=(char)name[0] ||
            GetTextFaceA(dc,2,ansi)!=1 || ansi[1] ||
            SelectObject(dc,saved)!=font ||
            !DeleteObject(font)) ExitProcess(44+bold);
    }
    if (!DeleteDC(dc)) ExitProcess(43);
}

/* A synthetic pair of VDMX entries deliberately differs from linear
 * scaling. Replace the unused ltag directory entry in the in-memory copy
 * after registering the original test face. */
static void check_strikes(DWORD size)
{
    static const BYTE table[]={
        0,1,0,1,0,1, 1,1,1,1, 0,12, 0,2,10,11,
        0,10,0,11,255,253, 0,11,0,12,255,252
    };
    static const struct { LONG height,ascent,descent,leading; } cases[]={
        {14,11,3,4},{15,11,3,4},{-11,12,4,5}
    };
    BYTE *record=NULL;
    for (UINT i=12;i+16<=size;i+=16)
        if (font_bytes[i]=='l' && font_bytes[i+1]=='t' && font_bytes[i+2]=='a' && font_bytes[i+3]=='g') {
            record=font_bytes+i;
            break;
        }
    if (!record || size>sizeof(font_bytes)-sizeof(table)) ExitProcess(50);
    record[0]='V'; record[1]='D'; record[2]='M'; record[3]='X';
    for (UINT i=0;i<4;++i) {
        record[11-i]=(BYTE)(size>>(8*i));
        record[15-i]=(BYTE)(sizeof(table)>>(8*i));
    }
    for (UINT i=0;i<sizeof(table);++i) font_bytes[size+i]=table[i];
    DWORD count;
    HANDLE strike=AddFontMemResourceEx(font_bytes,size+sizeof(table),NULL,&count);
    HDC dc=CreateCompatibleDC(NULL);
    if (!strike || count!=1 || !dc) ExitProcess(51);
    for (UINT i=0;i<ARRAYSIZE(cases);++i) {
        LOGFONTW request={.lfHeight=cases[i].height,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
        HFONT f=CreateFontIndirectW(&request),old=SelectObject(dc,f);
        TEXTMETRICW tm;
        if (!f || !old || !GetTextMetricsW(dc,&tm) || tm.tmAscent!=cases[i].ascent ||
            tm.tmDescent!=cases[i].descent || tm.tmInternalLeading!=cases[i].leading ||
            SelectObject(dc,old)!=f || !DeleteObject(f)) ExitProcess(52+i);
    }
    if (!DeleteDC(dc) || !RemoveFontMemResourceEx(strike)) ExitProcess(55);
}

static void load_face(void)
{
    HANDLE file=CreateFileW(L"C:\\Fixture\\ExecuteMetrics.ttf",GENERIC_READ,FILE_SHARE_READ,
                            NULL,OPEN_EXISTING,0,NULL);
    DWORD bytes=0,count=0;
    LOGFONTW request={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET,
                      .lfQuality=ANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
    if (file==INVALID_HANDLE_VALUE || !ReadFile(file,font_bytes,sizeof(font_bytes),&bytes,NULL) ||
        !CloseHandle(file) || !(resource=AddFontMemResourceEx(font_bytes,bytes,NULL,&count)) ||
        count!=1 || !(face=CreateFontIndirectW(&request))) ExitProcess(1);
    check_strikes(bytes);
}

/* Cross-check the boundaries a caret would use against the actual raster
 * positions, with no host font involved. The authored font gives A, i and
 * U+D55C distinct advances. Render a run on the left and isolated glyphs
 * at the measured cumulative offsets on the right of the same DIB. */
static void measure_and_compare_run(void)
{
    enum { half=80, width=2*half, height=64, origin=2 };
    const BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,.biHeight=height,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    const WCHAR run[]=L"Ai한";
    const struct {
        LONG height;
        INT span[3], cell;
    } cases[]={{-20,{11,15,27},23},{-40,{22,29,53},46}};
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HBRUSH white=CreateSolidBrush(RGB(255,255,255));
    if (!dc || !bitmap || !bits || !white) ExitProcess(20);
    HGDIOBJ old_bitmap=SelectObject(dc,bitmap),old_brush=SelectObject(dc,white);
    if (!old_bitmap || !old_brush || !SetBkMode(dc,TRANSPARENT)) ExitProcess(21);

    for (UINT n=0;n<ARRAYSIZE(cases);n++) {
        const LOGFONTW request={.lfHeight=cases[n].height,.lfCharSet=HANGEUL_CHARSET,
                                .lfQuality=ANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
        HFONT font=CreateFontIndirectW(&request);
        HGDIOBJ old_font=font ? SelectObject(dc,font) : NULL;
        INT dx[3],fit=-1;
        SIZE extent={0};
        if (!old_font || !PatBlt(dc,0,0,width,height,PATCOPY) ||
            !GetTextExtentExPointW(dc,run,3,half-origin,&fit,dx,&extent) || fit!=3 ||
            dx[0]!=cases[n].span[0] || dx[1]!=cases[n].span[1] || dx[2]!=cases[n].span[2] ||
            extent.cx!=dx[2] || extent.cy!=cases[n].cell) ExitProcess(22+n);
        TEXTMETRICW metrics;
        POINT pos;
        if (!GetTextMetricsW(dc,&metrics) || GetTextAlign(dc)) ExitProcess(32);
        UINT align=n ? TA_BASELINE|TA_CENTER : TA_BOTTOM|TA_RIGHT|TA_UPDATECP;
        if (SetTextAlign(dc,align) || GetTextAlign(dc)!=align ||
            !MoveToEx(dc,origin+extent.cx,origin+extent.cy,NULL) ||
            !ExtTextOutW(dc,origin+extent.cx/2,origin+metrics.tmAscent,0,NULL,run,3,NULL) ||
            !GetCurrentPositionEx(dc,&pos) || pos.x!=(n ? origin+extent.cx : origin) ||
            pos.y!=origin+extent.cy || SetTextAlign(dc,0)!=align) ExitProcess(24+n);
        for (UINT g=0;g<ARRAYSIZE(dx);g++)
            if (!ExtTextOutW(dc,half+origin+(g ? dx[g-1] : 0),origin,0,NULL,run+g,1,NULL))
                ExitProcess(26+n);

        const DWORD *pixels=bits;
        UINT ink[3]={0};
        for (INT y=0;y<height;y++) for (INT x=0;x<half;x++) {
            const INT at=y*width+x;
            const DWORD left=pixels[at]&0x00ffffff;
            if (left!=(pixels[at+half]&0x00ffffff)) ExitProcess(28+n);
            if (left==0x00ffffff) continue;
            for (UINT g=0;g<ARRAYSIZE(ink);g++)
                if (x>=origin+(g ? dx[g-1] : 0) && x<origin+dx[g]) ink[g]++;
        }
        /* The same three cells via shaped indices and explicit, signed
         * advances. Compare against three independently positioned runs. */
        SCRIPT_CACHE cache=NULL;
        SCRIPT_ANALYSIS script={0};
        WORD glyphs[8],clusters[2],expected[3];
        SCRIPT_VISATTR attrs[8];
        GOFFSET offsets[8];
        INT advances[8],ng;
        ABC abc;
        if (GetGlyphIndicesW(dc,run,3,expected,0)!=3 ||
            ScriptShape(dc,&cache,run,2,8,&script,glyphs,clusters,attrs,&ng)!=S_OK ||
            ng!=2 || glyphs[0]!=expected[0] || glyphs[1]!=expected[1]) ExitProcess(52);
        if (ScriptPlace(dc,&cache,glyphs,ng,attrs,&script,advances,offsets,&abc)!=S_OK ||
            advances[0]!=dx[0] || advances[1]!=dx[1]-dx[0]) ExitProcess(53);
        if (!PatBlt(dc,0,0,width,height,PATCOPY) ||
            ScriptTextOut(dc,&cache,origin,origin,0,NULL,&script,NULL,0,glyphs,ng,
                          advances,NULL,offsets)!=S_OK ||
            ScriptFreeCache(&cache)!=S_OK || cache) ExitProcess(54);
        INT gap[2]={dx[0],dx[1]-dx[0]};
        if (!ExtTextOutW(dc,half+origin,origin,0,NULL,run,2,gap)) ExitProcess(55);
        for (INT i=0;i<width*height;i+=width)
            for (INT x=0;x<half;x++)
                if (pixels[i+x]!=pixels[i+x+half]) ExitProcess(56);

        INT spacing[6]={dx[0]+2,-3,dx[1]-dx[0]-2,3,dx[2]-dx[1],-1};
        if (!PatBlt(dc,0,0,width,height,PATCOPY) || SetTextAlign(dc,TA_UPDATECP) ||
            !MoveToEx(dc,origin,origin,NULL) ||
            !ExtTextOutW(dc,0,0,ETO_GLYPH_INDEX|ETO_PDY,NULL,expected,3,spacing) ||
            !GetCurrentPositionEx(dc,&pos) || pos.x!=origin+dx[2] || pos.y!=origin+1 ||
            SetTextAlign(dc,0)!=TA_UPDATECP ||
            !TextOutW(dc,half+origin,origin,run,1) ||
            !TextOutW(dc,half+origin+dx[0]+2,origin+3,run+1,1) ||
            !TextOutW(dc,half+origin+dx[1],origin,run+2,1)) ExitProcess(57);
        for (INT i=0;i<width*height;i+=width)
            for (INT x=0;x<half;x++)
                if (pixels[i+x]!=pixels[i+x+half]) ExitProcess(58);
        if (!ink[0] || !ink[1] || !ink[2] ||
            SelectObject(dc,old_font)!=font || !DeleteObject(font)) ExitProcess(30+n);
    }
    if (SelectObject(dc,old_brush)!=white || SelectObject(dc,old_bitmap)!=bitmap ||
        !DeleteObject(white) || !DeleteObject(bitmap) || !DeleteDC(dc)) ExitProcess(32);
}

static void render_and_check(HDC dc)
{
    SetLastError(0x4321);
    if (GetGraphicsMode(dc)!=GM_COMPATIBLE || GetLastError()!=0x4321) ExitProcess(19);
    const COLORREF background=RGB(220,230,240);
    HBRUSH brush=CreateSolidBrush(background);
    HGDIOBJ old_brush=SelectObject(dc,brush),old_font=SelectObject(dc,face);
    if (!old_brush || !old_font || !PatBlt(dc,0,0,64,48,PATCOPY) ||
        !SetBkMode(dc,TRANSPARENT) || IntersectClipRect(dc,8,0,64,48)!=SIMPLEREGION)
        ExitProcess(2);
    if (!TextOutW(dc,4,4,L"A한",2)) ExitProcess(3);
    if (GetPixel(dc,7,21)!=background) ExitProcess(13);
    if (GetPixel(dc,8,21)!=RGB(0,0,0)) ExitProcess(14);
    if (GetPixel(dc,13,21)!=background) ExitProcess(15);
    if (GetPixel(dc,25,14)!=RGB(0,0,0)) ExitProcess(16);
    BOOL antialiased=FALSE;
    for (INT y=10;y<=18;y++)
        for (INT x=9;x<=19;x++) {
            COLORREF color=GetPixel(dc,x,y);
            if (color!=background && color!=RGB(0,0,0) && color!=CLR_INVALID) antialiased=TRUE;
        }
    if (!antialiased || SelectClipRgn(dc,NULL)!=SIMPLEREGION ||
        SetBkMode(dc,OPAQUE)!=TRANSPARENT || !TextOutW(dc,36,4,L" ",1) ||
        GetPixel(dc,38,8)!=RGB(255,255,255)) ExitProcess(4);

    const COLORREF opaque=RGB(255,255,255);
    const RECT fill={49,33,63,37},letter={40,39,45,44},outside={70,70,80,80};
    RECT clip_box;
    if (SetBkMode(dc,TRANSPARENT)!=OPAQUE ||
        IntersectClipRect(dc,0,30,56,48)!=SIMPLEREGION ||
        !ExtTextOutW(dc,0,0,ETO_OPAQUE,&fill,NULL,0,NULL) ||
        GetPixel(dc,50,34)!=opaque || GetPixel(dc,56,34)!=background ||
        !ExtTextOutW(dc,36,24,ETO_CLIPPED,&outside,L"A",1,NULL) ||
        GetPixel(dc,40,41)!=background ||
        !ExtTextOutW(dc,36,24,ETO_CLIPPED|ETO_OPAQUE,&letter,L"A",1,NULL) ||
        GetPixel(dc,39,41)!=background || GetPixel(dc,40,41)!=RGB(0,0,0) ||
        GetPixel(dc,44,43)!=opaque || GetPixel(dc,45,41)!=background ||
        GetClipBox(dc,&clip_box)!=SIMPLEREGION ||
        clip_box.left!=0 || clip_box.top!=30 || clip_box.right!=56 || clip_box.bottom!=48)
        ExitProcess(17);
    INT dx[2]={INT_MAX,1};
    RECT must_not_fill={46,40,50,46};
    if (ExtTextOutW(dc,0,0,ETO_GLYPH_INDEX|ETO_OPAQUE,&must_not_fill,L"A",1,NULL) ||
        ExtTextOutW(dc,0,0,ETO_OPAQUE,&must_not_fill,L"AA",2,dx) ||
        ExtTextOutW(dc,0,0,ETO_OPAQUE,&must_not_fill,L"AZ",2,NULL) ||
        ExtTextOutW(NULL,0,0,ETO_OPAQUE,&must_not_fill,NULL,0,NULL) ||
        GetPixel(dc,48,43)!=background ||
        SelectClipRgn(dc,NULL)!=SIMPLEREGION || SetBkMode(dc,OPAQUE)!=TRANSPARENT)
        ExitProcess(18);

    if (TextOutW(dc,45,4,L"AZ",2) || GetPixel(dc,50,15)!=background ||
        GetPixel(dc,58,20)!=background ||
        SelectObject(dc,old_font)!=face || SelectObject(dc,old_brush)!=brush ||
        !DeleteObject(brush)) ExitProcess(5);
}

#ifdef EXECUTE_GDI_TEXT_WINDOW
static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_KEYDOWN && wp=='Q') {
        if (!DeleteObject(face) || !RemoveFontMemResourceEx(resource)) ExitProcess(11);
        ExitProcess(42);
    }
    if (msg!=WM_PAINT) return DefWindowProcW(hwnd,msg,wp,lp);
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    if (!dc) ExitProcess(7);
    render_and_check(dc);
    if (!EndPaint(hwnd,&paint)) ExitProcess(8);
    return 0;
}
#endif

void start(void)
{
    check_ui_fonts();
#if !defined(EXECUTE_GDI_TEXT_WINDOW) && !defined(EXECUTE_GDI_INSTALLED_FONTS)
    check_linked_text();
#endif
#ifdef EXECUTE_GDI_INSTALLED_FONTS
    ExitProcess(42);
#endif
    load_face();
    measure_and_compare_run();
#ifdef EXECUTE_GDI_TEXT_WINDOW
    WNDCLASSW cls={.lpfnWndProc=window_proc,.lpszClassName=L"ExecuteGdiFontFixture"};
    if (!RegisterClassW(&cls) || !CreateWindowExW(0,cls.lpszClassName,L"TrueType Guest",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,104,102,NULL,NULL,NULL,NULL)) ExitProcess(7);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(8);
#else
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=64,.biHeight=48,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ prior=SelectObject(dc,bitmap);
    if (!dc || !bitmap || !bits || !prior) ExitProcess(6);
    render_and_check(dc);
    const DWORD *pixels=bits;
    if ((pixels[(47-21)*64+8]&0x00ffffff) ||
        (pixels[(47-21)*64+13]&0x00ffffff)!=0xdce6f0 ||
        SelectObject(dc,prior)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(dc) ||
        !DeleteObject(face) || !RemoveFontMemResourceEx(resource)) ExitProcess(9);
    ExitProcess(42);
#endif
}
