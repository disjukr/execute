#include <windows.h>
#include <dwmapi.h>

static HRESULT extend(HWND hwnd, int left, int right, int top, int bottom)
{
    const MARGINS margins = {left, right, top, bottom};
    return DwmExtendFrameIntoClientArea(hwnd, &margins);
}

static HRESULT set(HWND hwnd, DWORD attribute, DWORD value)
{
    return DwmSetWindowAttribute(hwnd, attribute, &value, sizeof(value));
}

#ifdef DWM_BROWSER
__declspec(dllimport) int __cdecl _cputs(const char *);
static HWND captionless, hidden, target;
struct attribute { DWORD id; void *data; UINT size; };
__declspec(dllimport) BOOL WINAPI GetWindowCompositionAttribute(HWND,struct attribute *);
__declspec(dllimport) BOOL WINAPI SetWindowCompositionAttribute(HWND,const struct attribute *);

__declspec(dllimport) HRESULT WINAPI DwmpGetColorizationParameters(DWORD *);
static void verify_colorization(void)
{
    DWORD color, params[7];
    BOOL opaque;
    if (DwmGetColorizationColor(NULL,&opaque)!=E_INVALIDARG ||
        DwmpGetColorizationParameters(NULL)!=E_INVALIDARG ||
        FAILED(DwmGetColorizationColor(&color,&opaque)) ||
        FAILED(DwmpGetColorizationParameters(params)) ||
        color!=params[0] || (DWORD)opaque!=params[6]) ExitProcess(36);
}

static void verify_menu(void)
{
    HMENU menu=CreatePopupMenu(),child=CreatePopupMenu();
    MENUITEMINFOW item={sizeof(item),MIIM_ID|MIIM_STRING|MIIM_STATE,0,MFS_CHECKED,72};
    MENUINFO info={sizeof(info),MIM_STYLE|MIM_MENUDATA|MIM_APPLYTOSUBMENUS,MNS_NOTIFYBYPOS,0,NULL,0,0x1234};
    item.dwTypeData=L"Second";
    if (!menu || !child || !InsertMenuItemW(menu,0,TRUE,&item) ||
        CheckMenuItem(menu,72,MF_UNCHECKED)!=MF_CHECKED) ExitProcess(32);
    item.wID=71;
    item.dwTypeData=L"First";
    if (!InsertMenuItemW(menu,72,FALSE,&item) || GetMenuItemCount(menu)!=2 ||
        GetMenuItemID(menu,0)!=71 || GetMenuItemID(menu,1)!=72) ExitProcess(33);
    item.fMask=MIIM_SUBMENU;
    item.hSubMenu=child;
    if (!SetMenuItemInfoW(menu,0,TRUE,&item) || GetSubMenu(menu,0)!=child ||
        !SetMenuInfo(menu,&info)) ExitProcess(34);
    info.dwMenuData=info.dwStyle=0;
    info.fMask=MIM_STYLE|MIM_MENUDATA;
    if (!GetMenuInfo(child,&info) || info.dwMenuData!=0x1234 || info.dwStyle!=MNS_NOTIFYBYPOS ||
        !DeleteMenu(menu,0,MF_BYPOSITION) || GetMenuItemCount(menu)!=1 ||
        !DeleteMenu(menu,72,MF_BYCOMMAND) || GetMenuItemCount(menu)!=0 || !DestroyMenu(menu)) ExitProcess(35);
}

static void verify_window_info(HWND hwnd)
{
    WINDOWINFO info = {sizeof(info)};
    RECT outer, client;
    if (!GetWindowInfo(hwnd,&info) || !GetWindowRect(hwnd,&outer) || !GetClientRect(hwnd,&client) ||
        !ClientToScreen(hwnd,(POINT *)&client) || !ClientToScreen(hwnd,(POINT *)&client.right) ||
        info.rcWindow.left!=outer.left || info.rcWindow.top!=outer.top ||
        info.rcWindow.right!=outer.right || info.rcWindow.bottom!=outer.bottom ||
        info.rcClient.left!=client.left || info.rcClient.top!=client.top ||
        info.rcClient.right!=client.right || info.rcClient.bottom!=client.bottom ||
        info.dwStyle!=(DWORD)GetWindowLongW(hwnd,GWL_STYLE) || !info.atomWindowType ||
        info.cxWindowBorders!=client.left-outer.left || info.cyWindowBorders!=outer.bottom-client.bottom)
        ExitProcess(31);
}

