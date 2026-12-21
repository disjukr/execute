/* Exercise the installed font catalog through both Windows ABIs. */
#include <windows.h>
#include "user32-conversion-probe.h"

static BOOL same(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { a++; b++; }
    return *a==*b;
}

static INT CALLBACK check(const LOGFONTW *lf,const TEXTMETRICW *tm,DWORD type,LPARAM data)
{
    UINT *seen=(UINT *)data;
    const NEWTEXTMETRICEXW *ext=(const NEWTEXTMETRICEXW *)tm;
    UINT bit=lf->lfCharSet==ANSI_CHARSET ? 1 : lf->lfCharSet==HANGEUL_CHARSET ? 2 : 0;
    if (!bit || (*seen&bit) || type!=TRUETYPE_FONTTYPE || !same(lf->lfFaceName,L"테스트 Sans") ||
        lf->lfCharSet!=tm->tmCharSet || ext->ntmTm.ntmSizeEM!=1000 || tm->tmAscent!=29 ||
        ext->ntmTm.ntmCellHeight!=1150 || !(ext->ntmFontSig.fsCsb[0]&(1<<19))) ExitProcess(191);
    *seen|=bit;
    return 7;
}

static void check_gdi(void)
{
    LOGFONTW check_font;
    HFONT font=CreateFontW(-23,7,90,90,FW_BOLD,TRUE,TRUE,FALSE,HANGEUL_CHARSET,OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"테스트 Sans");
    if (!font || GetObjectW(font,sizeof(check_font),&check_font)!=sizeof(check_font) ||
        check_font.lfHeight!=-23 || check_font.lfWidth!=7 || check_font.lfEscapement!=90 ||
        check_font.lfWeight!=FW_BOLD || !check_font.lfItalic || !check_font.lfUnderline ||
        check_font.lfCharSet!=HANGEUL_CHARSET || !same(check_font.lfFaceName,L"테스트 Sans") ||
        !DeleteObject(font)) ExitProcess(201);
    font=CreateFontA(14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,ANSI_CHARSET,0,0,0,0,"Example");
    if (!font || GetObjectW(font,sizeof(check_font),&check_font)!=sizeof(check_font) ||
        check_font.lfHeight!=14 || !same(check_font.lfFaceName,L"Example") || !DeleteObject(font)) ExitProcess(202);
    HDC dc=CreateCompatibleDC(0);
    UINT seen=0;
    if (!dc || EnumFontFamiliesExW(dc,NULL,check,(LPARAM)&seen,0)!=7 || seen!=3) ExitProcess(192);
    LOGFONTW lf={.lfHeight=-24,.lfFaceName=L"테스트 sans",.lfCharSet=HANGEUL_CHARSET};
    seen=0;
    if (EnumFontFamiliesExW(dc,&lf,check,(LPARAM)&seen,0)!=7 || seen!=2) ExitProcess(193);
    font=CreateFontIndirectW(&lf);
    HGDIOBJ old=SelectObject(dc,font);
    BYTE head[54];
    if (!font || !old || GetFontData(dc,0x64616568,0,head,sizeof(head))!=sizeof(head) ||
        head[18]!=3 || head[19]!=232) ExitProcess(194);
    WORD indices[2];
    INT widths[2];
    ABC abc[2];
    if (GetGlyphIndicesW(dc,L"AB",2,indices,0)!=2 || !GetCharWidthI(dc,0,2,indices,widths) ||
        !GetCharABCWidthsI(dc,0,2,indices,abc) || !widths[0] ||
        abc[0].abcA+(INT)abc[0].abcB+abc[0].abcC!=widths[0]) ExitProcess(203);
    INT modern[3],compat[4]={0,0,0,0x12345678};
    if (!GetCharWidth32W(dc,'A','C',modern) || !GetCharWidthW(dc,'A','C',compat) ||
        compat[0]!=modern[0] || compat[1]!=modern[1] || compat[2]!=modern[2] ||
        compat[3]!=0x12345678 || GetCharWidthW(dc,'C','A',compat)) ExitProcess(208);
    SIZE extent,legacy;
    if (!GetTextExtentPoint32W(dc,L"AB",2,&extent) || extent.cx<=0 || extent.cy<=0 ||
        !GetTextExtentPointW(dc,L"AB",2,&legacy) || legacy.cx!=extent.cx || legacy.cy!=extent.cy ||
        !GetTextExtentPointA(dc,"AB",2,&legacy) || legacy.cx!=extent.cx || legacy.cy!=extent.cy ||
        GetTextExtentPointW(dc,L"AB",-1,&legacy)) ExitProcess(206);
    struct { OUTLINETEXTMETRICW metrics; WCHAR strings[512]; } outline;
    OUTLINETEXTMETRICW *m=&outline.metrics;
    UINT size=GetOutlineTextMetricsW(dc,0,NULL);
    if (size<sizeof(*m) || size>sizeof(outline) || GetOutlineTextMetricsW(dc,size,m)!=size ||
        m->otmSize!=size || m->otmEMSquare!=1000 || (UINT_PTR)m->otmpFamilyName!=sizeof(*m) ||
        (UINT_PTR)m->otmpFullName>=size ||
        !same((WCHAR *)((BYTE *)m+(UINT_PTR)m->otmpFamilyName),L"테스트 Sans")) ExitProcess(204);
    DWORD short_info[2]={0,0x12345678};
    if (GetOutlineTextMetricsW(dc,4,(void *)short_info)!=4 || short_info[0]!=4 ||
        short_info[1]!=0x12345678) ExitProcess(205);
    SelectObject(dc,old);
    DeleteObject(font);
    DeleteDC(dc);
}

