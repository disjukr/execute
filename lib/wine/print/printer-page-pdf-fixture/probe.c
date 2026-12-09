#include "../printer-profile.h"

__declspec(dllimport) HDC WINAPI CreateFixturePrinterDC(const struct print_printer_profile *);
__declspec(dllimport) BOOL WINAPI BeginFixturePrinterPage(HDC);
__declspec(dllimport) BOOL WINAPI EndFixturePrinterPage(HDC,void *,DWORD);
#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

static const struct print_printer_profile profile={
    .device_id=1,.name=L"Execute Authored PDF Fixture",.width_tenth_mm=254,.length_tenth_mm=381,
    .left_tenth_mm=42,.top_tenth_mm=63,.right_tenth_mm=28,.bottom_tenth_mm=32,.x_dpi=18,.y_dpi=16,
};
enum { width=13, height=18 };
static struct {
    DWORD width, height, stride, dpi_x, dpi_y;
    BYTE page[width*height*4];
} packet;
_Static_assert(sizeof(packet)==20+width*height*4, "Fixed fixture receipt layout");

static void capture_page(HDC printer,LPCWSTR name,COLORREF ink,int top,int bottom)
{
    CHECK(BeginFixturePrinterPage(printer) && GetPixel(printer,3,top)==RGB(255,255,255),11);
    HBRUSH brush=CreateSolidBrush(ink);
    HGDIOBJ original=SelectObject(printer,brush);
    CHECK(brush && original && SelectClipRgn(printer,NULL)==SIMPLEREGION &&
          IntersectClipRect(printer,2,top,10,bottom)==SIMPLEREGION &&
          PatBlt(printer,-3,-3,width+6,height+6,PATCOPY),12);
    CHECK(GetPixel(printer,3,top)==ink && GetPixel(printer,1,top)==RGB(255,255,255),13);
    packet.width=GetDeviceCaps(printer,HORZRES);
    packet.height=GetDeviceCaps(printer,VERTRES);
    packet.stride=packet.width*4;
    packet.dpi_x=GetDeviceCaps(printer,LOGPIXELSX);
    packet.dpi_y=GetDeviceCaps(printer,LOGPIXELSY);
    CHECK(packet.width==width && packet.height==height && packet.stride*height==sizeof(packet.page) &&
          EndFixturePrinterPage(printer,packet.page,sizeof(packet.page)) &&
          GetPixel(printer,3,top)==CLR_INVALID,14);
    CHECK(SelectObject(printer,original)==brush && DeleteObject(brush),15);

    /* Only these fixed names are caught by the harness in memory. Nothing
       here opens a host file, exports a pointer or asks Windows to print. */
    HANDLE file=CreateFileW(name,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    DWORD written=0;
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,&packet,sizeof(packet),&written,NULL) &&
          written==sizeof(packet) && CloseHandle(file),16);
}

void start(void)
{
    HDC printer=CreateFixturePrinterDC(&profile);
    CHECK(printer && GetDeviceCaps(printer,TECHNOLOGY)==DT_RASPRINTER &&
          GetDeviceCaps(printer,PHYSICALWIDTH)==18 && GetDeviceCaps(printer,PHYSICALHEIGHT)==24,10);
    capture_page(printer,L"C:\\Fixtures\\private-print-page-one.bin",RGB(0,0,255),2,8);
    capture_page(printer,L"C:\\Fixtures\\private-print-page-two.bin",RGB(255,0,0),10,16);
    CHECK(DeleteDC(printer),17);
    ExitProcess(42);
}
