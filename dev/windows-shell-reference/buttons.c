// Local reference measurements only. Renders exclusively into memory DCs.
#define WINVER 0x0a00
#define _WIN32_WINNT 0x0a00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <stdio.h>
#include <stdlib.h>

static void fail(const char *what)
{
    fprintf(stderr, "%s failed (%lu)\n", what, GetLastError());
    exit(1);
}

struct surface {
    int width, height;
    HDC dc;
    HBITMAP dib;
    HGDIOBJ old;
    DWORD *pixels;
};

static struct surface surface(int width, int height)
{
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
        .biHeight=-height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    struct surface s={.width=width,.height=height,.dc=CreateCompatibleDC(NULL)};
    s.dib=CreateDIBSection(s.dc,&info,DIB_RGB_COLORS,(void **)&s.pixels,NULL,0);
    if (!s.dib) fail("CreateDIBSection");
    s.old=SelectObject(s.dc,s.dib);
    return s;
}

static void clear(struct surface s,DWORD rgb)
{
    GdiFlush();
    for (int i=0;i<s.width*s.height;i++) s.pixels[i]=rgb;
}

static void save(struct surface s,const char *name)
{
    char path[256];
    GdiFlush();
    snprintf(path,sizeof(path),"%s-%dx%d.bgra",name,s.width,s.height);
    FILE *out=fopen(path,"wb");
    if (!out || fwrite(s.pixels,4,s.width*s.height,out)!=(size_t)s.width*s.height || fclose(out)) fail(path);
}

static void dispose(struct surface s)
{
    SelectObject(s.dc,s.old);
    DeleteObject(s.dib);
    DeleteDC(s.dc);
}

static void logtext(const WCHAR *str)
{
    char bytes[2048];
    if (WideCharToMultiByte(CP_UTF8,0,str,-1,bytes,sizeof(bytes),NULL,NULL)) fputs(bytes,stdout);
}

static void measure(int dpi,int part,int state,HTHEME theme,struct surface s)
{
    RECT bounds={0,0,s.width,s.height}, content={0};
    printf("part %d %d %d defined=%d transparent=%d",dpi,part,state,
        IsThemePartDefined(theme,part,state),IsThemeBackgroundPartiallyTransparent(theme,part,state));
    for (int mode=TS_MIN;mode<=TS_DRAW;mode++) {
        SIZE size={0};
        HRESULT hr=GetThemePartSize(theme,s.dc,part,state,&bounds,mode,&size);
        printf(" size%d=%lx/%ld,%ld",mode,hr,size.cx,size.cy);
    }
    HRESULT hr=GetThemeBackgroundContentRect(theme,s.dc,part,state,&bounds,&content);
    printf(" content=%lx/%ld,%ld,%ld,%ld",hr,content.left,content.top,
        bounds.right-content.right,bounds.bottom-content.bottom);
    for (int prop=TMT_SIZINGMARGINS;prop<=TMT_CAPTIONMARGINS;prop++) {
        MARGINS m={0};
        hr=GetThemeMargins(theme,s.dc,part,state,prop,NULL,&m);
        printf(" m%d=%lx/%d,%d,%d,%d",prop,hr,m.cxLeftWidth,m.cyTopHeight,m.cxRightWidth,m.cyBottomHeight);
    }
    int colors[]={TMT_TEXTCOLOR,TMT_BORDERCOLOR,TMT_FILLCOLOR,TMT_FILLCOLORHINT,TMT_BORDERCOLORHINT,TMT_TEXTCOLORHINT};
    for (size_t i=0;i<ARRAYSIZE(colors);i++) {
        COLORREF color=0;
        hr=GetThemeColor(theme,part,state,colors[i],&color);
        printf(" c%d=%lx/%02x%02x%02x",colors[i],hr,GetRValue(color),GetGValue(color),GetBValue(color));
    }
    int props[]={TMT_BGTYPE,TMT_SIZINGTYPE,TMT_GLYPHTYPE,TMT_BORDERSIZE,TMT_ROUNDCORNERWIDTH,
                 TMT_ROUNDCORNERHEIGHT,TMT_IMAGECOUNT,TMT_MINDPI1,TMT_MINDPI2,TMT_MINDPI3};
    for (size_t i=0;i<ARRAYSIZE(props);i++) {
        int value=0;
        hr=props[i]>=4000 ? GetThemeEnumValue(theme,part,state,props[i],&value) :
            GetThemeInt(theme,part,state,props[i],&value);
        printf(" p%d=%lx/%d",props[i],hr,value);
    }
    LOGFONTW font={0};
    hr=GetThemeFont(theme,s.dc,part,state,TMT_FONT,&font);
    printf(" font=%lx/%ld,",hr,font.lfHeight);
    logtext(font.lfFaceName);
    printf(" transition=");
    for (int to=1;to<=6;to++) {
        DWORD ms=0;
        hr=GetThemeTransitionDuration(theme,part,state,to,TMT_TRANSITIONDURATIONS,&ms);
        printf("%s%lx/%lu",to==1?"":",",hr,ms);
    }
    putchar('\n');
}

