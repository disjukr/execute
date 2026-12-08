#include <windows.h>
#include <limits.h>

__declspec(dllimport) HDC WINAPI CreateFixtureScaledBackingDC(INT,INT,INT);
__declspec(dllimport) INT WINAPI GetDCDpiScaleValue(HDC);
__declspec(dllimport) BOOL DisplayResizeDC(HDC,INT,INT);
__declspec(dllimport) HBITMAP WINAPI CreateDPIScaledDIBSection(HDC,const BITMAPINFO *,UINT,void **,
                                                               HANDLE,DWORD,DWORD);

static BOOL bounds(HBITMAP bitmap,INT w,INT h,void *bits)
{
    DIBSECTION meta;
    return GetObjectW(bitmap,sizeof(meta),&meta)==sizeof(meta) &&
        meta.dsBm.bmWidth==w && meta.dsBm.bmHeight==h &&
        meta.dsBm.bmWidthBytes==4*w && meta.dsBm.bmBits==bits;
}

void start(void)
{
    HDC dc=CreateFixtureScaledBackingDC(6,4,2),sink=CreateCompatibleDC(NULL);
    if (!dc || !sink || GetDCDpiScaleValue(dc)!=2 || GetDCDpiScaleValue(sink)!=1 ||
        !PtVisible(dc,11,7) || PtVisible(dc,12,7) || PtVisible(dc,11,8) ||
        !DisplayResizeDC(dc,5,3) || !PtVisible(dc,9,5) || PtVisible(dc,10,5) ||
        GetDCDpiScaleValue(dc)!=2) ExitProcess(1);
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    void *top=NULL,*bottom=NULL,*normal=NULL,*unaltered=NULL;
    HBITMAP up=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&top,NULL,0,0);
    HBITMAP actual=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&normal,NULL,0);
    HBITMAP identity=CreateDPIScaledDIBSection(sink,&info,DIB_RGB_COLORS,&unaltered,NULL,0,0x1234);
    if (!up || !actual || !identity || !bounds(up,6,4,top) || !bounds(actual,3,2,normal) ||
        !bounds(identity,3,2,unaltered) || info.bmiHeader.biWidth!=3 ||
        info.bmiHeader.biHeight!=-2) ExitProcess(2);
    info.bmiHeader.biHeight=2;
    HBITMAP down=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bottom,NULL,0,0);
    if (!down || !bounds(down,6,4,bottom)) ExitProcess(3);

    HGDIOBJ previous=SelectObject(sink,up);
    COLORREF light=RGB(0x37,0x65,0xa3),dark=RGB(0x08,0x42,0x81);
    if (!previous || IntersectClipRect(sink,1,0,6,4)!=SIMPLEREGION ||
        !SetPixelV(sink,0,0,dark) || !SetPixelV(sink,1,0,light) ||
        !SetPixelV(sink,5,3,dark) ||
        (((const DWORD *)top)[1]&0xffffff)!=0x3765a3 ||
        (((const DWORD *)top)[23]&0xffffff)!=0x084281 || ((const DWORD *)top)[0])
        ExitProcess(4);
    if (SelectClipRgn(sink,NULL)!=SIMPLEREGION || SelectObject(sink,down)!=up ||
        !SetPixelV(sink,0,0,light) || !SetPixelV(sink,5,3,dark) ||
        (((const DWORD *)bottom)[18]&0xffffff)!=0x3765a3 ||
        (((const DWORD *)bottom)[5]&0xffffff)!=0x084281 ||
        SelectObject(sink,previous)!=down) ExitProcess(5);

    void *bits=(void *)1;
    info.bmiHeader.biWidth=INT_MAX;
    SetLastError(0);
    if (CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0,0) ||
        bits || GetLastError()!=ERROR_ARITHMETIC_OVERFLOW) ExitProcess(6);
    info.bmiHeader.biWidth=3;
    info.bmiHeader.biHeight=INT_MIN;
    SetLastError(0);
    if (CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0,0) ||
        bits || GetLastError()!=ERROR_ARITHMETIC_OVERFLOW) ExitProcess(7);
    info.bmiHeader.biHeight=-2;
    if (!DeleteDC(dc) || GetDCDpiScaleValue(dc) ||
        CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0,0) || bits ||
        CreateDPIScaledDIBSection(sink,&info,DIB_PAL_COLORS,&bits,NULL,0,0) || bits ||
        CreateDPIScaledDIBSection(sink,&info,DIB_RGB_COLORS,&bits,(HANDLE)1,0,0) || bits ||
        !DeleteObject(up) || !DeleteObject(down) || !DeleteObject(actual) ||
        !DeleteObject(identity) || !DeleteDC(sink)) ExitProcess(8);
    ExitProcess(42);
}
