#include "../printer-profile.h"

__declspec(dllimport) HDC WINAPI CreateFixturePrinterDC(const struct print_printer_profile *);
#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

static struct print_printer_profile first={
    .device_id=1,.name=L"Execute Fixture Printer",.width_tenth_mm=254,.length_tenth_mm=381,
    .left_tenth_mm=42,.top_tenth_mm=63,.right_tenth_mm=28,.bottom_tenth_mm=32,.x_dpi=18,.y_dpi=16,
};
static const struct print_printer_profile second={
    .device_id=2,.name=L"Other Fixture Printer",.width_tenth_mm=762,.length_tenth_mm=508,
    .left_tenth_mm=127,.top_tenth_mm=127,.right_tenth_mm=64,.bottom_tenth_mm=32,.x_dpi=24,.y_dpi=18,
};
static const struct print_printer_profile invalid={
    .device_id=3,.name=L"Invalid Fixture Printer",.width_tenth_mm=254,.length_tenth_mm=381,
    .left_tenth_mm=254,.x_dpi=18,.y_dpi=16,
};
static const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
    .biWidth=2,.biHeight=-2,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};

static BOOL caps(HDC h, int w, int hgt, int left, int top, int pw, int ph, int x, int y)
{
    RECT clip;
    return h && GetDeviceCaps(h,TECHNOLOGY)==DT_RASPRINTER &&
        GetDeviceCaps(h,PHYSICALWIDTH)==w && GetDeviceCaps(h,PHYSICALHEIGHT)==hgt &&
        GetDeviceCaps(h,PHYSICALOFFSETX)==left && GetDeviceCaps(h,PHYSICALOFFSETY)==top &&
        GetDeviceCaps(h,HORZRES)==pw && GetDeviceCaps(h,VERTRES)==ph &&
        GetDeviceCaps(h,LOGPIXELSX)==x && GetDeviceCaps(h,LOGPIXELSY)==y &&
        GetDeviceCaps(h,BITSPIXEL)==32 && GetDeviceCaps(h,PLANES)==1 &&
        !GetDeviceCaps(h,RASTERCAPS) && GetClipBox(h,&clip)==SIMPLEREGION &&
        !clip.left && !clip.top && clip.right==pw && clip.bottom==ph;
}

void start(void)
{
    CHECK(!CreateFixturePrinterDC(NULL) && !CreateFixturePrinterDC(&invalid),10);
    HDC a=CreateFixturePrinterDC(&first), b=CreateFixturePrinterDC(&second);
    CHECK(a!=b && caps(a,18,24,3,4,13,18,18,16) && caps(b,72,36,12,9,54,25,24,18),11);
    first.x_dpi=72;
    first.left_tenth_mm=0;
    CHECK(caps(a,18,24,3,4,13,18,18,16),12);

    HDC memory=CreateCompatibleDC(NULL);
    CHECK(memory && memory!=a && memory!=b && GetDeviceCaps(memory,TECHNOLOGY)!=DT_RASPRINTER &&
          GetDeviceCaps(memory,LOGPIXELSX)==96,13);
    void *pixels=NULL;
    HBITMAP bitmap=CreateDIBSection(memory,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    CHECK(bitmap && pixels && !SelectObject(a,bitmap) && caps(a,18,24,3,4,13,18,18,16),14);
    HGDIOBJ previous=SelectObject(memory,bitmap);
    COLORREF ink=RGB(17,42,199);
    CHECK(previous && SetPixel(memory,0,0,ink)==ink && GetPixel(memory,0,0)==ink,15);
    CHECK(SetPixel(a,0,0,ink)==CLR_INVALID && GetPixel(a,0,0)==CLR_INVALID,16);
    CHECK(SelectObject(memory,previous)==bitmap && DeleteObject(bitmap) && DeleteDC(memory),17);
    CHECK(!DeleteObject(a) && caps(a,18,24,3,4,13,18,18,16),21);
    CHECK(DeleteDC(a) && !DeleteDC(a) && !GetDeviceCaps(a,TECHNOLOGY),18);
    HDC c=CreateFixturePrinterDC(&second);
    CHECK(c && c!=a && LOWORD(c)==LOWORD(a) && caps(c,72,36,12,9,54,25,24,18) &&
          !DeleteDC(a) && !GetDeviceCaps(a,TECHNOLOGY),19);
    CHECK(caps(b,72,36,12,9,54,25,24,18) && DeleteDC(c) && DeleteDC(b),20);
    ExitProcess(42);
}
