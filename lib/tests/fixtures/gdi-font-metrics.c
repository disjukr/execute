#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <dwrite_3.h>
#include "dwrite-analyzer-probe.h"

static BYTE font_bytes[4096];

static void check_unicode_ranges(HDC dc)
{
    static const WCRANGE expected[]={{32,1},{65,3},{105,1},{0xae00,1},{0xd55c,1}};
    union { GLYPHSET set; DWORD storage[32]; } output;
    DWORD size=FIELD_OFFSET(GLYPHSET,ranges)+sizeof(expected);
    if (GetFontUnicodeRanges(dc,NULL)!=size || GetFontUnicodeRanges(dc,&output.set)!=size ||
        output.set.cbThis!=size || output.set.flAccel!=0 || output.set.cGlyphsSupported!=7 ||
        output.set.cRanges!=ARRAYSIZE(expected)) ExitProcess(100);
    for (UINT i=0;i<ARRAYSIZE(expected);i++)
        if (output.set.ranges[i].wcLow!=expected[i].wcLow ||
            output.set.ranges[i].cGlyphs!=expected[i].cGlyphs) ExitProcess(101);
}

static const WCHAR file_font[]=L"C:\\Fixture\\ExecuteMetrics.ttf",
                   same_font[]=L"c:\\fixture\\EXECUTEMETRICS.ttf";
struct enum_test {
    HDC dc;
    UINT callbacks, charsets;
    INT result;
    BOOL remove;
};
static BOOL name_is(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) {a++;b++;}
    return *a==*b;
}