static void check_palette(HPALETTE halftone)
{
    HDC dc=CreateCompatibleDC(NULL);
    HPALETTE stock=GetStockObject(DEFAULT_PALETTE);
    PALETTEENTRY entries[2]={{0},{1,2,3,4}};
    WORD count=0;
    if (!dc || !stock || !halftone || GetObjectType(halftone)!=OBJ_PAL ||
        GetCurrentObject(dc,OBJ_PAL)!=stock || GetPaletteEntries(stock,0,0,NULL)!=20 ||
        GetObjectW(halftone,sizeof(count),&count)!=sizeof(count) || count!=256 ||
        GetPaletteEntries(halftone,255,2,entries)!=1 || entries[0].peRed!=255 ||
        entries[0].peBlue!=255 || entries[0].peGreen!=255 || entries[1].peRed!=1 ||
        GetPaletteEntries(halftone,~0u,2,entries)) ExitProcess(213);
    LOGPALETTE src={0x300,1,{{10,20,30,0}}};
    HPALETTE custom=CreatePalette(&src);
    src.palPalEntry[0].peGreen=0;
    if (!custom || GetPaletteEntries(custom,0,~0u,entries)!=1 || entries[0].peGreen!=20 ||
        SelectPalette(dc,halftone,FALSE)!=stock || !SaveDC(dc) ||
        SelectPalette(dc,custom,TRUE)!=halftone || SelectPalette(dc,NULL,TRUE) ||
        GetCurrentObject(dc,OBJ_PAL)!=custom || RealizePalette(dc)) ExitProcess(214);
    if (!DeleteObject(halftone) || !RestoreDC(dc,-1) || GetCurrentObject(dc,OBJ_PAL)!=halftone ||
        GetPaletteEntries(halftone,0,0,NULL)!=256 || SelectPalette(dc,stock,TRUE)!=halftone ||
        GetPaletteEntries(halftone,0,0,NULL) || !DeleteObject(custom) || !DeleteDC(dc)) ExitProcess(215);
}

