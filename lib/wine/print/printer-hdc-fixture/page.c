#include "../printer-profile.h"

__declspec(dllimport) HDC WINAPI CreateFixturePrinterDC(const struct print_printer_profile *);
__declspec(dllimport) BOOL WINAPI BeginFixturePrinterPage(HDC);
__declspec(dllimport) BOOL WINAPI EndFixturePrinterPage(HDC,void *,DWORD);

#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

enum { width=13, height=18 };
static DWORD first[width*height], second[width*height];
static const struct print_printer_profile profile={
    .device_id=1,.name=L"Page Fixture Printer",.width_tenth_mm=254,.length_tenth_mm=381,
    .left_tenth_mm=42,.top_tenth_mm=63,.right_tenth_mm=28,.bottom_tenth_mm=32,.x_dpi=18,.y_dpi=16,
};
static const struct print_printer_profile oversized={
    .device_id=2,.name=L"Large Metrics Only",.width_tenth_mm=2540,.length_tenth_mm=2540,
    .x_dpi=200,.y_dpi=200,
};

void start(void)
{
    HDC printer=CreateFixturePrinterDC(&profile);
    HDC memory=CreateCompatibleDC(NULL), large=CreateFixturePrinterDC(&oversized);
    CHECK(printer && memory && large && GetDeviceCaps(large,PHYSICALWIDTH)==2000 &&
          !BeginFixturePrinterPage(large) && DeleteDC(large),10);
    CHECK(!BeginFixturePrinterPage(memory) && DeleteDC(memory),11);
    CHECK(GetPixel(printer,0,0)==CLR_INVALID &&
          !EndFixturePrinterPage(printer,first,sizeof(first)),12);

    HBRUSH ink=CreateSolidBrush(RGB(24,88,208));
    HGDIOBJ brush=SelectObject(printer,ink);
    CHECK(ink && brush && BeginFixturePrinterPage(printer) &&
          !BeginFixturePrinterPage(printer) && GetPixel(printer,0,0)==RGB(255,255,255),13);
    CHECK(IntersectClipRect(printer,2,3,10,12)==SIMPLEREGION &&
          PatBlt(printer,-2,-2,width+4,height+4,PATCOPY),14);
    CHECK(GetPixel(printer,3,4)==RGB(24,88,208) && GetPixel(printer,1,4)==RGB(255,255,255),15);
    CHECK(EndFixturePrinterPage(printer,first,sizeof(first)),16);
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
        DWORD expected=x>=2 && x<10 && y>=3 && y<12 ? 0x1858d0 : 0xffffff;
        CHECK((first[y*width+x]&0xffffff)==expected,17);
    }
    CHECK(GetPixel(printer,3,4)==CLR_INVALID &&
          !PatBlt(printer,3,4,1,1,PATCOPY) &&
          !EndFixturePrinterPage(printer,second,sizeof(second)),18);

    CHECK(BeginFixturePrinterPage(printer) && GetPixel(printer,3,4)==RGB(255,255,255) &&
          EndFixturePrinterPage(printer,second,sizeof(second)),19);
    for (int i=0;i<width*height;++i) CHECK((second[i]&0xffffff)==0xffffff,20);
    CHECK((first[4*width+3]&0xffffff)==0x1858d0,21);
    CHECK(SelectObject(printer,brush)==ink && DeleteObject(ink) &&
          BeginFixturePrinterPage(printer) && DeleteDC(printer) && !DeleteDC(printer),22);
    ExitProcess(42);
}
