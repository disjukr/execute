#include <windows.h>

__declspec(dllimport) HANDLE WINAPI AddFontMemResourceEx(PVOID,DWORD,PVOID,DWORD *);
__declspec(dllimport) BOOL WINAPI RemoveFontMemResourceEx(HANDLE);
static BYTE font_bytes[4096];
static HFONT face;
static HANDLE resource;

static void load_face(void)
{
    HANDLE file=CreateFileW(L"C:\\Fixture\\ExecuteMetrics.ttf",GENERIC_READ,FILE_SHARE_READ,
                            NULL,OPEN_EXISTING,0,NULL);
    DWORD bytes=0,count=0;
    LOGFONTW request={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET,
                      .lfQuality=ANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
    if (file==INVALID_HANDLE_VALUE || !ReadFile(file,font_bytes,sizeof(font_bytes),&bytes,NULL) ||
        !CloseHandle(file) || !(resource=AddFontMemResourceEx(font_bytes,bytes,NULL,&count)) ||
        count!=1 || !(face=CreateFontIndirectW(&request))) ExitProcess(1);
}

static void render_and_check(HDC dc)
{
    const COLORREF background=RGB(220,230,240);
    HBRUSH brush=CreateSolidBrush(background);
    HGDIOBJ old_brush=SelectObject(dc,brush),old_font=SelectObject(dc,face);
    if (!old_brush || !old_font || !PatBlt(dc,0,0,64,48,PATCOPY) ||
        !SetBkMode(dc,TRANSPARENT) || IntersectClipRect(dc,8,0,64,48)!=SIMPLEREGION)
        ExitProcess(2);
    if (!TextOutW(dc,4,4,L"A한",2)) ExitProcess(3);
    if (GetPixel(dc,7,21)!=background) ExitProcess(13);
    if (GetPixel(dc,8,21)!=RGB(0,0,0)) ExitProcess(14);
    if (GetPixel(dc,13,21)!=background) ExitProcess(15);
    if (GetPixel(dc,25,14)!=RGB(0,0,0)) ExitProcess(16);
    BOOL antialiased=FALSE;
    for (INT y=10;y<=18;y++)
        for (INT x=9;x<=19;x++) {
            COLORREF color=GetPixel(dc,x,y);
            if (color!=background && color!=RGB(0,0,0) && color!=CLR_INVALID) antialiased=TRUE;
        }
    if (!antialiased || SelectClipRgn(dc,NULL)!=SIMPLEREGION ||
        SetBkMode(dc,OPAQUE)!=TRANSPARENT || !TextOutW(dc,36,4,L" ",1) ||
        GetPixel(dc,38,8)!=RGB(255,255,255)) ExitProcess(4);

    if (TextOutW(dc,45,4,L"AZ",2) || GetPixel(dc,50,15)!=background ||
        GetPixel(dc,58,20)!=background ||
        SelectObject(dc,old_font)!=face || SelectObject(dc,old_brush)!=brush ||
        !DeleteObject(brush)) ExitProcess(5);
}

#ifdef EXECUTE_GDI_TEXT_WINDOW
static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_KEYDOWN && wp=='Q') {
        if (!DeleteObject(face) || !RemoveFontMemResourceEx(resource)) ExitProcess(11);
        ExitProcess(42);
    }
    if (msg!=WM_PAINT) return DefWindowProcW(hwnd,msg,wp,lp);
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    if (!dc) ExitProcess(7);
    render_and_check(dc);
    if (!EndPaint(hwnd,&paint)) ExitProcess(8);
    return 0;
}
#endif

void start(void)
{
    load_face();
#ifdef EXECUTE_GDI_TEXT_WINDOW
    WNDCLASSW cls={.lpfnWndProc=window_proc,.lpszClassName=L"ExecuteGdiFontFixture"};
    if (!RegisterClassW(&cls) || !CreateWindowExW(0,cls.lpszClassName,L"TrueType Guest",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,20,20,104,102,NULL,NULL,NULL,NULL)) ExitProcess(7);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(8);
#else
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=64,.biHeight=48,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    HGDIOBJ prior=SelectObject(dc,bitmap);
    if (!dc || !bitmap || !bits || !prior) ExitProcess(6);
    render_and_check(dc);
    const DWORD *pixels=bits;
    if ((pixels[(47-21)*64+8]&0x00ffffff) ||
        (pixels[(47-21)*64+13]&0x00ffffff)!=0xdce6f0 ||
        SelectObject(dc,prior)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(dc) ||
        !DeleteObject(face) || !RemoveFontMemResourceEx(resource)) ExitProcess(9);
    ExitProcess(42);
#endif
}