#define LOAD(name,...) int (WINAPI *name)(__VA_ARGS__)=(void *)GetProcAddress(dll,#name); if (!name) ExitProcess(196)
static void check_path_regions(HMODULE dll,void *graphics)
{
    LOAD(GdipCreatePath,int,void **);
    LOAD(GdipDeletePath,void *);
    LOAD(GdipAddPathRectangle,void *,float,float,float,float);
    LOAD(GdipCreateRegionPath,void *,void **);
    LOAD(GdipGetRegionBounds,void *,void *,float *);
    LOAD(GdipGetRegionHRgn,void *,void *,HRGN *);
    LOAD(GdipIsInfiniteRegion,void *,void *,BOOL *);
    LOAD(GdipCloneRegion,void *,void **);
    LOAD(GdipDeleteRegion,void *);
    LOAD(GdipSetClipPath,void *,void *,int);
    LOAD(GdipGetClipBoundsI,void *,int *);
    LOAD(GdipResetClip,void *);
    LOAD(GdipCreateMatrix2,float,float,float,float,float,float,void **);
    LOAD(GdipDeleteMatrix,void *);
    LOAD(GdipSetWorldTransform,void *,void *);
    LOAD(GdipResetWorldTransform,void *);
    HRGN handle;
    RECT r;
    void *path,*region,*copy,*matrix;
    BOOL infinite;
    if (GdipCreateRegionPath(NULL,&region)!=2 || GdipCreatePath(0,&path) ||
        GdipCreateRegionPath(path,NULL)!=2 || GdipCreateRegionPath(path,&region) ||
        GdipIsInfiniteRegion(region,graphics,&infinite) || infinite ||
        GdipGetRegionHRgn(region,NULL,&handle) || !handle || GetRgnBox(handle,&r)!=NULLREGION ||
        !DeleteObject(handle) || GdipDeleteRegion(region) || GdipDeletePath(path)) ExitProcess(230);
    for (int fill=0;fill<2;fill++) {
        int clip[4];
        if (GdipCreatePath(fill,&path) || GdipAddPathRectangle(path,1,2,11,12) ||
            GdipAddPathRectangle(path,4,5,5,6) || GdipCreateRegionPath(path,&region) ||
            GdipSetClipPath(graphics,path,0) || GdipDeletePath(path) ||
            GdipGetClipBoundsI(graphics,clip) || clip[0]!=1 || clip[1]!=2 || clip[2]!=11 || clip[3]!=12 ||
            GdipResetClip(graphics) || GdipCloneRegion(region,&copy) || GdipDeleteRegion(region) ||
            GdipGetRegionHRgn(copy,NULL,&handle) || GdipDeleteRegion(copy) ||
            !PtInRegion(handle,1,2) || !!PtInRegion(handle,5,7)!=fill ||
            PtInRegion(handle,12,14) || !DeleteObject(handle)) ExitProcess(231);
    }
    float bounds[4];
    if (GdipCreatePath(0,&path) || GdipAddPathRectangle(path,1.25f,2.25f,11,12) ||
        GdipCreateRegionPath(path,&region) || GdipDeletePath(path) ||
        GdipGetRegionBounds(region,graphics,bounds) || bounds[0]!=1.25f || bounds[1]!=2.25f ||
        bounds[2]!=11 || bounds[3]!=12 || GdipGetRegionHRgn(region,NULL,&handle) ||
        GetRgnBox(handle,&r)!=SIMPLEREGION || r.left!=2 || r.top!=3 || r.right!=13 || r.bottom!=15 ||
        !DeleteObject(handle)) ExitProcess(232);
    if (GdipCreateMatrix2(4,0,0,4,2,3,&matrix) || GdipSetWorldTransform(graphics,matrix) ||
        GdipDeleteMatrix(matrix) || GdipGetRegionHRgn(region,graphics,&handle) ||
        GdipDeleteRegion(region) || GdipResetWorldTransform(graphics) ||
        GetRgnBox(handle,&r)!=SIMPLEREGION || r.left!=7 || r.top!=12 || r.right!=51 || r.bottom!=60 ||
        !DeleteObject(handle)) ExitProcess(233);
}

