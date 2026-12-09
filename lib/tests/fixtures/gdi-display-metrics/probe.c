#include <windows.h>

#define CHECK(test, failure) do { if (!(test)) ExitProcess(failure); } while (0)

static BOOL geometry(HDC display)
{
    RECT clip;
    return GetDeviceCaps(display,TECHNOLOGY)==DT_RASDISPLAY &&
           GetDeviceCaps(display,HORZRES)==EXPECT_WIDTH &&
           GetDeviceCaps(display,VERTRES)==EXPECT_HEIGHT &&
           GetDeviceCaps(display,DESKTOPHORZRES)==EXPECT_WIDTH &&
           GetDeviceCaps(display,DESKTOPVERTRES)==EXPECT_HEIGHT &&
           !GetDeviceCaps(display,RASTERCAPS) &&
           GetDeviceCaps(display,BITSPIXEL)==32 &&
           GetDeviceCaps(display,LOGPIXELSX)==96 &&
           GetClipBox(display,&clip)==SIMPLEREGION &&
           !clip.left && !clip.top && clip.right==EXPECT_WIDTH && clip.bottom==EXPECT_HEIGHT;
}

void start(void)
{
    static const DEVMODEW mode={.dmSize=sizeof(mode)};
    CHECK(!CreateDCW(NULL,NULL,NULL,NULL),10);
    CHECK(!CreateDCW(L"WINSPOOL",L"Fixture Printer",NULL,NULL),11);
    CHECK(!CreateDCW(L"DISPLAY",L"\\\\.\\DISPLAY99",NULL,NULL),12);
    CHECK(!CreateDCW(L"DISPLAY",NULL,NULL,&mode),13);
    CHECK(!CreateDCW(L"DISPLAY_extra",NULL,NULL,NULL),14);
    HDC display=CreateDCW(L"dIsPlAy",NULL,L"ignored",NULL);
    if (!EXPECT_WIDTH || !EXPECT_HEIGHT) {
        CHECK(!display,15);
        ExitProcess(42);
    }
    CHECK(display && geometry(display),20);
    HDC second=CreateDCW(L"DISPLAY",NULL,NULL,NULL);
    CHECK(second && second!=display && geometry(second),21);

    HDC memory=CreateCompatibleDC(display);
    CHECK(memory && memory!=display,22);
    static const BITMAPINFO image={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *pixels=NULL;
    HBITMAP dib=CreateDIBSection(memory,&image,DIB_RGB_COLORS,&pixels,NULL,0);
    CHECK(dib && pixels,23);
    CHECK(!SelectObject(display,dib) && geometry(display),24);
    HGDIOBJ previous=SelectObject(memory,dib);
    const COLORREF ink=RGB(7,77,207);
    CHECK(previous && SetPixel(memory,0,0,ink)==ink && GetPixel(memory,0,0)==ink,25);
    CHECK(SetPixel(display,0,0,ink)==CLR_INVALID && GetPixel(display,0,0)==CLR_INVALID,27);
    CHECK(SelectObject(memory,previous)==dib && DeleteObject(dib) && DeleteDC(memory),26);

    CHECK(DeleteDC(display) && !DeleteDC(display),30);
    CHECK(geometry(second) && DeleteDC(second),31);
    ExitProcess(42);
}
