/* Source-only acceptance probe for the actual full-Wine GDI PE plane.
 * All font/raster operations are Win32 imports; there is no compact adapter. */
#include <windows.h>
#include <stddef.h>
#ifndef FONT_STAGE
#define FONT_STAGE 3
#endif

static BYTE provided[4096],saved[4096],reported[4096];
static const WCHAR family[]=L"테스트 Sans";
static const WCHAR sample[]=L"A한\u0378";
static DWORD provided_size;

static void require(BOOL condition,DWORD error)
{
    if (!condition) ExitProcess(error);
}
static void input(void)
{
    HANDLE file=CreateFileW(L"C:\\Fixture\\ExecuteMetrics.ttf",GENERIC_READ,FILE_SHARE_READ,
                            NULL,OPEN_EXISTING,0,NULL);
    require(file!=INVALID_HANDLE_VALUE && ReadFile(file,provided,sizeof(provided),&provided_size,NULL) &&
            provided_size>100 && provided_size<sizeof(provided) && CloseHandle(file),1);
    for (DWORD i=0;i<provided_size;i++) saved[i]=provided[i];
}

#if FONT_STAGE>=2
static BOOL selected_immutable_bytes(HDC dc)
{
    if (GetFontData(dc,0,0,NULL,0)!=provided_size ||
        GetFontData(dc,0,0,reported,provided_size)!=provided_size) return FALSE;
    for (DWORD i=0;i<provided_size;i++) if (reported[i]!=saved[i]) return FALSE;
    return TRUE;
}
static INT64 fixed(FIXED value)
{
    require(value.value>=-64 && value.value<64,20);
    return (INT64)value.value*65536+value.fract;
}
static INT64 determinant(POINTFX previous,POINTFX next)
{
    return fixed(previous.x)*fixed(next.y)-fixed(next.x)*fixed(previous.y);
}
static void verify_outline(HDC dc)
{
    WORD glyphs[3]={0};
    require(GetGlyphIndicesW(dc,sample,3,glyphs,GGI_MARK_NONEXISTING_GLYPHS)==3 &&
            glyphs[0]==2 && glyphs[1]==4 && glyphs[2]==0xffff,21);
    MAT2 transform={.eM11={.value=1},.eM22={.value=1}};
    GLYPHMETRICS a={0},han={0};
    require(GetGlyphOutlineW(dc,glyphs[0],GGO_METRICS|GGO_GLYPH_INDEX,
                              &a,0,NULL,&transform)!=GDI_ERROR &&
            GetGlyphOutlineW(dc,glyphs[1],GGO_METRICS|GGO_GLYPH_INDEX,
                              &han,0,NULL,&transform)!=GDI_ERROR &&
            a.gmCellIncX>0 && han.gmCellIncX>a.gmCellIncX &&
            a.gmBlackBoxX>0 && a.gmBlackBoxY>0,22);
    SIZE extent={0};
    require(GetTextExtentPoint32W(dc,sample,2,&extent) &&
            extent.cx==(LONG)a.gmCellIncX+han.gmCellIncX,23);

    const UINT format=GGO_NATIVE|GGO_GLYPH_INDEX|GGO_UNHINTED;
    union {DWORD align;BYTE bytes[2048];} outline;
    DWORD needed=GetGlyphOutlineW(dc,glyphs[0],format,&a,0,NULL,&transform);
    require(needed>2*sizeof(TTPOLYGONHEADER) && needed<=sizeof(outline.bytes),24);
    require(GetGlyphOutlineW(dc,glyphs[0],format,&a,needed,outline.bytes,&transform)==needed,25);
    DWORD cursor=0;
    UINT contours=0,curves=0;
    INT64 signed_area[2]={0};
    while (cursor<needed) {
        require(contours<2 && needed-cursor>=sizeof(TTPOLYGONHEADER),26);
        const TTPOLYGONHEADER *header=(const TTPOLYGONHEADER *)(outline.bytes+cursor);
        require(header->dwType==TT_POLYGON_TYPE && header->cb>sizeof(*header) &&
                header->cb<=needed-cursor && !(header->cb%sizeof(DWORD)),27);
        const DWORD end=cursor+header->cb;
        POINTFX last=header->pfxStart;
        cursor+=sizeof(*header);
        while (cursor<end) {
            const DWORD prefix=offsetof(TTPOLYCURVE,apfx);
            require(end-cursor>=prefix,28);
            const TTPOLYCURVE *curve=(const TTPOLYCURVE *)(outline.bytes+cursor);
            require(curve->cpfx && curve->cpfx<=(end-cursor-prefix)/sizeof(POINTFX),29);
            require(curve->wType==TT_PRIM_LINE ||
                    (curve->wType==TT_PRIM_QSPLINE && curve->cpfx>=2),30);
            curves+=curve->wType==TT_PRIM_QSPLINE;
            /* The authored contours are strictly convex in the control
             * polygon; its winding sign is the curve's winding sign. */
            for (WORD i=0;i<curve->cpfx;i++) {
                signed_area[contours]+=determinant(last,curve->apfx[i]);
                last=curve->apfx[i];
            }
            cursor+=prefix+curve->cpfx*sizeof(POINTFX);
        }
        signed_area[contours]+=determinant(last,header->pfxStart);
        contours++;
    }
    require(cursor==needed && contours==2 && curves>=2 && signed_area[0] && signed_area[1] &&
            ((signed_area[0]<0)!=(signed_area[1]<0)),31);
}
#endif

