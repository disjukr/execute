#include <windows.h>

static BYTE font_bytes[4096];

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
    /* Registration captures metrics before the caller frees/reuses backing bytes. */
    for (UINT i=0;i<bytes;i++) font_bytes[i]=0;
    if (SelectObject(one,first)!=first ||
        !GetTextMetricsW(one,&tm) || tm.tmHeight!=23 || tm.tmAscent!=18 || tm.tmDescent!=5 ||
        tm.tmInternalLeading!=3 || tm.tmExternalLeading || tm.tmAveCharWidth!=9 ||
        tm.tmMaxCharWidth!=11 || tm.tmWeight!=400 || tm.tmDigitizedAspectX!=96 ||
        tm.tmDigitizedAspectY!=96 || tm.tmFirstChar!=32 || tm.tmLastChar!=0xd55c ||
        tm.tmDefaultChar!=31 || tm.tmBreakChar!=32 || tm.tmCharSet!=HANGEUL_CHARSET ||
        tm.tmPitchAndFamily!=(FF_SWISS|TMPF_TRUETYPE|TMPF_VECTOR|TMPF_FIXED_PITCH) ||
        tm.tmItalic || tm.tmUnderlined!=255 || tm.tmStruckOut) ExitProcess(7);

    if (SelectObject(two,second)!=system || !GetTextMetricsW(two,&tm) ||
        tm.tmHeight!=46 || tm.tmAscent!=36 || tm.tmDescent!=10 || tm.tmInternalLeading!=6 ||
        tm.tmAveCharWidth!=17 || tm.tmMaxCharWidth!=21 || tm.tmCharSet!=ANSI_CHARSET ||
        tm.tmUnderlined || tm.tmStruckOut!=255) ExitProcess(8);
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
        SelectObject(two,first)!=missing || GetTextMetricsW(two,&tm)) ExitProcess(11);
    if (!DeleteDC(one) || !DeleteDC(two) || !DeleteObject(first) ||
        !DeleteObject(second) || !DeleteObject(small) || !DeleteObject(missing)) ExitProcess(12);
    ExitProcess(42);
}