static void verify_window_accent(HWND hwnd,HWND other)
{
    DWORD policy[4]={5,3,0xb0503010,9},value[4];
    struct attribute set_policy={19,policy,sizeof(policy)},get_policy={19,value,sizeof(value)};
    if (!GetWindowCompositionAttribute(hwnd,&get_policy) || value[0] || value[1] || value[2] || value[3] ||
        !SetWindowCompositionAttribute(hwnd,&set_policy) || !GetWindowCompositionAttribute(hwnd,&get_policy) ||
        value[0]!=5 || value[1]!=3 || value[2]!=0xb0503010 || value[3]!=9 ||
        !GetWindowCompositionAttribute(other,&get_policy) || value[0] || value[1] || value[2] || value[3])
        ExitProcess(32);
    policy[0]=6;
    if (SetWindowCompositionAttribute(hwnd,&set_policy) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !GetWindowCompositionAttribute(hwnd,&get_policy) || value[0]!=5) ExitProcess(33);
    get_policy.size=4;
    if (GetWindowCompositionAttribute(hwnd,&get_policy) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(34);
}
static void report_words(char tag, const DWORD *values, int count);

static void report_frame(HWND hwnd, char tag)
{
    RECT r;
    UINT border;
    if (DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &r, sizeof(r)) != S_OK ||
        DwmGetWindowAttribute(hwnd, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS, &border, sizeof(border)) != S_OK)
        ExitProcess(19);
    const DWORD values[] = {(DWORD)r.left, (DWORD)r.top, (DWORD)r.right, (DWORD)r.bottom, border};
    report_words(tag, values, 5);
}

static void report_timing(void)
{
    DWM_TIMING_INFO info;
    info.cbSize = sizeof(info);
    info.cFrame = 0x12345678;
    const HRESULT result = DwmGetCompositionTimingInfo(NULL, &info);
    if (result != S_OK) {
        if (result != E_NOTIMPL || info.cFrame != 0x12345678) ExitProcess(30);
        const DWORD values[] = {(DWORD)result};
        report_words('f', values, 1);
        return;
    }
    if (info.cbSize != sizeof(info) || info.qpcVBlank || info.cRefresh || info.cDXRefresh ||
        info.cDXPresent || info.cFrameDisplayed || info.cPixelsDrawn ||
        info.rateRefresh.uiNumerator != info.rateCompose.uiNumerator ||
        info.rateRefresh.uiDenominator != info.rateCompose.uiDenominator) ExitProcess(31);
    const DWORD values[] = {0, info.rateCompose.uiNumerator, info.rateCompose.uiDenominator,
                            (DWORD)info.qpcRefreshPeriod, (DWORD)(info.qpcCompose >> 32),
                            (DWORD)info.qpcCompose, (DWORD)info.cFrame};
    report_words('f', values, 7);
}

static void report_words(char tag, const DWORD *values, int count)
{
    char line[66];
    line[0] = tag;
    line[1] = ' ';
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < 8; ++j)
            line[2 + i*9 + j] = "0123456789abcdef"[(values[i] >> (28 - 4*j)) & 15];
        line[10 + i*9] = i + 1 == count ? '\n' : ' ';
    }
    line[2 + count*9] = 0;
    _cputs(line);
}

__declspec(dllimport) BOOL WINAPI ExecuteDrawArgb(HDC,INT,INT,INT,INT,const BYTE *,INT,INT,INT,BOOL);

/* A black glass background and opaque black ink have identical RGB. Use
 * 13 pixels to exercise both the SIMD copy and its single-pixel tail. */