static void check_text_format(IDWriteFactory *factory)
{
    IDWriteTextFormat *format=NULL;
    WCHAR name[32],locale[LOCALE_NAME_MAX_LENGTH];
    if (IDWriteFactory_CreateTextFormat(factory,L"Segoe UI",NULL,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,20.0f,L"EN-us",&format) ||
        !format || IDWriteTextFormat_GetFontSize(format)!=20.0f ||
        IDWriteTextFormat_GetFontWeight(format)!=DWRITE_FONT_WEIGHT_NORMAL ||
        IDWriteTextFormat_GetIncrementalTabStop(format)!=80.0f ||
        IDWriteTextFormat_GetFontFamilyNameLength(format)!=8 ||
        IDWriteTextFormat_GetFontFamilyName(format,name,8)!=E_NOT_SUFFICIENT_BUFFER ||
        IDWriteTextFormat_GetFontFamilyName(format,name,ARRAYSIZE(name)) || !name_is(name,L"Segoe UI") ||
        IDWriteTextFormat_GetLocaleName(format,locale,ARRAYSIZE(locale)) || !name_is(locale,L"en-us"))
        ExitProcess(41);
    if (IDWriteTextFormat_SetTextAlignment(format,DWRITE_TEXT_ALIGNMENT_CENTER) ||
        IDWriteTextFormat_SetParagraphAlignment(format,DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
        IDWriteTextFormat_GetTextAlignment(format)!=DWRITE_TEXT_ALIGNMENT_CENTER ||
        IDWriteTextFormat_GetParagraphAlignment(format)!=DWRITE_PARAGRAPH_ALIGNMENT_CENTER ||
        IDWriteTextFormat_SetTextAlignment(format,(DWRITE_TEXT_ALIGNMENT)-1)!=E_INVALIDARG ||
        IDWriteTextFormat_SetLineSpacing(format,DWRITE_LINE_SPACING_METHOD_UNIFORM,20.0f,14.0f))
        ExitProcess(43);
    DWRITE_LINE_SPACING_METHOD method;
    FLOAT height,baseline;
    if (IDWriteTextFormat_GetLineSpacing(format,&method,&height,&baseline) ||
        method!=DWRITE_LINE_SPACING_METHOD_UNIFORM || height!=20.0f || baseline!=14.0f ||
        IDWriteTextFormat_Release(format))
        ExitProcess(44);
    if (IDWriteFactory_CreateTextFormat(factory,L"Lucida Console",NULL,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,20.0f,L"",&format) ||
        IDWriteTextFormat_GetLocaleNameLength(format) || IDWriteTextFormat_Release(format))
        ExitProcess(45);
}
static INT CALLBACK count_ansi(const LOGFONTA *lf,const TEXTMETRICA *tm,DWORD type,LPARAM arg)
{
    const ENUMLOGFONTEXA *log=(const ENUMLOGFONTEXA *)lf;
    const NEWTEXTMETRICEXA *metrics=(const NEWTEXTMETRICEXA *)tm;
    if (type!=TRUETYPE_FONTTYPE || lf->lfCharSet!=HANGEUL_CHARSET || !lf->lfFaceName[0] ||
        log->elfScript[0]!='H' || log->elfStyle[0]!='R' || tm->tmAscent!=29 ||
        tm->tmCharSet!=lf->lfCharSet || metrics->ntmTm.ntmSizeEM!=1000 ||
        !(metrics->ntmFontSig.fsCsb[0]&(1u<<19))) ExitProcess(103);
    ++*(UINT *)arg;
    return 9;
}

static void check_enumerated_font(const LOGFONTW *lf)
{
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc || lf->lfWidth!=14) ExitProcess(108);
    /* Character Map turns the LOGFONT from the callback straight into an
     * HFONT, then queries the selected face's Unicode mapping table. */
    LOGFONTW request=*lf;
    const LONG widths[]={lf->lfWidth,lf->lfWidth*2,-lf->lfWidth*2,INT_MIN};
    for (UINT i=0;i<ARRAYSIZE(widths);i++) {
        request.lfWidth=widths[i];
        BOOL wide=i==1 || i==2;
        HFONT font=CreateFontIndirectW(&request);
        HFONT saved=SelectObject(dc,font);
        TEXTMETRICW metric;
        SIZE extent;
        ABC abc;
        INT advance;
        BYTE header[4];
        if (!font || !saved || GetFontData(dc,0x70616d63,0,NULL,0)!=210 ||
            GetFontData(dc,0x70616d63,0,header,sizeof(header))!=sizeof(header) ||
            header[0] || header[1] || header[2] || header[3]!=3) ExitProcess(109);
        if (!GetTextMetricsW(dc,&metric) || metric.tmHeight!=37 ||
            metric.tmAveCharWidth!=(wide ? 28 : 14) || metric.tmMaxCharWidth!=(wide ? 34 : 17) ||
            !GetCharWidth32W(dc,'A','A',&advance) || advance!=(wide ? 35 : 17) ||
            !GetCharABCWidthsW(dc,'A','A',&abc) || abc.abcA+(INT)abc.abcB+abc.abcC!=advance ||
            !GetTextExtentPoint32W(dc,L"A한",2,&extent) || extent.cy!=37 ||
            extent.cx!=(wide ? 73 : 36)) ExitProcess(110);
        if (SelectObject(dc,saved)!=font || !DeleteObject(font)) ExitProcess(111);
    }
    if (!DeleteDC(dc)) ExitProcess(112);
}

static INT CALLBACK count_face(const LOGFONTW *lf,const TEXTMETRICW *tm,DWORD type,LPARAM arg)
{
    struct enum_test *test=(struct enum_test *)arg;
    const ENUMLOGFONTEXW *elf=(const ENUMLOGFONTEXW *)lf;
    const NEWTEXTMETRICEXW *metric=(const NEWTEXTMETRICEXW *)tm;
    BOOL korean=lf->lfCharSet==HANGEUL_CHARSET;
    if ((!korean && lf->lfCharSet!=ANSI_CHARSET) || type!=TRUETYPE_FONTTYPE ||
        !name_is(lf->lfFaceName,L"테스트 Sans") ||
        !name_is(elf->elfFullName,L"테스트 Sans Regular") ||
        !name_is(elf->elfStyle,L"Regular") ||
        !name_is(elf->elfScript,korean ? L"Hangul" : L"Western") ||
        lf->lfHeight!=37 || lf->lfHeight!=tm->tmHeight || lf->lfWidth!=tm->tmAveCharWidth ||
        lf->lfWeight!=400 || tm->tmAscent!=29 || tm->tmDescent!=8 || tm->tmCharSet!=lf->lfCharSet ||
        metric->ntmTm.ntmSizeEM!=1000 || metric->ntmTm.ntmCellHeight!=1150 ||
        !(metric->ntmTm.ntmFlags&NTM_REGULAR) ||
        !(metric->ntmFontSig.fsCsb[0]&(1u<<19)) || !(metric->ntmFontSig.fsCsb[0]&1))
        ExitProcess(30);
    if (!test->callbacks && !test->remove) check_enumerated_font(lf);
    test->charsets|=korean ? 2 : 1;
    if (!test->callbacks++ && test->remove) {
        struct enum_test nested={.result=7};
        if (!RemoveFontResourceExW(same_font,FR_PRIVATE,NULL) ||
            EnumFontsW(test->dc,NULL,count_face,(LPARAM)&nested)!=1 || nested.callbacks)
            ExitProcess(31);
    }
    return test->result;
}