static void theme_samples(HWND parent,int dpi)
{
    HTHEME (WINAPI *open)(HWND,LPCWSTR,UINT)=(void *)GetProcAddress(GetModuleHandleW(L"uxtheme.dll"),"OpenThemeDataForDpi");
    if (!open) fail("OpenThemeDataForDpi");
    HTHEME theme=open(parent,L"BUTTON",dpi);
    if (!theme) { printf("open %d failed=%lx\n",dpi,GetLastError()); return; }
    struct surface s=surface(MulDiv(80,dpi,96),MulDiv(24,dpi,96));
    RECT rect={0,0,s.width,s.height};
    NONCLIENTMETRICSW metrics={.cbSize=sizeof(metrics)};
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,dpi)) fail("metrics");
    LOGFONTW *lf=&metrics.lfMessageFont;
    printf("messageFont %d %ld %ld ",dpi,lf->lfHeight,lf->lfWeight);
    logtext(lf->lfFaceName);
    putchar('\n');
    HFONT font=CreateFontIndirectW(lf);
    HFONT old=SelectObject(s.dc,font);
    for (int state=0;state<=7;state++) {
        measure(dpi,BP_PUSHBUTTON,state,theme,s);
        for (int bg=0;bg<=2;bg++) {
            clear(s,bg==0 ? 0 : bg==1 ? 0xffffff : 0xf0f0f0);
            HRESULT hr=DrawThemeBackground(theme,s.dc,BP_PUSHBUTTON,state,&rect,NULL);
            if (FAILED(hr)) printf("draw %d %d error=%lx\n",dpi,state,hr);
            char name[128];
            snprintf(name,sizeof(name),"theme-%d-%d-%d",dpi,state,bg);
            save(s,name);
            if (bg==2) {
                hr=DrawThemeText(theme,s.dc,BP_PUSHBUTTON,state,L"&Open",-1,DT_CENTER|DT_VCENTER|DT_SINGLELINE,0,&rect);
                if (FAILED(hr)) printf("text %d %d error=%lx\n",dpi,state,hr);
                snprintf(name,sizeof(name),"text-%d-%d",dpi,state);
                save(s,name);
            }
        }
    }
    if (dpi==96) {
        measure(dpi,0,0,theme,s);
        measure(dpi,999,1,theme,s);
        for (int part=BP_RADIOBUTTON;part<=BP_GROUPBOX;part++) measure(dpi,part,1,theme,s);
    }
    SelectObject(s.dc,old);
    DeleteObject(font);
    dispose(s);
    CloseThemeData(theme);
}