static LRESULT CALLBACK glass_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg!=WM_PAINT) return DefWindowProcW(hwnd,msg,wp,lp);
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(hwnd,&ps), mem=CreateCompatibleDC(dc);
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),13,-1,1,32,BI_RGB}};
    DWORD *pixels;
    HBITMAP image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    if (!dc || !mem || !image || !pixels) ExitProcess(37);
    HGDIOBJ old=SelectObject(mem,image);
    HBITMAP scratch=CreateCompatibleBitmap(dc,1,1);
    const DWORD shadow=0x44000000;
    pixels[0]=0;
    pixels[1]=0xff000000;
    pixels[2]=0x1a000000;
    pixels[3]=0x00112233;
    pixels[12]=0x55000000;
    if (!old || !PatBlt(dc,0,0,13,2,BLACKNESS) || !BitBlt(dc,0,0,13,1,mem,0,0,SRCCOPY) ||
        GetPixel(dc,3,0)!=RGB(0x11,0x22,0x33) || !scratch || SelectObject(mem,scratch)!=image ||
        !PatBlt(mem,0,0,1,1,BLACKNESS) || !ExecuteDrawArgb(mem,0,0,1,1,(const BYTE *)&shadow,4,1,1,FALSE) ||
        !BitBlt(dc,12,1,1,1,mem,0,0,SRCCOPY) || SelectObject(mem,old)!=scratch || !DeleteObject(scratch) ||
        !DeleteObject(image) || !DeleteDC(mem) || !EndPaint(hwnd,&ps)) ExitProcess(38);
    return 0;
}

static LRESULT CALLBACK frame_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    static unsigned stage;
    if (hwnd==captionless && message==WM_PAINT) return glass_proc(hwnd,message,wp,lp);
    if (message == WM_LBUTTONUP && hwnd==target) {
        if (++stage == 1) {
            if (extend(hwnd, -1, 0, 0, 0) != S_OK || extend(captionless,0,0,0,0)!=S_OK) ExitProcess(14);
            return 0;
        }
        if (extend(hwnd, 0, 0, 0, 0) != S_OK) ExitProcess(15);
        if (set(hwnd, DWMWA_CAPTION_COLOR, DWMWA_COLOR_DEFAULT) != S_OK ||
            set(hwnd, DWMWA_TEXT_COLOR, DWMWA_COLOR_DEFAULT) != S_OK ||
            set(hwnd, DWMWA_BORDER_COLOR, DWMWA_COLOR_NONE) != S_OK ||
            set(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUNDSMALL) != S_OK) ExitProcess(10);
        return 0;
    }
    if (message == WM_KEYDOWN) {
        switch (wp) {
        case 'F': {
            HMENU menu=CreatePopupMenu(), recent=CreatePopupMenu();
            if (!menu || !recent || !AppendMenuW(recent,MF_DISABLED,71,L"Unavailable") ||
                !AppendMenuW(recent,MF_STRING,72,L"&Open") ||
                !AppendMenuW(menu,MF_POPUP,(UINT_PTR)recent,L"&Recent")) ExitProcess(40);
            UINT command=TrackPopupMenu(menu,TPM_RETURNCMD,80,140,0,hwnd,NULL);
            if ((command && command!=72) || !DestroyMenu(menu)) ExitProcess(41);
            return 0;
        }
        case 'K':
        case 'M': {
            DWORD flags=0xffffffff;
            if (set(target, DWMWA_CLOAK, wp=='K' ? 2 : FALSE) != S_OK ||
                DwmGetWindowAttribute(target, DWMWA_CLOAKED, &flags, sizeof(flags)) != S_OK ||
                flags != (wp=='K' ? DWM_CLOAKED_APP : 0)) ExitProcess(32);
            report_words('k', &flags, 1);
            return 0;
        }
        case 'X': {
            const DWORD received=1;
            if (hwnd==target) report_words('x', &received, 1);
            return 0;
        }
        case 'Q':
            report_timing();
            return 0;
        case 'E':
            if (set(hwnd, DWMWA_EXCLUDED_FROM_PEEK, 2) != S_OK) ExitProcess(28);
            return 0;
        case 'I':
            if (set(hwnd, DWMWA_EXCLUDED_FROM_PEEK, FALSE) != S_OK) ExitProcess(29);
            return 0;
        case 'N':
            if (set(hwnd, DWMWA_DISALLOW_PEEK, 2) != S_OK) ExitProcess(26);
            return 0;
        case 'P':
            if (set(hwnd, DWMWA_DISALLOW_PEEK, FALSE) != S_OK) ExitProcess(27);
            return 0;
        case 'R':
            if (set(hwnd, DWMWA_NONCLIENT_RTL_LAYOUT, 2) != S_OK) ExitProcess(24);
            return 0;
        case 'U':
            if (set(hwnd, DWMWA_NONCLIENT_RTL_LAYOUT, FALSE) != S_OK) ExitProcess(25);
            return 0;
        case 'T':
            if (set(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, 2) != S_OK) ExitProcess(21);
            return 0;
        case 'A':
            if (set(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, FALSE) != S_OK) ExitProcess(22);
            return 0;
        case 'D':
            if (set(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, 2) != S_OK) ExitProcess(16);
            return 0;
        case 'G':
        case 'H':
            if (set(hwnd, DWMWA_CAPTION_COLOR, wp=='G' ? RGB(24,24,24) : RGB(244,244,244)) != S_OK ||
                set(hwnd, DWMWA_TEXT_COLOR, DWMWA_COLOR_DEFAULT) != S_OK) ExitProcess(23);
            return 0;
        case 'C':
            if (set(hwnd, DWMWA_CAPTION_COLOR, RGB(24, 70, 100)) != S_OK ||
                set(hwnd, DWMWA_TEXT_COLOR, RGB(250, 230, 210)) != S_OK) ExitProcess(17);
            return 0;
        case 'J':
            report_frame(hwnd, 'w');
            report_frame(captionless, 'p');
            report_frame(hidden, 'h');
            return 0;
        case 'B':
            if (set(hwnd, DWMWA_BORDER_COLOR, RGB(49, 66, 83)) != S_OK) ExitProcess(20);
            return 0;
        case 'L':
            if (set(hwnd, DWMWA_CAPTION_COLOR, DWMWA_COLOR_DEFAULT) != S_OK ||
                set(hwnd, DWMWA_TEXT_COLOR, DWMWA_COLOR_DEFAULT) != S_OK ||
                set(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, FALSE) != S_OK) ExitProcess(18);
            return 0;
        }
    }
    if (message == WM_CLOSE) ExitProcess(42);
    return DefWindowProcW(hwnd, message, wp, lp);
}

