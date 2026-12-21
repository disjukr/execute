#define UNICODE
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>

enum { WIDTH=80, HEIGHT=24, HOT=0x200 };
static DWORD *pixels;
static HANDLE capture;
static HDC dc;
static int clicks, drawn;
static WPARAM changed, updated;
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_CHANGEUISTATE) changed=w;
    if (msg==WM_UPDATEUISTATE) updated=w;
    if (msg==WM_DRAWITEM) {
        DRAWITEMSTRUCT *d=(void *)l;
        HBRUSH brush=CreateSolidBrush(RGB(4,119,168));
        FillRect(d->hDC,&d->rcItem,brush);
        DeleteObject(brush);
        drawn++;
        return TRUE;
    }
    if (msg==WM_COMMAND && HIWORD(w)==BN_CLICKED) clicks++;
    return DefWindowProcW(hwnd,msg,w,l);
}

static void reset(void)
{
    for (int i=0;i<WIDTH*HEIGHT;i++) pixels[i]=0xf0f0f0;
}

static void output(void)
{
    DWORD bytes=0;
    CHECK(WriteFile(capture,pixels,WIDTH*HEIGHT*4,&bytes,NULL) &&
        bytes==WIDTH*HEIGHT*4,10);
}

static void check_theme(HWND window)
{
    RECT rect={0,0,WIDTH,HEIGHT},content,clip={2,2,WIDTH/2,HEIGHT/2};
    CHECK(IsThemeActive() && IsAppThemed(),11);
    HTHEME h=OpenThemeDataForDpi(window,L"Missing;BUTTON",144);
    HTHEME other=OpenThemeDataForDpi(window,L"button",144);
    CHECK(h && h==other && GetWindowTheme(window)==h && CloseThemeData(h)==S_OK,12);
    CHECK(IsThemePartDefined(h,BP_PUSHBUTTON,0) && !IsThemePartDefined(h,BP_PUSHBUTTON,PBS_HOT) &&
        IsThemePartDefined(h,BP_PUSHBUTTON,PBS_DISABLED) && !IsThemePartDefined(h,999,0) &&
        IsThemeBackgroundPartiallyTransparent(h,BP_PUSHBUTTON,1),13);
    SIZE size={0};
    MARGINS m={0};
    CHECK(GetThemePartSize(h,dc,1,1,NULL,TS_MIN,&size)==S_OK && size.cx==6 && size.cy==6 &&
        GetThemePartSize(h,dc,1,1,&rect,TS_TRUE,&size)==S_OK && size.cx==13 && size.cy==11 &&
        GetThemePartSize(h,dc,1,1,&rect,TS_DRAW,&size)==S_OK && size.cx==WIDTH && size.cy==HEIGHT &&
        GetThemeMargins(h,dc,1,1,TMT_SIZINGMARGINS,NULL,&m)==S_OK && m.cxRightWidth==6 && m.cyTopHeight==5,14);
    CHECK(GetThemeBackgroundContentRect(h,dc,1,1,&rect,&content)==S_OK && content.left==3 &&
        content.top==3 && content.right==WIDTH-3 && content.bottom==HEIGHT-3 &&
        GetThemeBackgroundExtent(h,dc,1,1,&content,&content)==S_OK && EqualRect(&rect,&content),15);
    DWORD ms=77;
    CHECK(GetThemeTransitionDuration(h,1,1,2,TMT_TRANSITIONDURATIONS,&ms)==S_OK && ms==225 &&
        GetThemeTransitionDuration(h,1,5,6,TMT_TRANSITIONDURATIONS,&ms)==S_OK && ms==1000,16);
    COLORREF color=99;
    CHECK(GetThemeColor(h,1,1,TMT_FILLCOLOR,&color)==HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && color==99 &&
        GetThemeColor(h,1,4,TMT_TEXTCOLOR,&color)==S_OK && color==RGB(131,131,131),17);
    reset();
    CHECK(DrawThemeBackground(h,dc,1,2,&rect,&clip)==S_OK &&
        GetPixel(dc,1,10)==RGB(240,240,240) && GetPixel(dc,12,10)==RGB(224,238,249) &&
        GetPixel(dc,40,10)==RGB(240,240,240) && GetPixel(dc,12,12)==RGB(240,240,240),18);
    for (int state=1;state<=6;state++) {
        reset();
        CHECK(DrawThemeBackground(h,dc,1,state,&rect,NULL)==S_OK,19);
        output();
    }
    SetTextColor(dc,RGB(17,31,47));
    SetBkMode(dc,OPAQUE);
    DTTOPTS opts={.dwSize=sizeof(opts),.dwFlags=DTT_TEXTCOLOR,.crText=RGB(80,30,190)};
    CHECK(DrawThemeTextEx(h,dc,1,1,L"Open",-1,DT_CENTER|DT_SINGLELINE|DT_VCENTER,&rect,&opts)==S_OK &&
        GetTextColor(dc)==RGB(17,31,47) && GetBkMode(dc)==OPAQUE,20);
    CHECK(GetThemeTextExtent(h,dc,1,1,L"Open",-1,DT_SINGLELINE,&rect,&content)==S_OK &&
        content.right>0 && content.bottom>0,21);
    CHECK(CloseThemeData(other)==S_OK && CloseThemeData(h)==E_HANDLE &&
        DrawThemeBackground(h,dc,1,1,&rect,NULL)==E_HANDLE &&
        GetThemeColor(h,1,4,TMT_TEXTCOLOR,&color)==E_HANDLE,22);
    HTHEME fresh=OpenThemeDataForDpi(NULL,L"Button",144);
    CHECK(fresh && fresh!=h && CloseThemeData(fresh)==S_OK,23);
}

