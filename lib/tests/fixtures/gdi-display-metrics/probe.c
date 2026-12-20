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

#ifdef SCREEN_DC
static HDESK desktop;

static DWORD WINAPI release_from_peer(void *display)
{
    CHECK(GetThreadDesktop(GetCurrentThreadId())==desktop && SetThreadDesktop(desktop),45);
    return ReleaseDC(NULL,display);
}

static LRESULT CALLBACK default_size_procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void check_default_window_sizes(void)
{
    WNDCLASSW cls={.lpfnWndProc=default_size_procedure,.lpszClassName=L"Default size probe"};
    CHECK(RegisterClassW(&cls),33);
    const DWORD style=WS_OVERLAPPEDWINDOW;
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"Default size",style,
        CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,NULL,NULL,NULL,NULL);
    RECT rect;
    CHECK(window,34);
    CHECK(SetThreadDesktop(desktop) && GetThreadDesktop(GetCurrentThreadId())==desktop,46);
    CHECK(GetWindowRect(window,&rect) && rect.left==0 && rect.top==0,36);
    CHECK(rect.right==EXPECT_WIDTH*3/4 && rect.bottom==EXPECT_HEIGHT*3/4,37);
    CHECK(DestroyWindow(window),38);
    window=CreateWindowExW(0,cls.lpszClassName,L"Default height",style,
        20,30,140,CW_USEDEFAULT,NULL,NULL,NULL,NULL);
    CHECK(window && GetWindowRect(window,&rect) && rect.left==20 && rect.top==30 &&
          rect.right==160 && rect.bottom==EXPECT_HEIGHT*3/4 && DestroyWindow(window),35);
}
#endif

void start(void)
{
#ifdef SCREEN_DC
    CHECK(GetSystemMetrics(SM_CXSCREEN)==EXPECT_WIDTH && GetSystemMetrics(SM_CYSCREEN)==EXPECT_HEIGHT,14);
    CHECK(GetSystemMetrics(SM_CXEDGE)==2 && GetSystemMetrics(SM_CYEDGE)==2,39);
    CHECK(GetSystemMetricsForDpi(SM_CXEDGE,96)==2 && GetSystemMetricsForDpi(SM_CYEDGE,96)==2,40);
    CHECK(GetSystemMetricsForDpi(SM_CXEDGE,192)==2 && GetSystemMetricsForDpi(SM_CYEDGE,192)==2,41);
    SetLastError(ERROR_SUCCESS);
    CHECK(GetSystemMetrics(SM_CXPADDEDBORDER)==4 && GetSystemMetricsForDpi(SM_CXPADDEDBORDER,192)==8 &&
          GetSystemMetrics(SM_CYCAPTION)==23 && GetSystemMetricsForDpi(SM_CYCAPTION,192)==46 &&
          GetLastError()==ERROR_SUCCESS,43);
    CHECK(GetSystemMetrics(SM_CXDOUBLECLK)==4 && GetSystemMetricsForDpi(SM_CYDOUBLECLK,192)==4,53);
    CHECK(GetSystemMetrics(SM_CXVSCROLL)==17 && GetSystemMetrics(SM_CYHSCROLL)==17 &&
          GetSystemMetricsForDpi(SM_CXHTHUMB,192)==34 && GetSystemMetricsForDpi(SM_CYVTHUMB,192)==34 &&
          GetSystemMetricsForDpi(SM_CYVSCROLL,144)==26 && GetSystemMetricsForDpi(SM_CXHSCROLL,144)==26,54);
    desktop=GetThreadDesktop(GetCurrentThreadId());
    HWND desktop_window=GetDesktopWindow();
    CHECK(desktop && desktop_window && desktop!=(HDESK)desktop_window &&
          GetThreadDesktop(GetCurrentThreadId())==desktop && SetThreadDesktop(desktop),44);
    CHECK(!GetThreadDesktop(0) && GetLastError()==ERROR_INVALID_PARAMETER,47);
    CHECK(!SetThreadDesktop((HDESK)desktop_window) && GetLastError()==ERROR_INVALID_HANDLE,48);
    CHECK(!SetThreadDesktop(NULL) && GetLastError()==ERROR_INVALID_HANDLE,49);
    HDC display=GetDC(NULL);
#else
    static const DEVMODEW mode={.dmSize=sizeof(mode)};
    CHECK(!CreateDCW(NULL,NULL,NULL,NULL),10);
    CHECK(!CreateDCW(L"WINSPOOL",L"Fixture Printer",NULL,NULL),11);
    CHECK(!CreateDCW(L"DISPLAY",L"\\\\.\\DISPLAY99",NULL,NULL),12);
    CHECK(!CreateDCW(L"DISPLAY",NULL,NULL,&mode),13);
    CHECK(!CreateDCW(L"DISPLAY_extra",NULL,NULL,NULL),14);
    HDC display=CreateDCW(L"dIsPlAy",NULL,L"ignored",NULL);
#endif
#ifdef EXPECT_CREATE_DISPLAY_UNAVAILABLE
    CHECK(!display,15);
    ExitProcess(42);
#endif
    if (!EXPECT_WIDTH || !EXPECT_HEIGHT) {
        CHECK(!display,15);
        ExitProcess(42);
    }
    CHECK(display && geometry(display),20);
#ifdef SCREEN_DC
    HDC second=GetDC(NULL);
#else
    HDC second=CreateDCW(L"DISPLAY",NULL,NULL,NULL);
#endif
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

#ifdef SCREEN_DC
    DWORD worker_result=1;
    DWORD peer_tid;
    HANDLE worker=CreateThread(NULL,0,release_from_peer,display,CREATE_SUSPENDED,&peer_tid);
    CHECK(worker && GetThreadDesktop(peer_tid)==desktop,50);
    CHECK(!SetThreadDesktop((HDESK)worker) && GetLastError()==ERROR_INVALID_HANDLE && ResumeThread(worker)==1,51);
    CHECK(worker && WaitForSingleObject(worker,5000)==WAIT_OBJECT_0 &&
          GetExitCodeThread(worker,&worker_result) && !worker_result,29);
    CHECK(!GetThreadDesktop(peer_tid) && GetLastError()==ERROR_INVALID_PARAMETER && CloseHandle(worker),52);
    CHECK(!DeleteDC(display) && !DeleteObject(display) && !ReleaseDC((HWND)1,display),30);
    CHECK(geometry(display) && ReleaseDC(NULL,display)==1 && !ReleaseDC(NULL,display) &&
          !GetDeviceCaps(display,HORZRES),31);
    CHECK(geometry(second) && ReleaseDC(NULL,second)==1,32);
    check_default_window_sizes();
#else
    CHECK(DeleteDC(display) && !DeleteDC(display),30);
    CHECK(geometry(second) && DeleteDC(second),31);
#endif
    ExitProcess(42);
}
