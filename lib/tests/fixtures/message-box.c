#include <windows.h>

static unsigned transitions;
static LRESULT CALLBACK owner_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_ENABLE) {
        if (!!wp!=!!(transitions&1)) ExitProcess(61);
        transitions++;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void start(void)
{
    WNDCLASSW cls={.lpfnWndProc=owner_proc,.lpszClassName=L"Wine MessageBox owner"};
    ATOM atom=RegisterClassW(&cls);
    HWND owner=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Owner",WS_POPUP|WS_VISIBLE,10,10,120,90,
        NULL,NULL,NULL,NULL);
    if (!owner) ExitProcess(62);
    HKL (WINAPI *keyboard_layout)(DWORD)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetKeyboardLayout");
    DWORD locale=0;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_ILANGUAGE|LOCALE_RETURN_NUMBER,(WCHAR *)&locale,2) ||
        !locale || !keyboard_layout || (UINT_PTR)keyboard_layout(0)!=(DWORD)MAKELONG(locale,locale))
        ExitProcess(65);
    BOOL (WINAPI *metrics)(UINT,UINT,void *,UINT,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SystemParametersInfoForDpi");
    static ICONMETRICSW low={.cbSize=sizeof(low)}, high={.cbSize=sizeof(high)};
    static NONCLIENTMETRICSW frame={.cbSize=FIELD_OFFSET(NONCLIENTMETRICSW,iPaddedBorderWidth),
        .iPaddedBorderWidth=12345};
    if (!metrics || !metrics(SPI_GETICONMETRICS,0,&low,0,96) || !metrics(SPI_GETICONMETRICS,0,&high,0,192) ||
        low.iHorzSpacing!=75 || high.iHorzSpacing!=150 || low.lfFont.lfHeight==0 ||
        high.lfFont.lfHeight!=2*low.lfFont.lfHeight ||
        !metrics(SPI_GETNONCLIENTMETRICS,0,&frame,0,96) || frame.iBorderWidth!=1 ||
        frame.lfCaptionFont.lfWeight!=FW_BOLD || frame.iPaddedBorderWidth!=12345 ||
        metrics(SPI_GETWORKAREA,0,&frame,0,96)) ExitProcess(67);
    INT (WINAPI *box)(HWND,LPCWSTR,LPCWSTR,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"MessageBoxW");
    if (!box || box(owner,L"Choose a response.",L"Guest question",MB_YESNOCANCEL|MB_DEFBUTTON2)!=IDNO ||
        !IsWindowEnabled(owner) || transitions!=2) ExitProcess(63);
    BOOL (WINAPI *beep)(UINT)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"MessageBeep");
    if (!beep || !beep(MB_ICONEXCLAMATION)) ExitProcess(66);
    if (box(owner,L"Cancel with Escape.",NULL,MB_OKCANCEL)!=IDCANCEL ||
        !IsWindowEnabled(owner) || transitions!=4 || !DestroyWindow(owner)) ExitProcess(64);
    ExitProcess(42);
}