static DWORD print_button(HWND button)
{
    reset();
    SendMessageW(button,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT|PRF_ERASEBKGND);
    return pixels[WIDTH*10+1]&0xffffff;
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,.lpszClassName=L"ButtonFixture"};
    CHECK(RegisterClassW(&cls),1);
    HWND window=CreateWindowW(cls.lpszClassName,L"",WS_POPUP,0,0,400,240,NULL,NULL,instance,NULL);
    CHECK(window,2);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=WIDTH,.biHeight=-HEIGHT,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    dc=CreateCompatibleDC(NULL);
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    HBITMAP old=SelectObject(dc,dib);
    CHECK(old && pixels,3);
    capture=CreateFileW(L"C:\\Apps\\buttons.bgra",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    CHECK(capture!=INVALID_HANDLE_VALUE,4);
    check_theme(window);

    ACTCTX_SECTION_KEYED_DATA section={.cbSize=sizeof(section)};
    CHECK(FindActCtxSectionStringW(0,NULL,ACTIVATION_CONTEXT_SECTION_WINDOW_CLASS_REDIRECTION,
        L"Button",&section) && section.ulAssemblyRosterIndex==2,24);
    HWND button=CreateWindowW(L"Button",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,WIDTH,HEIGHT,window,(HMENU)1,instance,NULL);
    CHECK(button && GetWindowTheme(button),25);
    CHECK(print_button(button)==0xd0d0d0,26);
    output();
    SendMessageW(button,WM_MOUSEMOVE,0,MAKELPARAM(7,9));
    CHECK((SendMessageW(button,BM_GETSTATE,0,0)&HOT) && print_button(button)==0x0078d4,27);
    output();
    SendMessageW(button,WM_MOUSELEAVE,0,0);
    CHECK(!(SendMessageW(button,BM_GETSTATE,0,0)&HOT),28);
    SendMessageW(button,BM_SETSTATE,TRUE,0);
    CHECK(print_button(button)==0x005499,29);
    output();
    SendMessageW(button,BM_SETSTATE,FALSE,0);
    EnableWindow(button,FALSE);
    CHECK(print_button(button)==0xe9e9e9,30);
    output();
    EnableWindow(button,TRUE);
    SendMessageW(button,BM_SETSTYLE,BS_DEFPUSHBUTTON,FALSE);
    CHECK(print_button(button)==0x0078d4,31);
    output();
    SendMessageW(button,BM_SETSTYLE,BS_PUSHBUTTON,FALSE);
    SetFocus(button);
    CHECK(GetActiveWindow()==window && GetFocus()==button && !IsWindowVisible(window) &&
        (SendMessageW(button,BM_GETSTATE,0,0)&BST_FOCUS),32);
    print_button(button);
    CHECK(GetPixel(dc,4,3)==RGB(13,13,13),40);
    output();
    SendMessageW(button,WM_CHANGEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS|UISF_HIDEACCEL),0);
    print_button(button);
    CHECK(changed==MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS|UISF_HIDEACCEL) && updated==changed,45);
    CHECK(SendMessageW(window,WM_QUERYUISTATE,0,0)&UISF_HIDEACCEL,41);
    CHECK(SendMessageW(button,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS,43);
    CHECK(GetPixel(dc,4,3)==RGB(253,253,253),44);
    SendMessageW(window,WM_UPDATEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS|UISF_HIDEACCEL),0);
    SendMessageW(button,WM_KEYDOWN,VK_SPACE,0);
    CHECK(SendMessageW(button,BM_GETSTATE,0,0)==0x2c && GetCapture()==button,33);
    SendMessageW(button,WM_KEYUP,VK_SPACE,0);
    CHECK(clicks==1 && GetCapture()!=button,34);
    SendMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,0);
    SendMessageW(button,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(WIDTH,0));
    SendMessageW(button,WM_LBUTTONUP,0,MAKELPARAM(WIDTH,0));
    CHECK(clicks==1,35);
    SendMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,0);
    SendMessageW(button,WM_LBUTTONUP,0,MAKELPARAM(WIDTH-1,HEIGHT-1));
    CHECK(clicks==2,36);
    SetFocus(NULL);
    CHECK(SetWindowTheme(button,L"",L"")==S_OK && !GetWindowTheme(button) && !OpenThemeData(button,L"Button") &&
        print_button(button)!=0xd0d0d0,37);
    CHECK(SetWindowTheme(button,NULL,NULL)==S_OK && GetWindowTheme(button) && print_button(button)==0xd0d0d0,38);
    HWND owner=CreateWindowW(L"Button",L"",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,0,40,WIDTH,HEIGHT,window,(HMENU)2,instance,NULL);
    CHECK(owner && print_button(owner)==0x0477a8 && drawn,39);
    CloseHandle(capture);
    DestroyWindow(window);
    SelectObject(dc,old);
    DeleteObject(dib);
    DeleteDC(dc);
    ExitProcess(42);
}