void start(void)
{
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = frame_proc;
    cls.lpszClassName = L"FrameFixture";
    if (!RegisterClassW(&cls)) ExitProcess(11);
    HWND control = CreateWindowExW(0, cls.lpszClassName, L"Control window",
                                   WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   360, 40, 240, 160, NULL, NULL, NULL, NULL);
    target = CreateWindowExW(0, cls.lpszClassName, L"Styled window",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  20, 40, 240, 160, NULL, NULL, NULL, NULL);
    captionless = CreateWindowExW(0, cls.lpszClassName, L"Captionless popup",
                                  WS_POPUP | WS_VISIBLE, 360, 300, 80, 50, NULL, NULL, NULL, NULL);
    hidden = CreateWindowExW(0, cls.lpszClassName, L"Hidden overlapped",
                              WS_OVERLAPPEDWINDOW, 480, 300, 240, 160, NULL, NULL, NULL, NULL);
    if (!control || !target || !captionless || !hidden ||
        set(target, DWMWA_CAPTION_COLOR, RGB(18, 52, 86)) != S_OK ||
        set(target, DWMWA_TEXT_COLOR, RGB(254, 220, 186)) != S_OK ||
        set(target, DWMWA_BORDER_COLOR, RGB(49, 66, 83)) != S_OK ||
        set(target, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_DONOTROUND) != S_OK ||
        extend(target, 20, 6, 34, 12) != S_OK ||
        extend(captionless,-1,-1,-1,-1)!=S_OK) ExitProcess(12);
    HWND group=CreateWindowExW(0,cls.lpszClassName,L"Nested samples",WS_VISIBLE|WS_CHILD,
                               60,18,13,30,target,NULL,NULL,NULL);
    cls.lpfnWndProc=glass_proc;
    cls.lpszClassName=L"GlassSample";
    if (!group || !RegisterClassW(&cls) ||
        !CreateWindowExW(0,cls.lpszClassName,L"Margin",WS_VISIBLE|WS_CHILD,0,2,13,2,group,NULL,NULL,NULL) ||
        !CreateWindowExW(0,cls.lpszClassName,L"Center",WS_VISIBLE|WS_CHILD,0,24,13,2,group,NULL,NULL,NULL))
        ExitProcess(39);
    verify_colorization();
    verify_menu();
    verify_window_accent(hidden,target);
    verify_window_info(hidden);
    if (!SetWindowPos(hidden,NULL,365,302,234,172,SWP_NOACTIVATE|SWP_NOZORDER)) ExitProcess(35);
    verify_window_info(hidden);
    if (!SetWindowPos(hidden,NULL,480,300,240,160,SWP_NOACTIVATE|SWP_NOZORDER)) ExitProcess(36);
    verify_window_info(hidden);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    ExitProcess(13);
}
#else
void start(void)
{
    const HWND live = (HWND)(UINT_PTR)1, invalid = (HWND)(UINT_PTR)2;
    BOOL enabled = FALSE;
    if (DwmIsCompositionEnabled(&enabled) != S_OK || !enabled ||
        DwmIsCompositionEnabled(NULL) != E_INVALIDARG) ExitProcess(1);
    if (DwmShowContact(1, DWMSC_DOWN) != S_OK ||
        DwmShowContact(1, DWMSC_NONE) != S_OK) ExitProcess(23);
    RECT rect = {0};
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)) != S_OK ||
        rect.left != -17 || rect.top != 26 || rect.right != 223 || rect.bottom != 186) ExitProcess(2);
    if (DwmGetWindowAttribute(invalid, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)) != E_HANDLE)
        ExitProcess(3);
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)-1) !=
        HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) ExitProcess(4);
    if (DwmGetWindowAttribute(live, DWMWA_EXTENDED_FRAME_BOUNDS, NULL, sizeof(rect)) != E_INVALIDARG ||
        DwmGetWindowAttribute(live, 0xffff, &rect, sizeof(rect)) != E_NOTIMPL) ExitProcess(5);
    LRESULT untouched = 17;
    if (DwmDefWindowProc(live, WM_NCHITTEST, 0, 0, &untouched) || untouched != 17) ExitProcess(6);
    DWORD setting = 0x12345678, arg = DWMWCP_DONOTROUND;
    if (DwmGetWindowAttribute(live, DWMWA_WINDOW_CORNER_PREFERENCE, &setting, sizeof(setting)) != S_OK ||
        setting != DWMWCP_DEFAULT ||
        DwmGetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)) != S_OK ||
        setting != 0) ExitProcess(11);
    if (DwmSetWindowAttribute(live, DWMWA_WINDOW_CORNER_PREFERENCE, NULL, sizeof(arg)) != E_INVALIDARG ||
        DwmSetWindowAttribute(live, DWMWA_WINDOW_CORNER_PREFERENCE, &arg, sizeof(arg)-1) != E_INVALIDARG ||
        set(live, DWMWA_WINDOW_CORNER_PREFERENCE, 4) != E_INVALIDARG ||
        set(live, DWMWA_TEXT_COLOR, DWMWA_COLOR_NONE) != E_INVALIDARG ||
        set(live, DWMWA_NCRENDERING_POLICY, arg) != E_NOTIMPL) ExitProcess(7);
    if (set(live, DWMWA_CAPTION_COLOR, RGB(18, 52, 86)) != S_OK ||
        set(live, DWMWA_TEXT_COLOR, DWMWA_COLOR_DEFAULT) != S_OK ||
        set(live, DWMWA_BORDER_COLOR, DWMWA_COLOR_NONE) != S_OK ||
        set(live, DWMWA_WINDOW_CORNER_PREFERENCE, arg) != S_OK ||
        set(invalid, DWMWA_CAPTION_COLOR, 0) != E_HANDLE) ExitProcess(8);
    if (extend(live, 100000, 2, 3, 4) != S_OK ||
        extend(live, 0, -1, 0, 0) != S_OK ||
        extend(live, 0, 0, 0, 0) != S_OK ||
        extend(invalid, 1, 1, 1, 1) != E_INVALIDARG ||
        DwmExtendFrameIntoClientArea(live, NULL) != E_INVALIDARG) ExitProcess(9);
    if (DwmSetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &arg, sizeof(arg)-1) != E_INVALIDARG ||
        set(live, DWMWA_USE_IMMERSIVE_DARK_MODE, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)) != S_OK ||
        setting != TRUE ||
        set(live, DWMWA_USE_IMMERSIVE_DARK_MODE, FALSE) != S_OK ||
        set(invalid, DWMWA_USE_IMMERSIVE_DARK_MODE, TRUE) != E_HANDLE) ExitProcess(10);
    if (DwmGetWindowAttribute(live, DWMWA_WINDOW_CORNER_PREFERENCE, &setting, sizeof(setting)) != S_OK ||
        setting != DWMWCP_DONOTROUND ||
        set(live, DWMWA_USE_IMMERSIVE_DARK_MODE, TRUE) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)) != S_OK ||
        setting != 1 || set(live, DWMWA_USE_IMMERSIVE_DARK_MODE, FALSE) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)) != S_OK ||
        setting != 0) ExitProcess(12);
    setting = 0x12345678;
    if (DwmGetWindowAttribute(live, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)-1) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_USE_IMMERSIVE_DARK_MODE, &setting, sizeof(setting)) != E_HANDLE ||
        DwmGetWindowAttribute(live, DWMWA_BORDER_COLOR, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(live, DWMWA_CAPTION_COLOR, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(live, DWMWA_TEXT_COLOR, &setting, sizeof(setting)) != E_INVALIDARG ||
        setting != 0x12345678) ExitProcess(13);
    if (DwmGetWindowAttribute(invalid, DWMWA_CAPTION_BUTTON_BOUNDS, &rect, sizeof(rect)-1) !=
        HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        DwmGetWindowAttribute(live, DWMWA_CAPTION_BUTTON_BOUNDS, &rect, sizeof(rect)) != S_OK ||
        rect.left != 159 || rect.top != 1 || rect.right != 241 || rect.bottom != 35 ||
        DwmGetWindowAttribute(live, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS, &setting, sizeof(setting)) != S_OK ||
        setting != 3) ExitProcess(14);
    setting = 0x12345678;
    if (DwmGetWindowAttribute(live, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS, &setting, sizeof(setting)-1) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS, &setting, sizeof(setting)) != E_HANDLE ||
        setting != 0x12345678 ||
        DwmGetWindowAttribute(invalid, DWMWA_CAPTION_BUTTON_BOUNDS, &rect, sizeof(rect)) != E_HANDLE ||
        rect.left != 159) ExitProcess(15);
    setting = 0x12345678;
    if (DwmGetWindowAttribute(live, DWMWA_TRANSITIONS_FORCEDISABLED, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_TRANSITIONS_FORCEDISABLED, &setting, 2) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_TRANSITIONS_FORCEDISABLED, &setting, sizeof(setting)) != E_HANDLE ||
        DwmSetWindowAttribute(live, DWMWA_TRANSITIONS_FORCEDISABLED, NULL, sizeof(arg)) != E_INVALIDARG ||
        DwmSetWindowAttribute(live, DWMWA_TRANSITIONS_FORCEDISABLED, &arg, sizeof(arg)-1) != E_INVALIDARG ||
        set(invalid, DWMWA_TRANSITIONS_FORCEDISABLED, TRUE) != E_HANDLE ||
        set(live, DWMWA_TRANSITIONS_FORCEDISABLED, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_TRANSITIONS_FORCEDISABLED, &setting, sizeof(setting)) != E_INVALIDARG ||
        setting != 0x12345678 ||
        set(live, DWMWA_TRANSITIONS_FORCEDISABLED, FALSE) != S_OK) ExitProcess(16);
    if (DwmGetWindowAttribute(live, DWMWA_NONCLIENT_RTL_LAYOUT, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_NONCLIENT_RTL_LAYOUT, &setting, 2) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_NONCLIENT_RTL_LAYOUT, &setting, sizeof(setting)) != E_HANDLE ||
        DwmSetWindowAttribute(live, DWMWA_NONCLIENT_RTL_LAYOUT, &arg, 2) != E_INVALIDARG ||
        set(invalid, DWMWA_NONCLIENT_RTL_LAYOUT, TRUE) != E_HANDLE ||
        set(live, DWMWA_NONCLIENT_RTL_LAYOUT, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_NONCLIENT_RTL_LAYOUT, &setting, sizeof(setting)) != E_INVALIDARG ||
        setting != 0x12345678 ||
        set(live, DWMWA_NONCLIENT_RTL_LAYOUT, FALSE) != S_OK) ExitProcess(17);
    if (DwmGetWindowAttribute(live, DWMWA_DISALLOW_PEEK, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_DISALLOW_PEEK, &setting, 2) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_DISALLOW_PEEK, &setting, sizeof(setting)) != E_HANDLE ||
        DwmSetWindowAttribute(live, DWMWA_DISALLOW_PEEK, &arg, 2) != E_INVALIDARG ||
        set(invalid, DWMWA_DISALLOW_PEEK, TRUE) != E_HANDLE ||
        set(live, DWMWA_DISALLOW_PEEK, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_DISALLOW_PEEK, &setting, sizeof(setting)) != E_INVALIDARG ||
        setting != 0x12345678 ||
        set(live, DWMWA_DISALLOW_PEEK, FALSE) != S_OK) ExitProcess(18);
    if (DwmGetWindowAttribute(live, DWMWA_EXCLUDED_FROM_PEEK, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_EXCLUDED_FROM_PEEK, &setting, 2) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_EXCLUDED_FROM_PEEK, &setting, sizeof(setting)) != E_HANDLE ||
        DwmSetWindowAttribute(live, DWMWA_EXCLUDED_FROM_PEEK, &arg, 2) != E_INVALIDARG ||
        set(invalid, DWMWA_EXCLUDED_FROM_PEEK, TRUE) != E_HANDLE ||
        set(live, DWMWA_EXCLUDED_FROM_PEEK, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_EXCLUDED_FROM_PEEK, &setting, sizeof(setting)) != E_INVALIDARG ||
        setting != 0x12345678 ||
        set(live, DWMWA_EXCLUDED_FROM_PEEK, FALSE) != S_OK) ExitProcess(19);
    setting = 0x12345678;
    if (DwmGetWindowAttribute(live, DWMWA_CLOAK, &setting, sizeof(setting)) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_CLOAKED, &setting, 2) != E_INVALIDARG ||
        DwmGetWindowAttribute(invalid, DWMWA_CLOAKED, &setting, sizeof(setting)) != E_HANDLE ||
        DwmSetWindowAttribute(live, DWMWA_CLOAK, &arg, 2) != E_INVALIDARG ||
        set(live, DWMWA_CLOAKED, TRUE) != E_INVALIDARG ||
        set(invalid, DWMWA_CLOAK, TRUE) != E_HANDLE || setting != 0x12345678 ||
        DwmGetWindowAttribute(live, DWMWA_CLOAKED, &setting, sizeof(setting)) != S_OK || setting ||
        set(live, DWMWA_CLOAK, 2) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_CLOAKED, &setting, sizeof(setting)) != S_OK || setting != DWM_CLOAKED_APP ||
        set(live, DWMWA_CLOAK, FALSE) != S_OK ||
        DwmGetWindowAttribute(live, DWMWA_CLOAKED, &setting, sizeof(setting)) != S_OK || setting) ExitProcess(22);
    DWM_TIMING_INFO timing;
    timing.cbSize = sizeof(timing);
    timing.cFrame = 0x12345678;
    if (DwmGetCompositionTimingInfo(NULL, NULL) != E_INVALIDARG ||
        DwmGetCompositionTimingInfo(live, &timing) != E_INVALIDARG ||
        DwmGetCompositionTimingInfo(NULL, &timing) != E_NOTIMPL ||
        timing.cFrame != 0x12345678) ExitProcess(20);
    timing.cbSize--;
    if (DwmGetCompositionTimingInfo(NULL, &timing) != (HRESULT)0x88980090 ||
        timing.cbSize != sizeof(timing)-1 || timing.cFrame != 0x12345678) ExitProcess(21);
    ExitProcess(42);
}
#endif