static void check_plus(void)
{
    HMODULE dll=LoadLibraryW(L"gdiplus.dll");
    if (!dll) ExitProcess(195);
    struct input { UINT version; void *callback; BOOL background,codecs; } input={1};
    LOAD(GdiplusStartup,ULONG_PTR *,struct input *,void *);
    LOAD(GdipNewInstalledFontCollection,void **);
    LOAD(GdipGetFontCollectionFamilyCount,void *,int *);
    LOAD(GdipGetFontCollectionFamilyList,void *,int,void **,int *);
    LOAD(GdipGetFamilyName,void *,WCHAR *,LANGID);
    LOAD(GdipCreateFontFamilyFromName,const WCHAR *,void *,void **);
    LOAD(GdipGetGenericFontFamilyMonospace,void **);
    LOAD(GdipGetGenericFontFamilySansSerif,void **);
    LOAD(GdipGetGenericFontFamilySerif,void **);
    LOAD(GdipDeleteFontFamily,void *);
    LOAD(GdipGetEmHeight,void *,int,UINT16 *);
    LOAD(GdipGetLineSpacing,void *,int,UINT16 *);
    LOAD(GdipCreateFont,void *,float,int,int,void **);
    LOAD(GdipGetLogFontW,void *,void *,LOGFONTW *);
    LOAD(GdipGetLogFontA,void *,void *,LOGFONTA *);
    LOAD(GdipCreateMatrix2,float,float,float,float,float,float,void **);
    LOAD(GdipIsMatrixIdentity,void *,BOOL *);
    LOAD(GdipSetWorldTransform,void *,void *);
    LOAD(GdipResetWorldTransform,void *);
    LOAD(GdipDeleteMatrix,void *);
    LOAD(GdipGetFontHeight,void *,void *,float *);
    LOAD(GdipGetFontHeightGivenDPI,void *,float,float *);
    LOAD(GdipDeleteFont,void *);
    LOAD(GdipIsStyleAvailable,void *,int,BOOL *);
    LOAD(GdipCreateFromHDC,HDC,void **);
    LOAD(GdipCreateFromHWND,HWND,void **);
    LOAD(GdipCreateFromHWNDICM,HWND,void **);
    LOAD(GdipGetDC,void *,HDC *);
    LOAD(GdipReleaseDC,void *,HDC);
    LOAD(GdipGetDpiX,void *,float *);
    LOAD(GdipGetDpiY,void *,float *);
    LOAD(GdipGetPageUnit,void *,int *);
    LOAD(GdipGetPageScale,void *,float *);
    LOAD(GdipSetPageScale,void *,float);
    LOAD(GdipSetPageUnit,void *,int);
    LOAD(GdipSetInterpolationMode,void *,int);
    LOAD(GdipGetInterpolationMode,void *,int *);
    LOAD(GdipSetSmoothingMode,void *,int);
    LOAD(GdipGetSmoothingMode,void *,int *);
    LOAD(GdipSetRenderingOrigin,void *,int,int);
    LOAD(GdipGetRenderingOrigin,void *,int *,int *);
    LOAD(GdipDrawString,void *,const WCHAR *,int,void *,const float *,void *,void *);
    LOAD(GdipCreateSolidFill,DWORD,void **);
    LOAD(GdipSetSolidFillColor,void *,DWORD);
    LOAD(GdipGetSolidFillColor,void *,DWORD *);
    LOAD(GdipDeleteBrush,void *);
    LOAD(GdipCreatePen1,DWORD,float,int,void **);
    LOAD(GdipCreatePen2,void *,float,int,void **);
    LOAD(GdipGetPenColor,void *,DWORD *);
    LOAD(GdipSetPenColor,void *,DWORD);
    LOAD(GdipGetPenWidth,void *,float *);
    LOAD(GdipSetPenWidth,void *,float);
    LOAD(GdipDeletePen,void *);
    LOAD(GdipSetTextRenderingHint,void *,int);
    LOAD(GdipGetTextRenderingHint,void *,int *);
    LOAD(GdipCreateRegion,void **);
    LOAD(GdipDeleteRegion,void *);
    LOAD(GdipIsInfiniteRegion,void *,void *,BOOL *);
    LOAD(GdipIsEmptyRegion,void *,void *,BOOL *);
    LOAD(GdipGetRegionBoundsI,void *,void *,INT *);
    LOAD(GdipGetClip,void *,void *);
    LOAD(GdipGetClipBoundsI,void *,INT *);
    LOAD(GdipSetClipRectI,void *,INT,INT,INT,INT,int);
    LOAD(GdipResetClip,void *);
    LOAD(GdipSaveGraphics,void *,UINT *);
    LOAD(GdipRestoreGraphics,void *,UINT);
    LOAD(GdipBeginContainer2,void *,UINT *);
    LOAD(GdipEndContainer,void *,UINT);
    LOAD(GdipCreateStringFormat,int,LANGID,void **);
    LOAD(GdipCloneStringFormat,void *,void **);
    LOAD(GdipDeleteStringFormat,void *);
    LOAD(GdipSetStringFormatAlign,void *,int);
    LOAD(GdipGetStringFormatAlign,void *,int *);
    LOAD(GdipSetStringFormatLineAlign,void *,int);
    LOAD(GdipGetStringFormatLineAlign,void *,int *);
    LOAD(GdipSetStringFormatHotkeyPrefix,void *,int);
    LOAD(GdipGetStringFormatHotkeyPrefix,void *,int *);
    LOAD(GdipSetStringFormatTrimming,void *,int);
    LOAD(GdipGetStringFormatTrimming,void *,int *);
    LOAD(GdipDeleteGraphics,void *);
#undef LOAD
    void (WINAPI *shutdown)(ULONG_PTR)=(void *)GetProcAddress(dll,"GdiplusShutdown");
    HPALETTE (WINAPI *halftone)(void)=(void *)GetProcAddress(dll,"GdipCreateHalftonePalette");
    ULONG_PTR token;
    void *collection,*again,*list[2],*family=NULL;
    WCHAR name[LF_FACESIZE];
    int n=0;
    UINT16 em=0;
    BOOL style=FALSE;
    if (!shutdown || GdiplusStartup(&token,&input,NULL)) ExitProcess(197);
    if (!halftone) ExitProcess(216);
    check_palette(halftone());
    int (WINAPI *generic[])(void **)={GdipGetGenericFontFamilyMonospace,
        GdipGetGenericFontFamilySansSerif,GdipGetGenericFontFamilySerif};
    const WCHAR *names[]={L"Courier New",L"Microsoft Sans Serif",L"Times New Roman"};
    for (int i=0;i<3;++i) {
        if (generic[i](NULL)!=2 || generic[i](&family) ||
            GdipGetFamilyName(family,name,0) || !same(name,names[i]) ||
            GdipGetEmHeight(family,0,&em) || !em || GdipDeleteFontFamily(family)) ExitProcess(229);
    }
    /* A name lookup can precede enumeration. Height uses the face's design
     * units and the requested DPI, including after the family is released. */
    void *font;
    UINT16 spacing;
    float height;
    if (GdipCreateFontFamilyFromName(L"테스트 Sans",NULL,&family) ||
        GdipGetEmHeight(family,0,&em) || em!=1000 ||
        GdipGetLineSpacing(family,0,&spacing) || spacing<1150 ||
        GdipCreateFont(family,12,0,3,&font) || GdipDeleteFontFamily(family) ||
        GdipGetFontHeightGivenDPI(font,144,&height) ||
        !(height>spacing*0.024f-0.01f && height<spacing*0.024f+0.01f)) ExitProcess(201);
    if (GdipNewInstalledFontCollection(&collection) ||
        GdipNewInstalledFontCollection(&again) || again!=collection ||
        GdipGetFontCollectionFamilyCount(collection,&n) || n!=1) ExitProcess(197);
    if (GdipGetFontCollectionFamilyList(collection,-1,list,&n)!=2 ||
        GdipGetFontCollectionFamilyList(collection,2,list,&n) || n!=1 || list[1] ||
        GdipGetFamilyName(list[0],name,0) || !same(name,L"테스트 Sans")) ExitProcess(198);
    if (GdipCreateFontFamilyFromName(L"Absent",collection,&family)!=14 ||
        GdipCreateFontFamilyFromName(L"테스트 sans",collection,&family) ||
        GdipGetEmHeight(family,0,&em) || em!=1000 ||
        GdipIsStyleAvailable(family,0,&style) || !style ||
        GdipIsStyleAvailable(family,1,&style) || style ||
        GdipDeleteFontFamily(family)) ExitProcess(199);
    HDC dc=CreateCompatibleDC(NULL);
    void *graphics;
    float dx,dy,scale;
    int unit,hint;
    if (!dc || GdipCreateFromHDC(dc,&graphics) || GdipGetDpiX(graphics,&dx) ||
        GdipGetDpiY(graphics,&dy) || dx!=GetDeviceCaps(dc,LOGPIXELSX) || dy!=GetDeviceCaps(dc,LOGPIXELSY) ||
        GdipGetPageUnit(graphics,&unit) || unit!=1 || GdipGetPageScale(graphics,&scale) || scale!=1 ||
        GdipSetTextRenderingHint(graphics,4) || GdipGetTextRenderingHint(graphics,&hint) || hint!=4 ||
        GdipGetFontHeight(font,graphics,&height) ||
        !(height>spacing*0.016f-0.01f && height<spacing*0.016f+0.01f)) ExitProcess(200);
    LOGFONTW lf;
    LOGFONTA ansi;
    void *matrix;
    if (GdipGetLogFontW(font,NULL,&lf)!=2 || GdipGetLogFontW(font,graphics,NULL)!=2 ||
        GdipGetLogFontW(font,graphics,&lf) || !same(lf.lfFaceName,L"테스트 Sans") ||
        lf.lfHeight!=-16 || lf.lfWeight!=FW_REGULAR || lf.lfEscapement ||
        GdipGetLogFontA(font,graphics,&ansi) || ansi.lfHeight!=-16 || !ansi.lfFaceName[0])
        ExitProcess(211);
    BOOL identity;
    if (GdipCreateMatrix2(0,1,-2,0,10,20,&matrix) || GdipIsMatrixIdentity(matrix,&identity) ||
        identity || GdipSetWorldTransform(graphics,matrix) ||
        GdipDeleteMatrix(matrix) || GdipGetLogFontW(font,graphics,&lf) ||
        lf.lfHeight!=-32 || lf.lfEscapement!=2700 || lf.lfOrientation!=2700 ||
        GdipResetWorldTransform(graphics)) ExitProcess(212);
    void *clip;
    UINT saved,nested;
    INT bounds[4];
    BOOL infinite,empty;
    if (GdipCreateRegion(&clip) || GdipGetClip(graphics,clip) ||
        GdipIsInfiniteRegion(clip,graphics,&infinite) || !infinite ||
        GdipSetClipRectI(graphics,2,3,14,16,0) || GdipSaveGraphics(graphics,&saved) || !saved ||
        GdipGetClip(graphics,clip) || GdipIsEmptyRegion(clip,graphics,&empty) || empty ||
        GdipResetClip(graphics) || GdipGetRegionBoundsI(clip,graphics,bounds) ||
        bounds[0]!=2 || bounds[1]!=3 || bounds[2]!=14 || bounds[3]!=16) ExitProcess(217);
    if (GdipBeginContainer2(graphics,&nested) || nested==saved ||
        GdipSetTextRenderingHint(graphics,2) || GdipSetClipRectI(graphics,0,0,4,2,0) ||
        GdipRestoreGraphics(graphics,saved) || GdipGetTextRenderingHint(graphics,&hint) || hint!=4 ||
        GdipEndContainer(graphics,nested) || GdipGetClipBoundsI(graphics,bounds) ||
        bounds[0]!=2 || bounds[1]!=3 || bounds[2]!=14 || bounds[3]!=16 ||
        GdipDeleteRegion(clip) || GdipResetClip(graphics)) ExitProcess(218);
    check_path_regions(dll,graphics);
    void *format,*clone;
    int attr;
    if (GdipCreateStringFormat(0,0,&format) || GdipSetStringFormatTrimming(format,3) ||
        GdipSetStringFormatAlign(format,1) || GdipSetStringFormatLineAlign(format,2) ||
        GdipSetStringFormatHotkeyPrefix(format,1) || GdipCloneStringFormat(format,&clone) ||
        GdipSetStringFormatTrimming(format,0) || GdipDeleteStringFormat(format) ||
        GdipGetStringFormatTrimming(clone,&attr) || attr!=3 ||
        GdipGetStringFormatAlign(clone,&attr) || attr!=1 ||
        GdipGetStringFormatLineAlign(clone,&attr) || attr!=2 ||
        GdipGetStringFormatHotkeyPrefix(clone,&attr) || attr!=1 ||
        GdipDeleteStringFormat(clone)) ExitProcess(219);
    int mode,x,y;
    void *solid,*pen;
    DWORD color;
    if (GdipSetPageUnit(graphics,0)!=2 || GdipSetPageScale(graphics,0)!=2 ||
        GdipSetPageUnit(graphics,2) || GdipSetPageScale(graphics,1.5f) ||
        GdipGetPageUnit(graphics,&unit) || unit!=2 || GdipGetPageScale(graphics,&scale) || scale!=1.5f ||
        GdipSetInterpolationMode(graphics,-1)!=2 || GdipSetInterpolationMode(graphics,2) ||
        GdipGetInterpolationMode(graphics,&mode) || mode!=7 ||
        GdipSetSmoothingMode(graphics,4) || GdipGetSmoothingMode(graphics,&mode) || mode!=4 ||
        GdipSetRenderingOrigin(graphics,-2,12) || GdipGetRenderingOrigin(graphics,&x,&y) || x!=-2 || y!=12 ||
        GdipCreateSolidFill(0,&solid) || GdipSetSolidFillColor(solid,0x7f123456) ||
        GdipGetSolidFillColor(solid,&color) || color!=0x7f123456 ||
        GdipCreatePen2(solid,1.5f,2,&pen) || GdipDeleteBrush(solid) ||
        GdipGetPenColor(pen,&color) || color!=0x7f123456 ||
        GdipGetPenWidth(pen,&scale) || scale!=1.5f || GdipDeletePen(pen) ||
        GdipCreatePen1(0xff302010,1,0,&pen) || GdipSetPenColor(pen,0xff184260) ||
        GdipGetPenColor(pen,&color) || color!=0xff184260 ||
        GdipSetPenWidth(pen,2) || GdipGetPenWidth(pen,&scale) || scale!=2 || GdipDeletePen(pen) ||
        GdipDeleteFont(font) || GdipDeleteGraphics(graphics) || !DeleteDC(dc)) ExitProcess(207);
    /* An ordinary window has an RGBA backing, not a selected BGRA bitmap.
     * Drawing a red string must light the red channel of at least one pixel. */
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"Text surface"};
    if (!RegisterClassW(&cls)) ExitProcess(220);
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"DrawString",WS_POPUP,
        0,0,96,32,NULL,NULL,NULL,NULL);
    const float box[]={0,0,96,32};
    if (!window || !(dc=GetDC(window)) || !PatBlt(dc,0,0,96,32,BLACKNESS) ||
        GdipCreateFromHDC(dc,&graphics) || GdipCreateFontFamilyFromName(L"Arial",NULL,&family) ||
        GdipCreateFont(family,16,0,2,&font) || GdipDeleteFontFamily(family) ||
        GdipCreateSolidFill(0xffff0000,&solid) ||
        GdipDrawString(graphics,L"Submit",-1,font,box,NULL,solid)) ExitProcess(221);
    BOOL red=FALSE;
    for (int y=0;y<32 && !red;y++) for (int x=0;x<96;x++) {
        COLORREF pixel=GetPixel(dc,x,y);
        if (GetRValue(pixel)>64 && !GetBValue(pixel) && !GetGValue(pixel)) { red=TRUE; break; }
    }
    if (!red || GdipDeleteBrush(solid) || GdipDeleteFont(font) || GdipDeleteGraphics(graphics) ||
        !ReleaseDC(window,dc) || !DestroyWindow(window)) ExitProcess(222);
    /* HWND graphics borrow a DC for each pass. Both screen constructors
     * must release that DC even when another acquisition follows. */
    for (int icm=0;icm<2;icm++) {
        if ((icm ? GdipCreateFromHWNDICM : GdipCreateFromHWND)(NULL,&graphics) ||
            GdipGetDpiX(graphics,&dx) || dx<=0) ExitProcess(208);
        for (int pass=0;pass<2;pass++) {
            HDC other=NULL;
            if (GdipGetDC(graphics,&dc) || !dc || dx!=GetDeviceCaps(dc,LOGPIXELSX) ||
                GdipGetDC(graphics,&other)!=4 || GdipDeleteGraphics(graphics)!=4 ||
                GdipReleaseDC(graphics,dc) || GdipReleaseDC(graphics,dc)!=2)
                ExitProcess(209);
        }
        if (GdipDeleteGraphics(graphics)) ExitProcess(210);
    }
    /* The fixture's GDI catalog contains only 테스트 Sans. A face resolved by
     * the browser must also have nonzero metrics, even without a guest HDC. */
    if (GdipCreateFontFamilyFromName(L"Arial",NULL,&family) ||
        GdipCreateFont(family,16,0,2,&font) || GdipDeleteFontFamily(family) ||
        GdipGetFontHeight(font,NULL,&height) || !(height>0 && height<64) ||
        GdipDeleteFont(font)) ExitProcess(202);
    shutdown(token);
    FreeLibrary(dll);
}

void start(void)
{
    if (!IsCharAlphaW(L'한') || IsCharAlphaW(L'5') || !IsCharAlphaNumericW(L'５') ||
        !IsCharLowerW(L'é') || IsCharLowerW(L'É') || !IsCharUpperW(L'Ж') ||
        IsCharUpperW(L'ж')) ExitProcess(223);
    check_user32_conversion();
    check_gdi();
    check_plus();
    ExitProcess(42);
}
