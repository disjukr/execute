#include <windows.h>

static BOOL equal_bytes(const void *left,const void *right,unsigned count)
{
    const BYTE *a=left,*b=right;
    for (unsigned i=0;i<count;i++) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}
void start(void)
{
    /* Metadata is Unicode even though the actual mapper is separate. */
    LOGFONTW request={
        .lfHeight=-21,.lfWidth=9,.lfEscapement=300,.lfOrientation=150,
        .lfWeight=FW_SEMIBOLD,.lfItalic=1,.lfUnderline=1,
        .lfCharSet=HANGEUL_CHARSET,.lfQuality=ANTIALIASED_QUALITY,
        .lfPitchAndFamily=VARIABLE_PITCH|FF_SWISS,.lfFaceName=L"한글 Latin",
    };
    const LOGFONTW absent={
        .lfHeight=-16,.lfCharSet=DEFAULT_CHARSET,
        .lfFaceName=L"NoSuchExecuteFont 914DC1",
    };
    LOGFONTW readback;
    if (CreateFontIndirectW(NULL)) ExitProcess(1);
    HFONT first=CreateFontIndirectW(&request), missing=CreateFontIndirectW(&absent);
    HFONT system=GetStockObject(SYSTEM_FONT);
    if (!first || !missing || first==missing || !system) ExitProcess(2);
    if (GetObjectW(first,7,NULL)!=sizeof(readback) ||
        GetObjectW(first,sizeof(readback),&readback)!=sizeof(readback) ||
        !equal_bytes(&readback,&request,sizeof(readback))) ExitProcess(3);
    if (GetObjectW(missing,sizeof(readback),&readback)!=sizeof(readback) ||
        !equal_bytes(&readback,&absent,sizeof(readback))) ExitProcess(4);
    readback.lfWidth=15;
    if (GetObjectW(first,sizeof(LONG),&readback)!=sizeof(LONG) ||
        readback.lfHeight!=-21 || readback.lfWidth!=15 ||
        GetObjectW(first,-1,&readback)!=0) ExitProcess(5);
    HDC one=CreateCompatibleDC(NULL),two=CreateCompatibleDC(NULL);
    if (!one || !two) ExitProcess(6);
    if (SelectObject(one,first)!=system || SelectObject(two,first)!=system ||
        SelectObject(one,first)!=first || SelectObject(NULL,first) ||
        SelectObject((HDC)first,missing) || GetObjectW(one,sizeof(readback),&readback))
        ExitProcess(7);
    /* Wine defers deletion until every selecting DC releases its reference. */
    if (!DeleteObject(first) || SelectObject(one,missing)!=first ||
        GetObjectW(first,0,NULL)!=sizeof(readback) || !DeleteDC(two) ||
        GetObjectW(first,0,NULL) || SelectObject(one,first) || DeleteObject(first))
        ExitProcess(8);
    HFONT replacement=CreateFontIndirectW(&request);
    if (!replacement || replacement==first || SelectObject(one,first) ||
        SelectObject(one,replacement)!=missing) ExitProcess(9);
    if (!DeleteObject(missing) || !DeleteObject(replacement) || !DeleteObject(system) ||
        GetStockObject(SYSTEM_FONT)!=system || GetObjectW(system,0,NULL)!=sizeof(readback) ||
        !DeleteDC(one) || SelectObject(one,system) || GetObjectW(replacement,0,NULL))
        ExitProcess(10);
    ExitProcess(42);
}