void start(void)
{
    const LOGFONTW korean={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,
                           .lfUnderline=1,.lfFaceName=L"테스트 sans"};
    const LOGFONTW latin={.lfHeight=46,.lfCharSet=ANSI_CHARSET,
                          .lfStrikeOut=1,.lfFaceName=L"테스트 Sans"};
    const LOGFONTW fractional={.lfHeight=19,.lfCharSet=DEFAULT_CHARSET,
                               .lfFaceName=L"테스트 Sans"};
    const LOGFONTW absent={.lfHeight=-20,.lfCharSet=DEFAULT_CHARSET,
                           .lfFaceName=L"Missing Font"};
    HDC one=CreateCompatibleDC(NULL),two=CreateCompatibleDC(NULL);
    HFONT first=CreateFontIndirectW(&korean),second=CreateFontIndirectW(&latin),
          small=CreateFontIndirectW(&fractional),missing=CreateFontIndirectW(&absent),
          system=GetStockObject(SYSTEM_FONT);
    if (!one || !two || !first || !second || !small || !missing ||
        SelectObject(one,first)!=system) ExitProcess(1);
    TEXTMETRICW tm={.tmAscent=12345};
    if (GetTextMetricsW(one,&tm) || tm.tmAscent!=12345) ExitProcess(2);

    if (AddFontResourceExW(file_font,0,NULL) ||
        AddFontResourceExW(file_font,FR_NOT_ENUM,NULL) ||
        AddFontResourceExW(file_font,FR_PRIVATE|8,NULL) ||
        AddFontResourceExW(file_font,FR_PRIVATE,&tm) ||
        AddFontResourceExW(L"ExecuteMetrics.ttf",FR_PRIVATE,NULL) ||
        AddFontResourceExW(L"C:\\Fixture\\..\\ExecuteMetrics.ttf",FR_PRIVATE,NULL) ||
        AddFontResourceExW(L"C:\\Fixture\\ExecuteMetrics.ttf:stream",FR_PRIVATE,NULL) ||
        AddFontResourceExW(L"C:\\Fixture\\BrokenMetrics.ttf",FR_PRIVATE,NULL) ||
        AddFontResourceExW(L"C:\\Fixture\\AbsentMetrics.ttf",FR_PRIVATE,NULL) ||
        RemoveFontResourceExW(file_font,FR_PRIVATE,NULL))
        ExitProcess(27);
    struct enum_test enumeration={.dc=one,.result=7};
    if (AddFontResourceExW(file_font,FR_PRIVATE|FR_NOT_ENUM,NULL)!=1 ||
        EnumFontFamiliesExW(one,NULL,count_face,(LPARAM)&enumeration,0)!=1 || enumeration.callbacks ||
        AddFontResourceExW(file_font,FR_PRIVATE,NULL)!=1) ExitProcess(32);
    HMODULE dwrite=LoadLibraryW(L"dwrite.dll");
    HRESULT (WINAPI *create)(DWRITE_FACTORY_TYPE,REFIID,IUnknown **) =
        (void *)GetProcAddress(dwrite,"DWriteCreateFactory");
    IDWriteFactory7 *factory=NULL;
    IDWriteFontSet2 *fonts=NULL;
    IDWriteFontFace5 *face=NULL;
    if (!create || create(DWRITE_FACTORY_TYPE_ISOLATED,&IID_IDWriteFactory7,(IUnknown **)&factory) ||
        IDWriteFactory7_GetSystemFontSet(factory,FALSE,&fonts) || IDWriteFontSet2_GetFontCount(fonts)!=1 ||
        IDWriteFontSet2_CreateFontFace(fonts,0,&face)) ExitProcess(37);
    IDWriteFontSet2 *second_set=NULL;
    if (IDWriteFactory7_GetSystemFontSet(factory,FALSE,&second_set) ||
        IDWriteFontSet2_GetFontCount(second_set)!=1) ExitProcess(50);
    IDWriteFontSet2_Release(second_set);
    check_text_format((IDWriteFactory *)factory);
    IDWriteFactory6 *analysis_factory=NULL;
    if (IDWriteFactory7_QueryInterface(factory,&IID_IDWriteFactory6,(void **)&analysis_factory)) ExitProcess(49);
    check_text_analyzer((IDWriteFactory *)analysis_factory);
    IDWriteFactory6_Release(analysis_factory);
    IDWriteFontSet2_Release(fonts);
    LOGFONTW filter={.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 sans"};
    LOGFONTA ansi_filter={.lfCharSet=HANGEUL_CHARSET};
    UINT ansi_calls=0;
    if (EnumFontFamiliesExA(one,&ansi_filter,count_ansi,(LPARAM)&ansi_calls,0)!=9 ||
        ansi_calls!=1) ExitProcess(104);
    if (EnumFontFamiliesExW(one,&filter,count_face,(LPARAM)&enumeration,0)!=7 ||
        enumeration.callbacks!=1 || enumeration.charsets!=2) ExitProcess(33);
    enumeration=(struct enum_test){.result=0};
    if (EnumFontsW(one,L"테스트 Sans Regular",count_face,(LPARAM)&enumeration) ||
        enumeration.callbacks!=1 || enumeration.charsets!=1) ExitProcess(34);
    filter.lfCharSet=GREEK_CHARSET;
    if (EnumFontFamiliesExW(one,&filter,count_face,(LPARAM)&enumeration,0)!=1 ||
        enumeration.callbacks!=1 || EnumFontFamiliesExW(NULL,NULL,count_face,(LPARAM)&enumeration,0) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(35);
    enumeration=(struct enum_test){.dc=one,.result=7,.remove=TRUE};
    if (RemoveFontMemResourceEx(NULL) || SelectObject(one,first)!=first ||
        !GetTextMetricsW(one,&tm) || tm.tmHeight!=23 ||
        EnumFontsW(one,NULL,count_face,(LPARAM)&enumeration)!=7 ||
        enumeration.callbacks!=2 || enumeration.charsets!=3 ||
        RemoveFontResourceExW(file_font,FR_PRIVATE,NULL) ||
        SelectObject(two,first)!=system || !GetTextMetricsW(two,&tm) ||
        !RemoveFontResourceExW(file_font,FR_PRIVATE|FR_NOT_ENUM,NULL) ||
        RemoveFontResourceExW(file_font,FR_PRIVATE|FR_NOT_ENUM,NULL))
        ExitProcess(28);
    if (!GetTextMetricsW(one,&tm) || !GetTextMetricsW(two,&tm) ||
        SelectObject(one,first)!=first || GetTextMetricsW(one,&tm) ||
        SelectObject(two,system)!=first || !GetTextMetricsW(two,&tm) || tm.tmHeight<=0)
        ExitProcess(29);
    static const UINT32 points[]={0x41,0x42,0xd55c,0x1f600,0x1f601,0x110000};
    UINT32 run[96];
    UINT16 mapped[96];
    static const UINT16 expected_run[]={2,5,4,6,0,0};
    for (UINT i=0;i<ARRAYSIZE(run);i++) run[i]=points[i%ARRAYSIZE(points)];
    if (IDWriteFontFace5_GetGlyphIndices(face,run,ARRAYSIZE(run),mapped)) ExitProcess(41);
    for (UINT i=0;i<ARRAYSIZE(run);i++) if (mapped[i]!=expected_run[i%ARRAYSIZE(points)]) ExitProcess(43);
    INT32 advances[ARRAYSIZE(run)];
    static const INT32 expected_advances[]={540,650,600,440,400,400};
    if (IDWriteFontFace5_GetDesignGlyphAdvances(face,ARRAYSIZE(run),mapped,advances,FALSE)) ExitProcess(51);
    for (UINT i=0;i<ARRAYSIZE(run);i++)
        if (advances[i]!=expected_advances[i%ARRAYSIZE(points)]) ExitProcess(52);
    UINT16 glyphs[ARRAYSIZE(points)];
    if (IDWriteFontFace5_GetGlyphIndices(face,points,ARRAYSIZE(points),glyphs) ||
        glyphs[0]!=2 || glyphs[1]!=5 || glyphs[2]!=4 || glyphs[3]!=6 || glyphs[4] || glyphs[5] ||
        !IDWriteFontFace5_HasCharacter(face,0x1f600) || IDWriteFontFace5_HasCharacter(face,0x1f601) ||
        IDWriteFontFace5_GetGlyphIndices(face,NULL,ARRAYSIZE(points),glyphs)!=E_INVALIDARG)
        ExitProcess(38);
    for (UINT i=0;i<ARRAYSIZE(points);++i) if (glyphs[i]) ExitProcess(39);
    if (IDWriteFontFace5_Release(face) || IDWriteFactory7_GetSystemFontSet(factory,FALSE,&fonts) ||
        IDWriteFontSet2_GetFontCount(fonts)) ExitProcess(40);
    IDWriteFontSet2_Release(fonts);
    IDWriteFactory7_Release(factory);
    FreeLibrary(dwrite);

    HANDLE file=CreateFileW(L"C:\\Fixture\\ExecuteMetrics.ttf",GENERIC_READ,FILE_SHARE_READ,
                            NULL,OPEN_EXISTING,0,NULL);
    DWORD bytes=0,count=123;
    if (file==INVALID_HANDLE_VALUE || !ReadFile(file,font_bytes,sizeof(font_bytes),&bytes,NULL) ||
        bytes<=100 || bytes>=sizeof(font_bytes) || !CloseHandle(file)) ExitProcess(3);
    if (AddFontMemResourceEx(font_bytes,bytes-4,NULL,&count) || count!=123) ExitProcess(4);
    BYTE offset[4];
    for (UINT i=0;i<4;i++) {offset[i]=font_bytes[20+i];font_bytes[20+i]=0xff;}
    if (AddFontMemResourceEx(font_bytes,bytes,NULL,&count) || count!=123) ExitProcess(5);
    for (UINT i=0;i<4;i++) font_bytes[20+i]=offset[i];
    /* A directory whose extents are all in range still needs a complete OS/2 table. */
    BYTE *length=NULL;
    UINT tables=((UINT)font_bytes[4]<<8)|font_bytes[5];
    for (UINT i=0;i<tables;i++) {
        BYTE *row=font_bytes+12+i*16;
        if (row[0]=='O' && row[1]=='S' && row[2]=='/' && row[3]=='2') length=row+12;
    }
    if (!length) ExitProcess(13);
    for (UINT i=0;i<4;i++) {offset[i]=length[i];length[i]=0;}
    length[3]=77;
    if (AddFontMemResourceEx(font_bytes,bytes,NULL,&count) || count!=123) ExitProcess(14);
    for (UINT i=0;i<4;i++) length[i]=offset[i];

    HANDLE font=AddFontMemResourceEx(font_bytes,bytes,NULL,&count);
    if (!font || count!=1 || RemoveFontMemResourceEx((HANDLE)first)) ExitProcess(6);
    enumeration=(struct enum_test){.result=7};
    if (EnumFontFamiliesExW(one,NULL,count_face,(LPARAM)&enumeration,0)!=1 || enumeration.callbacks)
        ExitProcess(36);
    /* The authored fixture carries matching format 4 and format 12 cmaps.
     * Temporarily disable the supported 12 record so a separate DC tests
     * the BMP-only parser, including U+0042's glyph-array lookup. */
    BYTE *cmap=NULL;
    for (UINT i=0;i<tables;i++) {
        BYTE *row=font_bytes+12+i*16;
        if (row[0]=='c' && row[1]=='m' && row[2]=='a' && row[3]=='p') {
            DWORD location=((DWORD)row[8]<<24)|((DWORD)row[9]<<16)|((DWORD)row[10]<<8)|row[11];
            if (location<=bytes-4) cmap=font_bytes+location;
        }
    }
    if (!cmap) ExitProcess(20);
    UINT slots=((UINT)cmap[2]<<8)|cmap[3],changed=0;
    for (UINT i=0;i<slots;i++) {
        BYTE *record=cmap+4+i*8;
        if (record[0]==0 && record[1]==3 && record[2]==0 && record[3]==10) {
            record[1]=1; /* A non-Unicode platform, not parsed as UCS4. */
            changed++;
        }
    }
    HANDLE bmp=AddFontMemResourceEx(font_bytes,bytes,NULL,&count);
    HDC bmp_dc=CreateCompatibleDC(NULL);
    SIZE bmp_size={0};
    const WCHAR bmp_missing[]={0xd83d,0xde00};
    if (changed!=1 || !bmp || !bmp_dc || SelectObject(bmp_dc,first)!=system ||
        !GetTextExtentPoint32W(bmp_dc,L"A한",2,&bmp_size) || bmp_size.cx!=23 || bmp_size.cy!=23 ||
        !GetTextExtentPoint32W(bmp_dc,L"AB",2,&bmp_size) || bmp_size.cx!=24 ||
        GetTextExtentPoint32W(bmp_dc,bmp_missing,2,&bmp_size)) ExitProcess(21);
    check_unicode_ranges(bmp_dc);
    if (!RemoveFontMemResourceEx(bmp) || !DeleteDC(bmp_dc)) ExitProcess(21);
    /* Registration captures metrics before the caller frees/reuses backing bytes. */
    for (UINT i=0;i<bytes;i++) font_bytes[i]=0;
    if (SelectObject(one,first)!=first ||
        !GetTextMetricsW(one,&tm) || tm.tmHeight!=23 || tm.tmAscent!=18 || tm.tmDescent!=5 ||
        tm.tmInternalLeading!=3 || tm.tmExternalLeading || tm.tmAveCharWidth!=9 ||
        tm.tmMaxCharWidth!=11 || tm.tmWeight!=400 || tm.tmDigitizedAspectX!=96 ||
        tm.tmDigitizedAspectY!=96 || tm.tmFirstChar!=32 || tm.tmLastChar!=0xffff ||
        tm.tmDefaultChar!=31 || tm.tmBreakChar!=32 || tm.tmCharSet!=HANGEUL_CHARSET ||
        tm.tmPitchAndFamily!=(FF_SWISS|TMPF_TRUETYPE|TMPF_VECTOR|TMPF_FIXED_PITCH) ||
        tm.tmItalic || tm.tmUnderlined!=255 || tm.tmStruckOut) ExitProcess(7);

    TEXTMETRICA narrow;
    FONTSIGNATURE fs;
    if (!GetTextMetricsA(one,&narrow) || narrow.tmCharSet!=tm.tmCharSet ||
        narrow.tmHeight!=tm.tmHeight || narrow.tmFirstChar!=tm.tmDefaultChar-1 ||
        GetTextCharset(one)!=HANGEUL_CHARSET || GetTextCharsetInfo(one,&fs,0)!=HANGEUL_CHARSET ||
        !(fs.fsCsb[0]&FS_WANSUNG) || GetFontLanguageInfo(one)!=GCP_DBCS) ExitProcess(102);
    check_unicode_ranges(one);
    WORD ids[2];
    ABC unicode[2],glyphs_abc[2];
    INT glyph_widths[2];
    if (GetGlyphIndicesW(one,L"Ai",2,ids,0)!=2 ||
        !GetCharABCWidthsW(one,'A','A',unicode) || !GetCharABCWidthsW(one,'i','i',unicode+1) ||
        !GetCharABCWidthsI(one,0,2,ids,glyphs_abc) || !GetCharWidthI(one,0,2,ids,glyph_widths) ||
        glyph_widths[0]+glyph_widths[1]!=15 || GetCharWidthI(one,65535,2,NULL,glyph_widths))
        ExitProcess(98);
    for (UINT i=0;i<2;++i) {
        ABC direct;
        if (!GetCharABCWidthsI(one,ids[i],1,NULL,&direct) ||
            direct.abcA!=glyphs_abc[i].abcA || direct.abcB!=glyphs_abc[i].abcB ||
            direct.abcC!=glyphs_abc[i].abcC || unicode[i].abcA!=direct.abcA ||
            unicode[i].abcB!=direct.abcB || unicode[i].abcC!=direct.abcC ||
            glyph_widths[i]!=direct.abcA+(INT)direct.abcB+direct.abcC) ExitProcess(99);
    }
    WCHAR out[3]={0,0,0x1234},placed[2];
    UINT order[2]={4,5};
    INT caret[2]={6,7},advances2[2]={8,9};
    GCP_RESULTSW result={.lStructSize=sizeof(result),.lpOutString=out,.lpGlyphs=placed,
                         .lpOrder=order,.lpCaretPos=caret,.lpDx=advances2,.nGlyphs=2};
    if (GetCharacterPlacementW(one,L"Ai",2,0,&result,GCP_USEKERNING)!=MAKELONG(15,23) ||
        result.nGlyphs!=2 || out[0]!='A' || out[1]!='i' || out[2]!=0x1234 ||
        placed[0]!=ids[0] || placed[1]!=ids[1] || order[0] || order[1]!=1 ||
        advances2[0]!=11 || advances2[1]!=4 || caret[0] || caret[1]!=11) ExitProcess(103);
    char narrow_text[2]={'?','!'};
    GCP_RESULTSA ansi={.lStructSize=sizeof(ansi),.lpOutString=narrow_text,.lpDx=advances2,.nGlyphs=1};
    DWORD span=GetCharacterPlacementA(one,"Ai",2,0,&ansi,GCP_REORDER);
    if (span!=MAKELONG(15,23)) ExitProcess(104);
    if (ansi.nGlyphs!=1 || advances2[0]!=11) ExitProcess(105);
    if (narrow_text[0]!='A' || narrow_text[1]!='!') ExitProcess(106);
    const WCHAR mixed[]=L"Ai 한글";
    const WCHAR supplementary[]={0xd83d,0xde00};
    const WCHAR split[]={0xd83d,L'A'};
    SIZE extent={-1,-1};
    if (!GetTextExtentPoint32W(one,mixed,5,&extent) || extent.cx!=45 || extent.cy!=23 ||
        !GetTextExtentPoint32W(one,mixed,2,&extent) || extent.cx!=15 || extent.cy!=23 ||
        !GetTextExtentPoint32W(one,supplementary,2,&extent) || extent.cx!=9 || extent.cy!=23)
        ExitProcess(16);
    if (GetTextExtentPoint32W(one,L"AZ",2,&extent) ||
        GetTextExtentPoint32W(one,supplementary,1,&extent) ||
        GetTextExtentPoint32W(one,supplementary+1,1,&extent) ||
        GetTextExtentPoint32W(one,split,2,&extent) || GetTextExtentPoint32W(one,mixed,-1,&extent) ||
        GetTextExtentPoint32W(one,NULL,1,&extent) || GetTextExtentPoint32W(NULL,mixed,5,&extent) ||
        GetTextExtentPoint32W(one,mixed,5,NULL) || extent.cx!=9 || extent.cy!=23)
        ExitProcess(17);
    if (!GetTextExtentPoint32W(one,NULL,0,&extent) || extent.cx || extent.cy)
        ExitProcess(18);

    INT fit=-1, dx[5]={-1,-1,-1,-1,-1};
    if (!GetTextExtentExPointW(one,mixed,5,20,&fit,dx,&extent) ||
        fit!=3 || dx[0]!=11 || dx[1]!=15 || dx[2]!=20 || dx[3]!=-1 || dx[4]!=-1 ||
        extent.cx!=45 || extent.cy!=23 ||
        !GetTextExtentExPointW(one,mixed,5,19,&fit,NULL,&extent) ||
        fit!=2 || extent.cx!=45 || extent.cy!=23) ExitProcess(22);
    if (!GetTextExtentExPointW(one,mixed,5,0,NULL,dx,&extent) ||
        dx[0]!=11 || dx[1]!=15 || dx[2]!=20 || dx[3]!=32 || dx[4]!=45 ||
        !GetTextExtentExPointW(one,mixed,5,-2,&fit,NULL,&extent) || fit!=5 ||
        !GetTextExtentExPointW(one,mixed,5,0,&fit,dx,&extent) || fit ||
        dx[0]!=11 || dx[4]!=45 || extent.cx!=45 ||
        !GetTextExtentExPointW(one,NULL,0,0,&fit,dx,&extent) || fit ||
        dx[0]!=11 || dx[4]!=45 || extent.cx || extent.cy) ExitProcess(23);
    if (!GetTextExtentExPointW(one,supplementary,2,0,NULL,NULL,&extent) ||
        extent.cx!=9 || extent.cy!=23) ExitProcess(24);
    fit=-1;
    if (GetTextExtentExPointW(one,L"AZ",2,10,&fit,dx,&extent) ||
        GetTextExtentExPointW(one,supplementary,2,20,&fit,dx,&extent) ||
        GetTextExtentExPointW(one,split,2,20,&fit,dx,&extent) ||
        GetTextExtentExPointW(one,mixed,-1,20,&fit,dx,&extent) ||
        GetTextExtentExPointW(one,NULL,1,20,&fit,dx,&extent) ||
        GetTextExtentExPointW(NULL,mixed,5,20,&fit,dx,&extent) ||
        GetTextExtentExPointW(one,mixed,5,20,&fit,dx,NULL) ||
        fit!=-1 || dx[0]!=11 || dx[4]!=45 || extent.cx!=9 || extent.cy!=23) ExitProcess(25);
    WCHAR long_in[70];
    INT long_dx[70];
    for (INT i=0;i<70;i++) {long_in[i]=L'i'; long_dx[i]=-1;}
    if (!GetTextExtentExPointW(one,long_in,70,259,&fit,long_dx,&extent) || fit!=64 ||
        long_dx[63]!=256 || long_dx[64]!=-1 || long_dx[69]!=-1 ||
        extent.cx!=280 || extent.cy!=23) ExitProcess(26);

    if (SelectObject(two,second)!=system || !GetTextMetricsW(two,&tm) ||
        tm.tmHeight!=46 || tm.tmAscent!=36 || tm.tmDescent!=10 || tm.tmInternalLeading!=6 ||
        tm.tmAveCharWidth!=17 || tm.tmMaxCharWidth!=21 || tm.tmCharSet!=ANSI_CHARSET ||
        tm.tmUnderlined || tm.tmStruckOut!=255) ExitProcess(8);
    if (!GetTextExtentPoint32W(two,mixed,5,&extent) || extent.cx!=89 || extent.cy!=46)
        ExitProcess(19);
    /* 19 / 1.15 rounds to 17 ppem, then down to 16 to avoid exceeding
     * the requested positive cell height. */
    if (SelectObject(two,small)!=second || !GetTextMetricsW(two,&tm) ||
        tm.tmHeight!=18 || tm.tmAscent!=14 || tm.tmDescent!=4 ||
        tm.tmAveCharWidth!=7 || tm.tmMaxCharWidth!=8 || tm.tmCharSet!=ANSI_CHARSET)
        ExitProcess(15);
    if (SelectObject(two,missing)!=small || GetTextMetricsW(two,&tm) ||
        GetTextMetricsW(NULL,&tm) || GetTextMetricsW(one,NULL) || tm.tmHeight!=18)
        ExitProcess(9);
    if (SetMapMode(one,MM_LOMETRIC)!=MM_TEXT || GetTextMetricsW(one,&tm) ||
        SetMapMode(one,MM_TEXT)!=MM_LOMETRIC) ExitProcess(10);
    /* Unregistering does not erase a live DC's immutable realized snapshot. */
    if (!RemoveFontMemResourceEx(font) || RemoveFontMemResourceEx(font) ||
        !GetTextMetricsW(one,&tm) || tm.tmHeight!=23 ||
        !GetTextExtentPoint32W(one,mixed,5,&extent) || extent.cx!=45 || extent.cy!=23 ||
        SelectObject(two,first)!=missing || GetTextMetricsW(two,&tm) ||
        GetTextExtentPoint32W(two,mixed,5,&extent)) ExitProcess(11);
    if (!DeleteDC(one) || !DeleteDC(two) || !DeleteObject(first) ||
        !DeleteObject(second) || !DeleteObject(small) || !DeleteObject(missing)) ExitProcess(12);
    ExitProcess(42);
}