#if FONT_STAGE>=3
static void verify_raster(HDC dc,const TEXTMETRICW *metrics)
{
    const INT width=64,height=48,x_origin=4,y_origin=5;
    const DWORD base=0x00dce6f0;
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(info.bmiHeader),.biWidth=width,.biHeight=-height,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB
    }};
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    require(bitmap && bits,35);
    HGDIOBJ previous=SelectObject(dc,bitmap);
    require(previous && SetBkMode(dc,TRANSPARENT)==OPAQUE,36);
    DWORD *pixels=bits;
    for (INT i=0;i<width*height;i++) pixels[i]=base;
    require(TextOutW(dc,x_origin,y_origin,sample,2),37);
    const INT middle=y_origin+metrics->tmAscent-11;
    require(middle>y_origin && middle<height-1,38);

    /* Test real display-independent pixels. Do not depend on one FreeType
     * version's exact edge/AA choices; prove ink in both glyphs, a hole
     * in the first glyph, and untouched sentinel pixels outside the run. */
    UINT latin=0,korean=0;
    for (INT y=0;y<height;y++)
        for (INT x=x_origin;x<width-1;x++) {
            DWORD actual=pixels[y*width+x]&0xffffff;
            if (actual!=base) {
                if (x<x_origin+17) latin++;
                else korean++;
            }
        }
    require(latin>20 && korean>20 && (pixels[middle*width+x_origin+9]&0xffffff)==base &&
            (pixels[0]&0xffffff)==base && (pixels[width*height-1]&0xffffff)==base,39);
    require(SelectObject(dc,previous)==bitmap && DeleteObject(bitmap),40);
}
#endif

void start(void)
{
    input();
    DWORD rejected=0x13579bdf;
    require(!AddFontMemResourceEx(provided,12,NULL,&rejected) && rejected==0x13579bdf,2);
    DWORD count=0;
    HANDLE resource=AddFontMemResourceEx(provided,provided_size,NULL,&count);
    require(resource && count,3);
    /* Provider must not accidentally retain the caller's mutable buffer. */
    for (DWORD i=0;i<provided_size;i++) provided[i]=0;

    HDC dc=CreateCompatibleDC(NULL);
    LOGFONTW log={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET,
                  .lfQuality=NONANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&log);
    require(dc && font,4);
    HGDIOBJ previous=SelectObject(dc,font);
    TEXTMETRICW metrics;
    require(previous && GetTextMetricsW(dc,&metrics) && metrics.tmHeight>=35 &&
            metrics.tmHeight<=38 && metrics.tmAscent>=27 && metrics.tmAscent<=30 &&
            metrics.tmWeight==400 && metrics.tmCharSet==HANGEUL_CHARSET,5);
#if FONT_STAGE>=2
    WCHAR actual[LF_FACESIZE];
    require(GetTextFaceW(dc,LF_FACESIZE,actual)>0,6);
    for (UINT i=0;i<sizeof(family)/sizeof(*family);i++) require(actual[i]==family[i],7);
    require(selected_immutable_bytes(dc),8);
    verify_outline(dc);
#endif
#if FONT_STAGE>=3
    verify_raster(dc,&metrics);
#endif

    require(RemoveFontMemResourceEx(resource) && !RemoveFontMemResourceEx(resource),9);
    /* The live selection owns the face; removing the registration cannot
     * release its memory before the last DC/font reference disappears. */
    require(GetTextMetricsW(dc,&metrics) && metrics.tmHeight>=35,10);
#if FONT_STAGE>=2
    require(selected_immutable_bytes(dc),11);
#endif
    require(SelectObject(dc,previous)==font && DeleteObject(font),12);
#if FONT_STAGE>=2
    HFONT reopen=CreateFontIndirectW(&log);
    require(reopen!=NULL,13); /* A valid logical request need not find a physical face. */
    HGDIOBJ prior=SelectObject(dc,reopen);
    if (prior) {
        require(!selected_immutable_bytes(dc) && SelectObject(dc,prior)==reopen,14);
    }
    require(DeleteObject(reopen),15);
#endif
    require(DeleteDC(dc),16);
    ExitProcess(42);
}
