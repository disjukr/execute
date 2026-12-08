#include <windows.h>
#include <intrin.h>
#include <limits.h>

__declspec(dllimport) BOOL WINAPI NtGdiGetDCDword(HDC,UINT,DWORD *);
/* Execute-only selector on the attested Wine stub; not an NT or Wine API. */
#define EXECUTE_WINE_GDI_BACKING_SCALE_SELECTOR 0x45584401u

INT WINAPI GetDCDpiScaleValue(HDC dc)
{
    DWORD scale=0;
    if (!dc) return 1;
    return NtGdiGetDCDword(dc,EXECUTE_WINE_GDI_BACKING_SCALE_SELECTOR,&scale) ? (INT)scale : 0;
}

HBITMAP WINAPI CreateDPIScaledDIBSection(HDC dc,const BITMAPINFO *info,UINT usage,
                                        void **bits,HANDLE section,DWORD offset,DWORD reserved)
{
    (void)reserved; /* The measured seven-slot wrapper ignores the last DWORD. */
    if (bits) *bits=NULL;
    if (!info || usage!=DIB_RGB_COLORS || section || offset ||
        info->bmiHeader.biSize!=sizeof(BITMAPINFOHEADER) || info->bmiHeader.biPlanes!=1 ||
        info->bmiHeader.biBitCount!=32 || info->bmiHeader.biCompression!=BI_RGB ||
        info->bmiHeader.biClrUsed || info->bmiHeader.biWidth<=0 || !info->bmiHeader.biHeight)
        return NULL;
    const INT scale=GetDCDpiScaleValue(dc);
    if (scale!=1 && scale!=2) return NULL;
    const INT64 width=(INT64)info->bmiHeader.biWidth*scale;
    const INT64 height=(INT64)info->bmiHeader.biHeight*scale;
    if (width>LONG_MAX || height<LONG_MIN || height>LONG_MAX) {
        __writegsdword(0x68,ERROR_ARITHMETIC_OVERFLOW);
        return NULL;
    }
    BITMAPINFO backing;
    backing.bmiHeader=info->bmiHeader;
    backing.bmiHeader.biWidth=(LONG)width;
    backing.bmiHeader.biHeight=(LONG)height;
    backing.bmiHeader.biSizeImage=0; /* The anonymous BI_RGB allocator computes the real row span. */
    return CreateDIBSection(dc,&backing,usage,bits,NULL,0);
}