static void contracts(HWND window)
{
    const WCHAR *classes[]={L"NoSuchClass;Button",L"Explorer::Button",L"BUTTON",L"button;Edit"};
    for (size_t i=0;i<ARRAYSIZE(classes);i++) {
        HTHEME h=OpenThemeData(window,classes[i]);
        DWORD error=GetLastError();
        printf("class %zu handle=%d error=%lx window=%d",i,h!=NULL,error,GetWindowTheme(window)==h);
        if (h) {
            CloseThemeData(h);
            printf(" closed=%d",GetWindowTheme(window)==h);
        }
        putchar('\n');
    }
    HTHEME h=OpenThemeData(NULL,L"Button");
    if (!h) return;
    RECT r={3,4,5,6},c;
    for (int mode=0;mode<=3;mode++) {
        SIZE tiny={-1,-1},empty=tiny;
        HRESULT a=GetThemePartSize(h,NULL,1,1,&r,mode,&tiny),
                b=GetThemePartSize(h,NULL,1,1,NULL,mode,&empty);
        printf("size %d tiny=%lx/%ld,%ld null=%lx/%ld,%ld\n",mode,a,tiny.cx,tiny.cy,b,empty.cx,empty.cy);
    }
    GetThemeBackgroundContentRect(h,NULL,1,1,&r,&c);
    printf("tinyContent %ld %ld %ld %ld\n",c.left,c.top,c.right,c.bottom);
    for (int i=0;i<=3;i++) {
        HTHEME test=i==0 ? NULL : h;
        int part=i==2 ? 999 : 1;
        int state=i==3 ? 999 : 1;
        DWORD duration=123;
        PROPERTYORIGIN orig=PO_NOTFOUND;
        HRESULT a=GetThemeTransitionDuration(test,part,state,1,TMT_TRANSITIONDURATIONS,&duration);
        HRESULT b=GetThemePropertyOrigin(test,part,state,TMT_TEXTCOLOR,&orig);
        printf("contract %d transition=%lx/%lu origin=%lx/%d\n",i,a,duration,b,orig);
    }
    CloseThemeData(h);
    for (int mode=0;mode<4;mode++) {
        SetWindowTheme(window,mode==1 ? L"" : NULL,mode==2 ? L"" : mode==3 ? L"Button" : NULL);
        h=OpenThemeData(window,mode==3 ? L"NoSuchClass" : L"Button");
        printf("override %d handle=%d err=%lx\n",mode,h!=NULL,GetLastError());
        if (h) CloseThemeData(h);
    }
    SetWindowTheme(window,NULL,NULL);
}

static unsigned clicks;

static LRESULT CALLBACK parent_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_DRAWITEM) {
        DRAWITEMSTRUCT *item=(DRAWITEMSTRUCT *)lp;
        HBRUSH brush=CreateSolidBrush(RGB(4,119,168));
        FillRect(item->hDC,&item->rcItem,brush);
        DeleteObject(brush);
        return TRUE;
    }
    if (message==WM_COMMAND && HIWORD(wp)==BN_CLICKED) ++clicks;
    return DefWindowProcW(hwnd,message,wp,lp);
}

static void print_control(struct surface s,HWND button,const char *name)
{
    clear(s,0xf0f0f0);
    SendMessageW(button,WM_PRINTCLIENT,(WPARAM)s.dc,PRF_CLIENT|PRF_ERASEBKGND);
    printf("hwnd %s state=%lx focus=%d capture=%d theme=%d clicks=%u\n",name,
        (DWORD)SendMessageW(button,BM_GETSTATE,0,0),GetFocus()==button,GetCapture()==button,
        GetWindowTheme(button)!=NULL,clicks);
    save(s,name);
}

