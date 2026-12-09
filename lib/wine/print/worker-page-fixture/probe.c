#include "../printer-profile.h"

__declspec(dllimport) HDC WINAPI CreateFixturePrinterDC(const struct print_printer_profile *);
__declspec(dllimport) BOOL WINAPI BeginFixturePrinterPage(HDC);
__declspec(dllimport) BOOL WINAPI EndFixturePrinterPage(HDC,void *,DWORD);
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)
#define FIXTURE_PRINT_PAGE 0x50504731u
#define FIXTURE_UNAVAILABLE 120u

static const struct print_printer_profile profile={
    .device_id=1,.name=L"Private Worker Page Fixture",.width_tenth_mm=254,.length_tenth_mm=381,
    .left_tenth_mm=42,.top_tenth_mm=63,.right_tenth_mm=28,.bottom_tenth_mm=32,.x_dpi=18,.y_dpi=16,
};
static struct {
    DWORD width,height,stride,dpi_x,dpi_y;
    BYTE bgrx[13*18*4];
} receipt;
_Static_assert(sizeof(receipt)==956,"Exact one-page fixture record");

void start(void)
{
    HDC printer=CreateFixturePrinterDC(&profile);
    CHECK(printer && BeginFixturePrinterPage(printer) && GetDeviceCaps(printer,TECHNOLOGY)==DT_RASPRINTER,10);
    HBRUSH brush=CreateSolidBrush(RGB(0,0,255));
    HGDIOBJ previous=SelectObject(printer,brush);
    CHECK(brush && previous && IntersectClipRect(printer,2,2,10,8)==SIMPLEREGION &&
          PatBlt(printer,-2,-2,17,22,PATCOPY) &&
          GetPixel(printer,4,4)==RGB(0,0,255) &&
          GetPixel(printer,1,4)==RGB(255,255,255),11);
    receipt.width=GetDeviceCaps(printer,HORZRES);
    receipt.height=GetDeviceCaps(printer,VERTRES);
    receipt.stride=receipt.width*4;
    receipt.dpi_x=GetDeviceCaps(printer,LOGPIXELSX);
    receipt.dpi_y=GetDeviceCaps(printer,LOGPIXELSY);
    CHECK(receipt.width==13 && receipt.height==18 &&
          EndFixturePrinterPage(printer,receipt.bgrx,sizeof(receipt.bgrx)) &&
          SelectObject(printer,previous)==brush && DeleteObject(brush) && DeleteDC(printer),12);
    unsigned status=GuiRequest(NULL,FIXTURE_PRINT_PAGE,0,(unsigned *)&receipt);
    ExitProcess(status==0 ? 42 : status==FIXTURE_UNAVAILABLE ? 43 : 44);
}