static void control_samples(HWND parent)
{
    int dpi=GetDpiForWindow(parent);
    struct surface s=surface(MulDiv(80,dpi,96),MulDiv(24,dpi,96));
    NONCLIENTMETRICSW metrics={.cbSize=sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,dpi);
    HFONT font=CreateFontIndirectW(&metrics.lfMessageFont);
    for (int mode=0;mode<3;mode++) {
        HWND button=CreateWindowW(L"Button",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|
            (mode==2 ? BS_OWNERDRAW : BS_PUSHBUTTON),0,0,s.width,s.height,parent,(HMENU)1,NULL,NULL);
        if (!button) fail("create button");
        SendMessageW(button,WM_SETFONT,(WPARAM)font,FALSE);
        if (mode==1) {
            SetWindowTheme(button,L"",L"");
            HTHEME direct=OpenThemeData(button,L"Button");
            printf("unthemed open=%d err=%lx\n",direct!=NULL,GetLastError());
            if (direct) CloseThemeData(direct);
        }
        if (mode) {
            print_control(s,button,mode==1 ? "classic" : "owner");
            DestroyWindow(button);
            continue;
        }
        print_control(s,button,"normal");
        SendMessageW(button,WM_MOUSEMOVE,0,MAKELPARAM(7,9));
        print_control(s,button,"hot");
        SendMessageW(button,WM_MOUSELEAVE,0,0);
        SendMessageW(button,BM_SETSTATE,TRUE,0);
        print_control(s,button,"pressed");
        SendMessageW(button,BM_SETSTATE,FALSE,0);
        EnableWindow(button,FALSE);
        print_control(s,button,"disabled");
        EnableWindow(button,TRUE);
        SendMessageW(button,BM_SETSTYLE,BS_DEFPUSHBUTTON,FALSE);
        print_control(s,button,"default");
        SendMessageW(button,BM_SETSTYLE,BS_PUSHBUTTON,FALSE);
        HWND previous=SetFocus(button);
        printf("activation previous=%d parent=%d visible=%d\n",previous!=NULL,GetActiveWindow()==parent,IsWindowVisible(parent));
        SendMessageW(button,WM_UPDATEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS|UISF_HIDEACCEL),0);
        print_control(s,button,"focus");
        SendMessageW(button,WM_MOUSEMOVE,0,MAKELPARAM(7,9));
        print_control(s,button,"focus-hot");
        SendMessageW(button,WM_MOUSELEAVE,0,0);
        RECT focus={3,3,s.width-3,s.height-3};
        clear(s,0xfdfdfd);
        DrawFocusRect(s.dc,&focus);
        save(s,"focus-rect");
        clear(s,0xfdfdfd);
        COLORREF previous_bg=SetBkColor(s.dc,GetSysColor(COLOR_BTNFACE));
        DrawFocusRect(s.dc,&focus);
        save(s,"focus-rect-face");
        SetBkColor(s.dc,previous_bg);
        SetWindowTextW(button,L"&Open");
        print_control(s,button,"focus-text");
        SendMessageW(button,WM_KEYDOWN,VK_SPACE,0);
        print_control(s,button,"space-down");
        SendMessageW(button,WM_KEYUP,VK_SPACE,0);
        print_control(s,button,"space-up");
        SendMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(0,0));
        print_control(s,button,"mouse-down");
        SendMessageW(button,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(s.width,0));
        print_control(s,button,"outside");
        SendMessageW(button,WM_LBUTTONUP,0,MAKELPARAM(s.width,0));
        print_control(s,button,"release-outside");
        SendMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(0,0));
        SendMessageW(button,WM_LBUTTONUP,0,MAKELPARAM(s.width-1,s.height-1));
        print_control(s,button,"release-inside");
        SetFocus(NULL);
        SetWindowTheme(button,L"Explorer",NULL);
        print_control(s,button,"explorer");
        DestroyWindow(button);
    }
    DeleteObject(font);
    dispose(s);
}

int main(void)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX init={sizeof(init),ICC_STANDARD_CLASSES};
    printf("standardClasses %d\n",InitCommonControlsEx(&init));
    WNDCLASSW cls={.lpfnWndProc=parent_proc,.hInstance=GetModuleHandleW(NULL),
        .hbrBackground=(HBRUSH)(COLOR_BTNFACE+1),.lpszClassName=L"ExecuteReference"};
    if (!RegisterClassW(&cls)) fail("RegisterClassW");
    HWND parent=CreateWindowW(cls.lpszClassName,L"",WS_POPUP,0,0,500,200,NULL,NULL,cls.hInstance,NULL);
    if (!parent) fail("hidden parent");
    WCHAR path[MAX_PATH]={0},color[128]={0},size[128]={0},locale[LOCALE_NAME_MAX_LENGTH]={0};
    GetUserDefaultLocaleName(locale,ARRAYSIZE(locale));
    GetCurrentThemeName(path,ARRAYSIZE(path),color,ARRAYSIZE(color),size,ARRAYSIZE(size));
    HIGHCONTRASTW hc={.cbSize=sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);
    printf("system dpi=%u active=%d themed=%d highContrast=%d locale=",GetDpiForWindow(parent),
        IsThemeActive(),IsAppThemed(),!!(hc.dwFlags&HCF_HIGHCONTRASTON));
    logtext(locale);
    printf(" style=");
    logtext(wcsrchr(path,L'\\') ? wcsrchr(path,L'\\')+1 : path);
    putchar(' ');
    logtext(color);
    putchar(' ');
    logtext(size);
    putchar('\n');
    for (int index=0;index<=COLOR_MENUBAR;index++) {
        COLORREF value=GetSysColor(index);
        printf("systemColor %d %02x%02x%02x\n",index,GetRValue(value),GetGValue(value),GetBValue(value));
    }
    for (int dpi=96;dpi<=192;dpi+=24) theme_samples(parent,dpi);
    contracts(parent);
    control_samples(parent);
    DestroyWindow(parent);
    return 0;
}
