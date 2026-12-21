/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#include <windows.h>
#include <shellscalingapi.h>

HRESULT WINAPI SHStrDupW(const WCHAR *source, WCHAR **copy);

static UINT_PTR timer_id;
static unsigned timer_hits;
static unsigned shown_count, hidden_count;
static unsigned paint_count, internal_paint;
static unsigned moved_count, sized_count;
static unsigned canceled_count, disabled_count, enabled_count;
static unsigned activation_count, deactivation_count;
static unsigned system_close_count;

static DWORD WINAPI verify_default_thread_dpi(void *baseline)
{
    return GetThreadDpiAwarenessContext()==baseline ? 7 : 8;
}

static DWORD WINAPI swap_user_data(void *hwnd)
{
    const LONG_PTR old=(LONG_PTR)0xfedcba9876543210ull;
    if (GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=old ||
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,42)!=old ||
        GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=42) return 8;
    return 7;
}

static const WCHAR clipboard_text[]=L"Win32 한";

static int clipboard_peer(void)
{
    if (!OpenClipboard(NULL)) return 71;
    HGLOBAL data=GetClipboardData(CF_UNICODETEXT);
    const WCHAR *text=GlobalLock(data);
    if (!text) return 72;
    for (UINT i=0;i<sizeof(clipboard_text)/sizeof(*clipboard_text);i++) {
        if (text[i]!=clipboard_text[i]) return 73;
    }
    GlobalUnlock(data);
    return CloseClipboard() ? 70 : 74;
}

static DWORD WINAPI verify_clipboard_locked(void *unused)
{
    return !OpenClipboard(NULL) && GetLastError()==ERROR_ACCESS_DENIED ? 7 : 8;
}

static unsigned render_attempts,render_all;
static BOOL supply_text,render_failed;

static BOOL publish_clipboard(void)
{
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,sizeof(clipboard_text));
    WCHAR *text=data ? GlobalLock(data) : NULL;
    if (!text) return FALSE;
    for (UINT i=0;i<ARRAYSIZE(clipboard_text);i++) text[i]=clipboard_text[i];
    GlobalUnlock(data);
    return SetClipboardData(CF_UNICODETEXT,data)==data;
}

static BOOL offer_clipboard(HWND hwnd)
{
    if (!OpenClipboard(hwnd) || !EmptyClipboard()) return FALSE;
    SetLastError(123);
    if (SetClipboardData(CF_UNICODETEXT,NULL) || GetLastError() || !CloseClipboard()) return FALSE;
    return GetClipboardOwner()==hwnd && IsClipboardFormatAvailable(CF_UNICODETEXT);
}

static int check_delayed_clipboard(HWND hwnd)
{
    if (!offer_clipboard(hwnd) || render_attempts) return 106;
    const DWORD before=GetClipboardSequenceNumber();
    if (!OpenClipboard(NULL) || GetClipboardData(CF_UNICODETEXT) || render_attempts!=1 ||
        !CloseClipboard() || render_failed) return 107;
    supply_text=TRUE;
    if (clipboard_peer()!=70 || render_attempts!=2 || render_failed ||
        GetClipboardSequenceNumber()!=before || clipboard_peer()!=70 || render_attempts!=2) return 108;

    /* A different process opens the clipboard. Pump sent messages on the
     * owner thread until the reader has received its text. */
    if (!offer_clipboard(hwnd)) return 109;
    WCHAR command[]=L"peer";
    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION process={0};
    if (!CreateProcessW(L"C:\\Fixture\\message-probe.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process))
        return 110;
    for (unsigned i=0;i<500 && WaitForSingleObject(process.hProcess,10)==WAIT_TIMEOUT;i++) {
        MSG msg;
        PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
    }
    DWORD code=0;
    if (!GetExitCodeProcess(process.hProcess,&code) || code!=70 || !CloseHandle(process.hProcess) ||
        !CloseHandle(process.hThread) || render_attempts!=3 || render_failed) return 111;

    for (int provide=0;provide<=1;provide++) {
        HWND owner=CreateWindowExW(0,L"ExecuteMessageProbe",L"",WS_POPUP,0,0,1,1,
                                    HWND_MESSAGE,NULL,NULL,NULL);
        supply_text=provide;
        if (!owner || !offer_clipboard(owner) || !DestroyWindow(owner) || GetClipboardOwner() ||
            render_failed || render_all!=provide+1 || !!IsClipboardFormatAvailable(CF_UNICODETEXT)!=provide)
            return 112+provide;
    }
    return clipboard_peer()==70 ? 0 : 114;
}

static int check_clipboard(HWND hwnd)
{
    if (!OpenClipboard(hwnd) || !EmptyClipboard() || IsClipboardFormatAvailable(CF_UNICODETEXT)) return 62;
    HANDLE contender=CreateThread(NULL,0,verify_clipboard_locked,NULL,0,NULL);
    DWORD code=0;
    if (!contender || WaitForSingleObject(contender,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(contender,&code) || code!=7 || !CloseHandle(contender)) return 63;
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,sizeof(clipboard_text));
    WCHAR *text=GlobalLock(data);
    if (!text) return 64;
    for (UINT i=0;i<sizeof(clipboard_text)/sizeof(*clipboard_text);i++) text[i]=clipboard_text[i];
    GlobalUnlock(data);
    if (SetClipboardData(CF_UNICODETEXT,data)!=data || GetClipboardData(CF_UNICODETEXT)!=data ||
        !CloseClipboard() || !IsClipboardFormatAvailable(CF_UNICODETEXT)) return 65;
    WCHAR command[]=L"peer";
    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION process={0};
    if (!CreateProcessW(L"C:\\Fixture\\message-probe.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process))
        return 66;
    if (WaitForSingleObject(process.hProcess,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.hProcess,&code) || code!=70 ||
        !CloseHandle(process.hProcess) || !CloseHandle(process.hThread)) return 67;
    if (!OpenClipboard(hwnd) || !EmptyClipboard() || IsClipboardFormatAvailable(CF_UNICODETEXT) ||
        !CloseClipboard()) return 68;
    return 0;
}

static unsigned frame_stage,frame_size;

static LRESULT CALLBACK frame_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_NCCREATE) frame_stage=1;
    if (message==WM_NCCALCSIZE && !wp) {
        RECT *r=(RECT *)lp;
        if (frame_stage==1 && r->left==20 && r->top==10 && r->right==280 && r->bottom==190)
            frame_stage=2;
        return 0; /* Initially the whole window is client area. */
    }
    if (message==WM_CREATE && frame_stage==2) {
        RECT r;
        if (GetClientRect(hwnd,&r) && r.right==260 && r.bottom==180) frame_stage=3;
    }
    if (message==WM_NCCALCSIZE && wp) {
        NCCALCSIZE_PARAMS *params=(NCCALCSIZE_PARAMS *)lp;
        if (frame_stage==3 && params->lppos && params->lppos->hwnd==hwnd &&
            (params->lppos->flags&SWP_FRAMECHANGED) && params->rgrc[1].left==20 &&
            params->rgrc[2].top==10 && params->rgrc[2].bottom==190) frame_stage=4;
        const LONG top=params->rgrc[0].top;
        LRESULT ret=DefWindowProcW(hwnd,message,wp,lp);
        if (params->rgrc[0].top>top && frame_stage==4) frame_stage=5;
        params->rgrc[0].top=top;
        return ret;
    }
    if (message==WM_SIZE) frame_size=lp;
    return DefWindowProcW(hwnd,message,wp,lp);
}

static int check_client_frame(void)
{
    WNDCLASSEXW cls={.cbSize=sizeof(cls),.lpfnWndProc=frame_proc,.lpszClassName=L"FrameProbe"};
    if (!RegisterClassExW(&cls)) return 102;
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"Frame",WS_OVERLAPPEDWINDOW,
                              20,10,260,180,NULL,NULL,NULL,NULL);
    if (!hwnd || frame_stage!=3 || frame_size) return 103;
    const UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED;
    RECT r;
    POINT origin={0};
    if (!SetWindowPos(hwnd,NULL,0,0,0,0,flags) || frame_stage!=5 ||
        !GetClientRect(hwnd,&r) || !ClientToScreen(hwnd,&origin) || origin.x!=28 || origin.y!=10 ||
        r.right!=260-2*(origin.x-20) || r.bottom!=180-(origin.x-20) ||
        frame_size!=MAKELONG(r.right,r.bottom)) return 104;
    if (!MoveWindow(hwnd,30,40,300,200,TRUE) || !GetClientRect(hwnd,&r) ||
        r.right!=300-2*(origin.x-20) || r.bottom!=200-(origin.x-20) ||
        frame_size!=MAKELONG(r.right,r.bottom) || !DestroyWindow(hwnd)) return 105;
    return 0;
}

static UINT custom_hit,enter_move,exit_move;
static LRESULT WINAPI probe_window(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message==WM_RENDERFORMAT) {
        ++render_attempts;
        if (wparam!=CF_UNICODETEXT || lparam || render_attempts>3 ||
            GetClipboardData(CF_UNICODETEXT) || (supply_text && !publish_clipboard())) render_failed=TRUE;
        return 0;
    }
    if (message==WM_RENDERALLFORMATS) {
        ++render_all;
        if (supply_text && (!OpenClipboard(hwnd) || GetClipboardOwner()!=hwnd ||
            !publish_clipboard() || !CloseClipboard())) render_failed=TRUE;
        return 0;
    }
    if (message==WM_CREATE) {
        CREATESTRUCTW *create=(CREATESTRUCTW *)lparam;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)create->lpCreateParams);
        return 0;
    }
    if (message==WM_COMMAND) return GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if (custom_hit && message==WM_NCHITTEST) return custom_hit;
    if (message==WM_ENTERSIZEMOVE) ++enter_move;
    if (message==WM_EXITSIZEMOVE) ++exit_move;
    if (custom_hit==HTMAXBUTTON && message>=WM_NCMOUSEMOVE && message<=WM_NCLBUTTONUP) return 0;
    if (message == WM_SHOWWINDOW) {
        if (wparam) ++shown_count;
        else ++hidden_count;
    }
    if (message == WM_APP + 4) return (LRESULT)(wparam ^ (WPARAM)lparam);
    if (message == WM_PAINT && internal_paint) {
        PAINTSTRUCT ps;
        if (internal_paint!=1 || GetUpdateRect(hwnd,NULL,FALSE) || !BeginPaint(hwnd,&ps) ||
            ps.rcPaint.bottom || ps.rcPaint.right || !EndPaint(hwnd,&ps)) internal_paint=3;
        else ++internal_paint;
        return 0;
    }
    if (message == WM_PAINT) ++paint_count;
    if (message == WM_MOVE) ++moved_count;
    if (message == WM_SIZE) ++sized_count;
    if (message == WM_CANCELMODE) ++canceled_count;
    if (message == WM_CLOSE) { ++system_close_count; return 0; }
    if (message == WM_ACTIVATE) {
        if (LOWORD(wparam)==WA_ACTIVE) ++activation_count;
        if (LOWORD(wparam)==WA_INACTIVE) ++deactivation_count;
    }
    if (message == WM_ENABLE) {
        if (wparam) ++enabled_count;
        else if (!GetFocus()) ++disabled_count;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static void WINAPI timer_proc(HWND hwnd, UINT message, UINT_PTR id, DWORD ticks)
{
    (void)ticks;
    if (!hwnd && message == WM_TIMER && id == timer_id) ++timer_hits;
}

static int check_messages(HWND hwnd)
{
    const WPARAM wparam = 0x123456789abcdef0ull;
    const LPARAM lparam = (LPARAM)0xfedcba9876543210ull;
    const HWND thread_only = (HWND)(LONG_PTR)-1;
    MSG msg;

    if (!PostMessageW(hwnd, WM_APP + 1, 1, 2) ||
        PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 3;
    if (!PostMessageW(hwnd, WM_APP + 2, wparam, lparam) ||
        PeekMessageW(&msg, thread_only, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 4;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_NOREMOVE) ||
        msg.hwnd != hwnd || msg.message != WM_APP + 2 ||
        msg.wParam != wparam || msg.lParam != lparam) return 5;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE) ||
        msg.hwnd != hwnd || msg.wParam != wparam || msg.lParam != lparam ||
        PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 6;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 1, WM_APP + 1, PM_REMOVE) ||
        msg.wParam != 1 || msg.lParam != 2) return 7;
    if (!PostMessageW(NULL, WM_APP + 3, wparam, lparam) ||
        !PeekMessageW(&msg, thread_only, WM_APP + 3, WM_APP + 3, PM_REMOVE) ||
        msg.hwnd || msg.wParam != wparam || msg.lParam != lparam) return 8;
    if (PostMessageW(hwnd, WM_SETTEXT, 0, (LPARAM)L"Unexpected") ||
        GetLastError() != ERROR_MESSAGE_SYNC_ONLY) return 9;
    return 0;
}

static int check_timer(void)
{
    MSG msg;
    timer_id = SetTimer(NULL, 0, 20, timer_proc);
    if (!timer_id) return 10;
    if (SetCoalescableTimer(NULL, timer_id, 20, timer_proc, 5) != timer_id) return 13;
    if (GetMessageW(&msg, NULL, 0, 0) != TRUE || msg.message != WM_TIMER ||
        msg.wParam != timer_id || msg.lParam != (LPARAM)timer_proc) return 11;
    DispatchMessageW(&msg);
    if (timer_hits != 1 || !KillTimer(NULL, timer_id) ||
        KillTimer(NULL, timer_id) ||
        PeekMessageW(&msg, NULL, WM_TIMER, WM_TIMER, PM_REMOVE)) return 12;
    return 0;
}

static int check_brush(void)
{
    HBRUSH brush = GetSysColorBrush(COLOR_HIGHLIGHT);
    if (!brush || GetObjectType(brush) != OBJ_BRUSH || !DeleteObject(brush) ||
        GetSysColorBrush(COLOR_HIGHLIGHT) != brush) return 13;

    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = 8;
    info.bmiHeader.biHeight = -8;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void *pixels;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
    if (!dc || !bitmap || !pixels) return 14;
    HGDIOBJ previous = SelectObject(dc, bitmap);
    const RECT rect = {0, 0, 2, 2};
    if (!previous || !FillRect(dc, &rect, brush) ||
        GetPixel(dc, 0, 0) != GetSysColor(COLOR_HIGHLIGHT)) return 15;
    const RECT focus={2,2,8,7};
    const COLORREF top_right=GetPixel(dc,7,2), beside=GetPixel(dc,6,2), inside=GetPixel(dc,5,4);
    const HGDIOBJ old_pen=GetCurrentObject(dc,OBJ_PEN),old_brush=GetCurrentObject(dc,OBJ_BRUSH);
    const INT rop=GetROP2(dc),bk_mode=GetBkMode(dc);
    if (!DrawFocusRect(dc,&focus) || GetPixel(dc,7,2)!=(top_right^0xf0f0f0) ||
        GetPixel(dc,6,2)!=beside || GetPixel(dc,5,4)!=inside ||
        GetCurrentObject(dc,OBJ_PEN)!=old_pen || GetCurrentObject(dc,OBJ_BRUSH)!=old_brush ||
        GetROP2(dc)!=rop || GetBkMode(dc)!=bk_mode ||
        !DrawFocusRect(dc,&focus) || GetPixel(dc,7,2)!=top_right) return 36;
    if (!SelectObject(dc, previous) || !DeleteObject(bitmap) || !DeleteDC(dc)) return 16;
    return 0;
}

static int check_client_dc(HWND hwnd)
{
    const COLORREF color=RGB(36,104,167);
    const RECT rect={0,0,8,8};
    HDC a=GetDC(hwnd), b=GetDC(hwnd);
    if (!a || !b || a==b || DeleteDC(a) || DeleteObject(a) || ReleaseDC(NULL,a)) return 33;
    HBRUSH brush=CreateSolidBrush(color);
    if (!brush || SetTextColor(a,color)==CLR_INVALID || GetTextColor(b)==color ||
        !FillRect(a,&rect,brush) || GetPixel(b,1,1)!=color || !DeleteObject(brush)) return 34;
    if (!ReleaseDC(hwnd,a) || ReleaseDC(hwnd,a) || !ReleaseDC(hwnd,b)) return 35;
    return 0;
}

static int check_mouse(HWND hwnd)
{
    MSG msg;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 48;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_MOUSEMOVE);
    if (msg.hwnd!=hwnd) return 49;
    HCURSOR text=LoadCursorW(NULL,IDC_IBEAM),hand=LoadCursorW(NULL,IDC_HAND);
    if (!text || !hand || text==hand || GetCursor()!=text || DestroyCursor(text) ||
        SetCursor(hand)!=text || GetCursor()!=hand || !DestroyCursor(text)) return 58;
    CURSORINFO cursor={0};
    if (GetCursorInfo(&cursor)) return 60;
    cursor.cbSize=sizeof(cursor);
    if (ShowCursor(FALSE)!=-1 || ShowCursor(FALSE)!=-2 || GetCursor()!=hand ||
        !GetCursorInfo(&cursor) || cursor.hCursor!=hand || cursor.flags ||
        SetCursor(text)!=hand || ShowCursor(TRUE)!=-1 || SetCursor(hand)!=text ||
        ShowCursor(TRUE)!=0 || GetCursor()!=hand || !GetCursorInfo(&cursor) ||
        cursor.hCursor!=hand || cursor.flags!=CURSOR_SHOWING ||
        cursor.ptScreenPos.x!=msg.pt.x || cursor.ptScreenPos.y!=msg.pt.y) return 59;
    const LPARAM point=msg.lParam;
    POINT screen={(SHORT)LOWORD(point),(SHORT)HIWORD(point)};
    if (!ClientToScreen(hwnd,&screen) || screen.x!=msg.pt.x || screen.y!=msg.pt.y ||
        GetMessagePos()!=MAKELONG(screen.x,screen.y)) return 106;
    TRACKMOUSEEVENT track={sizeof(track),TME_HOVER|TME_LEAVE,hwnd,40};
    TRACKMOUSEEVENT query={sizeof(query),TME_QUERY,NULL,0};
    TRACKMOUSEEVENT cancel={sizeof(cancel),TME_CANCEL|TME_HOVER,hwnd,0};
    if (!TrackMouseEvent(&track) || !TrackMouseEvent(&query) ||
        query.hwndTrack!=hwnd || query.dwFlags!=(TME_HOVER|TME_LEAVE) || query.dwHoverTime!=40 ||
        !TrackMouseEvent(&cancel)) return 50;
    query.dwFlags=TME_QUERY;
    if (!TrackMouseEvent(&query) || query.dwFlags!=TME_LEAVE || !TrackMouseEvent(&track)) return 51;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 52;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_MOUSEHOVER);
    if (msg.hwnd!=hwnd || msg.lParam!=point) return 56;
    HDC dc=GetDC(hwnd);
    HBRUSH marker=CreateSolidBrush(RGB(165,42,95));
    const RECT mark={8,0,16,8};
    if (!dc || !marker || !FillRect(dc,&mark,marker) || !ReleaseDC(hwnd,dc) || !DeleteObject(marker)) return 53;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 54;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_MOUSELEAVE);
    if (msg.hwnd!=hwnd || msg.wParam || msg.lParam) return 57;
    query.dwFlags=TME_QUERY;
    if (!TrackMouseEvent(&query) || query.hwndTrack || query.dwFlags) return 55;

    custom_hit=HTMAXBUTTON;
    dc=GetDC(hwnd);
    marker=CreateSolidBrush(RGB(55,155,105));
    if (!dc || !marker || !FillRect(dc,&mark,marker) || !ReleaseDC(hwnd,dc) || !DeleteObject(marker)) return 107;
    BOOL down=FALSE;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 108;
        if (msg.message>=WM_NCMOUSEMOVE && msg.message<=WM_NCLBUTTONUP) {
            if (msg.hwnd!=hwnd || msg.wParam!=HTMAXBUTTON || msg.pt.x!=screen.x || msg.pt.y!=screen.y ||
                msg.lParam!=MAKELPARAM(screen.x,screen.y) || GetMessagePos()!=(DWORD)msg.lParam) return 109;
            if (msg.message==WM_NCLBUTTONDOWN) {
                track.dwFlags=TME_NONCLIENT|TME_LEAVE;
                query.dwFlags=TME_QUERY;
                if (!TrackMouseEvent(&track) || !TrackMouseEvent(&query) ||
                    query.dwFlags!=track.dwFlags || query.hwndTrack!=hwnd) return 110;
                down=TRUE;
            }
        } else if (msg.message==WM_LBUTTONDOWN || msg.message==WM_LBUTTONUP) return 111;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_NCLBUTTONUP);
    if (!down) return 112;
    dc=GetDC(hwnd);
    marker=CreateSolidBrush(RGB(77,10,199));
    if (!dc || !marker || !FillRect(dc,&mark,marker) || !ReleaseDC(hwnd,dc) || !DeleteObject(marker)) return 113;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 114;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_NCMOUSELEAVE);
    if (msg.hwnd!=hwnd || msg.wParam || msg.lParam) return 115;
    RECT before,after;
    custom_hit=HTCAPTION;
    dc=GetDC(hwnd);
    marker=CreateSolidBrush(RGB(17,137,157));
    if (!GetWindowRect(hwnd,&before) || !dc || !marker || !FillRect(dc,&mark,marker) ||
        !ReleaseDC(hwnd,dc) || !DeleteObject(marker)) return 116;
    while (!exit_move) {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 117;
        DispatchMessageW(&msg);
    }
    custom_hit=0;
    if (enter_move!=1 || exit_move!=1 || GetCapture() || !GetWindowRect(hwnd,&after) ||
        after.left!=before.left+16 || after.top!=before.top+10 ||
        after.right!=before.right+16 || after.bottom!=before.bottom+10) return 118;
    return 0;
}

static int check_scroll(HWND hwnd)
{
    SCROLLINFO horizontal={.cbSize=sizeof(horizontal),.fMask=SIF_RANGE|SIF_PAGE|SIF_POS,
                           .nMin=3,.nMax=10,.nPage=2,.nPos=4};
    if (SetScrollInfo(hwnd,SB_HORZ,&horizontal,TRUE)!=4 || GetScrollPos(hwnd,SB_HORZ)!=4) return 89;
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_RANGE|SIF_PAGE|SIF_POS,
                     .nMin=-20,.nMax=100,.nPage=20,.nPos=100};
    if (SetScrollInfo(hwnd,SB_VERT,&info,TRUE)!=81 ||
        SetScrollPos(hwnd,SB_VERT,30,TRUE)!=81 || GetScrollPos(hwnd,SB_VERT)!=30) return 82;
    info.fMask=SIF_ALL;
    if (!GetScrollInfo(hwnd,SB_VERT,&info) || info.nMin!=-20 || info.nMax!=100 ||
        info.nPage!=20 || info.nPos!=30 || info.nTrackPos!=30) return 83;
    if (SetScrollPos(hwnd,SB_VERT,40,FALSE)!=30 || GetScrollPos(hwnd,SB_VERT)!=40) return 88;
    MSG msg;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 84;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_VSCROLL);
    if (msg.hwnd!=hwnd || msg.wParam!=SB_LINEDOWN || msg.lParam || GetScrollPos(hwnd,SB_VERT)!=40)
        return 85;
    if (!PeekMessageW(&msg,hwnd,WM_VSCROLL,WM_VSCROLL,PM_REMOVE) || msg.wParam!=SB_ENDSCROLL)
        return 86;
    info.fMask=SIF_RANGE|SIF_PAGE;
    info.nMin=10; info.nMax=5; info.nPage=20;
    if (SetScrollInfo(hwnd,SB_VERT,&info,TRUE)!=0 || !GetScrollInfo(hwnd,SB_VERT,&info) ||
        info.nMin || info.nMax || info.nPage!=1) return 87;
    if (GetScrollPos(hwnd,SB_HORZ)!=4) return 90;
    horizontal.nMax=3;
    if (SetScrollInfo(hwnd,SB_HORZ,&horizontal,TRUE)!=3) return 91;
    return 0;
}

static int check_system_menu(HWND hwnd)
{
    HMENU menu=GetSystemMenu(hwnd,FALSE);
    if (!menu || menu!=GetSystemMenu(hwnd,FALSE) || GetMenuItemID(menu,6)!=SC_CLOSE ||
        EnableMenuItem(menu,SC_CLOSE,MF_GRAYED)!=MF_ENABLED ||
        !RemoveMenu(menu,SC_MOVE,MF_BYCOMMAND) ||
        !AppendMenuW(menu,MF_STRING,0x1230,L"Guest &command")) return 92;
    MSG msg;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 93;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_SYSCOMMAND);
    if (msg.hwnd!=hwnd || msg.wParam!=0x1230 || GetSystemMenu(hwnd,TRUE) ||
        GetMenuItemID(GetSystemMenu(hwnd,FALSE),6)!=SC_CLOSE) return 94;
    const UINT commands[]={SC_MAXIMIZE,SC_RESTORE,SC_CLOSE};
    for (UINT i=0;i<sizeof(commands)/sizeof(*commands);i++) {
        do {
            if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 95;
            DispatchMessageW(&msg);
        } while (msg.message!=WM_SYSCOMMAND);
        WINDOWPLACEMENT placement={.length=sizeof(placement)};
        if (msg.hwnd!=hwnd || msg.wParam!=commands[i] ||
            !GetWindowPlacement(hwnd,&placement) ||
            placement.showCmd!=(i==0 ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL) ||
            placement.rcNormalPosition.left!=30 || placement.rcNormalPosition.bottom!=220) return 96;
    }
    if (system_close_count!=1) return 98;
    return 0;
}

int start(void)
{
    if (GetCommandLineW()[0]==L'p') return clipboard_peer();
    HINSTANCE module=GetModuleHandleW(NULL);
    const LPCWSTR icon_name=MAKEINTRESOURCEW(101);
    HICON shared=LoadIconW(module,icon_name);
    HICON owned=LoadImageW(module,icon_name,IMAGE_ICON,0,0,LR_DEFAULTCOLOR);
    HICON also_shared=LoadImageW(module,icon_name,IMAGE_ICON,0,0,LR_SHARED);
    if (!shared || !owned || !also_shared) return !shared ? 37 : !owned ? 38 : 39;
    if (owned==shared || owned==also_shared) return 40;
    if (!DestroyIcon(owned)) return 43;
    if (!DestroyIcon(shared)) return 41;
    if (!DestroyIcon(shared)) return 45;
    if (!DestroyIcon(also_shared)) return 46;
    if (DestroyIcon(owned) || DestroyIcon((HICON)(ULONG_PTR)1)) return 44;
    int frame_result=check_client_frame();
    if (frame_result) return frame_result;
    WNDCLASSEXW cls = {0};
    cls.cbSize = sizeof(cls);
    cls.style = CS_HREDRAW | CS_VREDRAW;
    cls.lpfnWndProc = probe_window;
    cls.hCursor = LoadCursorW(NULL,IDC_IBEAM);
    cls.lpszClassName = L"ExecuteMessageProbe";
    if (!RegisterClassExW(&cls)) return 1;
    HMENU menu = CreatePopupMenu();
    HMENU submenu = CreatePopupMenu();
    if (!menu || !submenu || !AppendMenuW(menu, MF_POPUP, (UINT_PTR)submenu, L"Popup")) return 18;
    DPI_AWARENESS_CONTEXT baseline=GetThreadDpiAwarenessContext();
    DPI_AWARENESS_CONTEXT previous=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    DPI_AWARENESS_CONTEXT thread_dpi=GetThreadDpiAwarenessContext();
    if (!baseline || !previous || !thread_dpi || thread_dpi==baseline ||
        SetThreadDpiAwarenessContext((DPI_AWARENESS_CONTEXT)(UINT_PTR)123) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || GetThreadDpiAwarenessContext()!=thread_dpi) return 59;
    HANDLE thread=CreateThread(NULL,0,verify_default_thread_dpi,baseline,0,NULL);
    DWORD thread_code=0;
    if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&thread_code) || thread_code!=7 || !CloseHandle(thread)) return 60;
    HWND hwnd = CreateWindowExW(0, cls.lpszClassName, L"Message Probe", WS_OVERLAPPEDWINDOW,
                                10, 10, 200, 150, NULL, menu, NULL, &cls);
    if (!hwnd) return 2;
    const LONG_PTR data=(LONG_PTR)0xfedcba9876543210ull;
    if (GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=(LONG_PTR)&cls) return 62;
    if (SendMessageW(hwnd,WM_COMMAND,0,0)!=(LONG_PTR)&cls) return 63;
    if (SetWindowLongPtrW(hwnd,GWLP_USERDATA,data)!=(LONG_PTR)&cls) return 64;
    if (GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=data) return 65;
    thread=CreateThread(NULL,0,swap_user_data,hwnd,0,NULL);
    if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&thread_code) || thread_code!=7 || !CloseHandle(thread) ||
        GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=42) return 68;
    if (SetWindowLongPtrW(hwnd,GWLP_USERDATA,0)!=42) return 66;
    if (GetWindowLongPtrW(hwnd,GWLP_USERDATA)) return 67;
    if (GetWindowDpiAwarenessContext(hwnd)!=thread_dpi || GetDpiForWindow(hwnd)!=96 ||
        SetThreadDpiAwarenessContext(previous)!=thread_dpi ||
        GetThreadDpiAwarenessContext()!=baseline || GetWindowDpiAwarenessContext(hwnd)!=thread_dpi) return 61;
    const int delayed_status=check_delayed_clipboard(hwnd);
    if (delayed_status) return delayed_status;
    const int clipboard_status=check_clipboard(hwnd);
    if (clipboard_status) return clipboard_status;
    if (GetMenu(hwnd) != menu || GetSubMenu(menu, 0) != submenu || GetSubMenu(menu, 1)) return 19;
    if (ShowWindow(hwnd, SW_SHOWNOACTIVATE) || !IsWindowVisible(hwnd) || shown_count != 1 ||
        !ShowWindow(hwnd, SW_HIDE) || IsWindowVisible(hwnd) || hidden_count != 1) return 20;
    if (SendMessageW(hwnd, WM_APP + 4, 0x9999888877776666ull, 0x12345678) !=
        (LRESULT)(0x9999888877776666ull ^ 0x12345678)) return 21;
    UINT x, y;
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!monitor || GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y) != S_OK ||
        x != GetDpiForSystem() || y != x ||
        GetDpiForMonitor(monitor, MDT_RAW_DPI, &x, &y) != HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)) return 22;
    DEVICE_SCALE_FACTOR scale = SCALE_200_PERCENT;
    if (GetScaleFactorForMonitor(monitor, &scale) != S_OK || scale != (GetDpiForSystem()*100+48)/96 ||
        GetScaleFactorForMonitor(monitor, NULL) != E_POINTER) return 130;
    scale = SCALE_200_PERCENT;
    if (SUCCEEDED(GetScaleFactorForMonitor(NULL, &scale)) || scale != SCALE_100_PERCENT) return 131;
    UINT event = RegisterWindowMessageW(L"ExecuteMessageProbe.Event");
    if (event < 0xc000 || RegisterWindowMessageW(L"executemessageprobe.event") != event) return 23;
    HACCEL table = LoadAcceleratorsW(NULL, MAKEINTRESOURCEW(17));
    ACCEL key;
    if (!table || CopyAcceleratorTableW(table, &key, 1) != 1 ||
        key.key != L'A' || key.cmd != 4001 ||
        key.fVirt != (FVIRTKEY | FCONTROL) || !DestroyAcceleratorTable(table)) return 24;
    WCHAR *copy;
    if (SHStrDupW(L"DPI", &copy) != S_OK || !copy ||
        copy[0] != L'D' || copy[1] != L'P' || copy[2] != L'I' || copy[3] ||
        !HeapFree(GetProcessHeap(), 0, copy)) return 25;
    int status = check_messages(hwnd);
    if (!status) status = check_timer();
    if (!status) status = check_brush();
    if (status) return status;
    MSG msg;
    if (!PostMessageW(hwnd, WM_KEYDOWN, 'A', 0x001e0001) ||
        !PeekMessageW(&msg, hwnd, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE) ||
        !TranslateMessage(&msg) ||
        PeekMessageW(&msg, hwnd, WM_CHAR, WM_CHAR, PM_REMOVE)) return 26;
    /* A plain Unicode window has no active TSF document. */
    const WCHAR committed[]={0xd55c,0xd83d,0xde00};
    for (unsigned i=0;i<3;i++) SendMessageW(hwnd,WM_IME_CHAR,committed[i],1);
    for (unsigned i=0;i<3;i++)
        if (!PeekMessageW(&msg,hwnd,WM_CHAR,WM_CHAR,PM_REMOVE) ||
            msg.wParam!=committed[i] || msg.lParam!=1) return 128;
    if (PeekMessageW(&msg,hwnd,WM_CHAR,WM_CHAR,PM_REMOVE)) return 129;
    ShowWindow(hwnd, SW_SHOW);
    if (GetFocus()!=hwnd || EnableWindow(hwnd,FALSE) || IsWindowEnabled(hwnd) || GetFocus() ||
        !EnableWindow(hwnd,FALSE) || IsWindowEnabled(hwnd) ||
        !EnableWindow(hwnd,TRUE) || !IsWindowEnabled(hwnd) ||
        EnableWindow(hwnd,TRUE) || canceled_count!=2 || disabled_count!=1 || enabled_count!=1) return 69;
    HWND other=CreateWindowExW(0,cls.lpszClassName,L"Activation Probe",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                               300,40,120,90,NULL,NULL,NULL,NULL);
    if (!other) return 75;
    HMENU first_menu=GetSystemMenu(hwnd,FALSE),other_menu=GetSystemMenu(other,FALSE);
    if (!first_menu || !other_menu || first_menu==other_menu) return 97;
    const unsigned activated=activation_count,deactivated=deactivation_count;
    if (GetActiveWindow()!=other || SetActiveWindow(hwnd)!=other || GetActiveWindow()!=hwnd ||
        GetFocus()!=hwnd || activation_count!=activated+1 || deactivation_count!=deactivated+1 ||
        SetActiveWindow(NULL)!=hwnd || GetActiveWindow() || GetFocus() ||
        SetActiveWindow(hwnd) || GetActiveWindow()!=hwnd || GetFocus()!=hwnd ||
        !DestroyWindow(other) || HeapValidate(GetProcessHeap(),0,other_menu) ||
        GetSystemMenu(hwnd,FALSE)!=first_menu) return 76;
    if (!RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_NOCHILDREN) || paint_count ||
        !UpdateWindow(hwnd) || paint_count != 1 ||
        !UpdateWindow(hwnd) || paint_count != 1 ||
        !RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_NOCHILDREN | RDW_UPDATENOW) ||
        paint_count != 2) return 31;
    internal_paint=1;
    MSG paint;
    if (!RedrawWindow(hwnd,NULL,NULL,RDW_INTERNALPAINT) ||
        !RedrawWindow(hwnd,NULL,NULL,RDW_NOINTERNALPAINT) ||
        PeekMessageW(&paint,hwnd,WM_PAINT,WM_PAINT,PM_REMOVE) ||
        !RedrawWindow(hwnd,NULL,NULL,RDW_INTERNALPAINT) ||
        !RedrawWindow(hwnd,NULL,NULL,RDW_INTERNALPAINT) ||
        !PeekMessageW(&paint,hwnd,WM_PAINT,WM_PAINT,PM_NOREMOVE) ||
        !PeekMessageW(&paint,hwnd,WM_PAINT,WM_PAINT,PM_REMOVE)) return 122;
    DispatchMessageW(&paint);
    if (internal_paint!=2 || PeekMessageW(&paint,hwnd,WM_PAINT,WM_PAINT,PM_REMOVE) ||
        !UpdateWindow(hwnd) || internal_paint!=2) return 123;
    internal_paint=0;
    RECT window, client;
    const unsigned previous_move=moved_count, previous_size=sized_count;
    WINDOWPLACEMENT placement={.length=sizeof(placement)};
    if (!GetWindowPlacement(hwnd,&placement) || placement.showCmd!=SW_SHOWNORMAL ||
        placement.ptMinPosition.x!=-1 || placement.ptMaxPosition.y!=-1) return 77;
    placement.rcNormalPosition=(RECT){30,40,260,220};
    placement.showCmd=SW_SHOWNOACTIVATE;
    if (!SetWindowPlacement(hwnd,&placement) || !GetWindowPlacement(hwnd,&placement) ||
        placement.rcNormalPosition.left!=30 || placement.rcNormalPosition.bottom!=220 ||
        !GetWindowRect(hwnd, &window) || !GetClientRect(hwnd, &client) ||
        window.left != 30 || window.top != 40 || window.right != 260 || window.bottom != 220 ||
        client.right <= 0 || client.right >= 230 || client.bottom <= 0 || client.bottom >= 180 ||
        moved_count != previous_move + 1 || sized_count != previous_size + 1) return 32;
    if (!MoveWindow(hwnd,30,40,230,180,TRUE)) return 78;
    placement.showCmd=SW_SHOWMAXIMIZED;
    if (!SetWindowPlacement(hwnd,&placement) || !GetWindowPlacement(hwnd,&placement) ||
        placement.showCmd!=SW_SHOWMAXIMIZED || placement.rcNormalPosition.left!=30 ||
        placement.rcNormalPosition.bottom!=220 || !GetWindowRect(hwnd,&window) ||
        window.left || window.top || window.right<=260) return 79;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 80;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_KEYDOWN || msg.wParam!=VK_F2);
    BYTE keys[256]={0};
    WCHAR translated[4];
    if (!GetKeyboardType(0) || GetKeyboardType(2)<10 || GetKeyboardType(3) ||
        ToUnicode('A',0x1e,keys,translated,4,0)!=1 || translated[0]!='a') return 123;
    if (GetKeyState(VK_F2)>=0 || GetKeyState(VK_F2)>=0 ||
        !GetKeyboardState(keys) || !(keys[VK_F2]&0x80)) return 82;
    do {
        if (GetMessageW(&msg,NULL,0,0)!=TRUE) return 83;
        DispatchMessageW(&msg);
    } while (msg.message!=WM_KEYUP || msg.wParam!=VK_F2);
    if (GetKeyState(VK_F2)<0 || GetKeyState(VK_F2)<0 ||
        !GetKeyboardState(keys) || (keys[VK_F2]&0x80)) return 84;
    if (!ShowWindow(hwnd,SW_MINIMIZE) || !IsIconic(hwnd) || IsZoomed(hwnd) || !IsWindowVisible(hwnd) ||
        !GetWindowPlacement(hwnd,&placement) || placement.showCmd!=SW_SHOWMINIMIZED ||
        !(placement.flags&WPF_RESTORETOMAXIMIZED) || placement.rcNormalPosition.left!=30 ||
        placement.rcNormalPosition.bottom!=220) return 119;
    if (!ShowWindow(hwnd,SW_RESTORE) || IsIconic(hwnd) || !IsZoomed(hwnd) ||
        !GetWindowPlacement(hwnd,&placement) || placement.flags || placement.showCmd!=SW_SHOWMAXIMIZED ||
        placement.rcNormalPosition.left!=30 || placement.rcNormalPosition.bottom!=220) return 120;
    placement.showCmd=SW_RESTORE;
    if (!SetWindowPlacement(hwnd,&placement) || !GetWindowPlacement(hwnd,&placement) ||
        placement.showCmd!=SW_SHOWNORMAL || !GetWindowRect(hwnd,&window) ||
        window.left!=30 || window.top!=40 || window.right!=260 || window.bottom!=220) return 81;
    SendMessageW(hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0);
    if (!IsIconic(hwnd) || !GetWindowPlacement(hwnd,&placement) || placement.flags ||
        placement.showCmd!=SW_SHOWMINIMIZED || !IsWindowVisible(hwnd)) return 121;
    if (GetActiveWindow()==hwnd || GetFocus()==hwnd) return 132;
    SendMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
    if (IsIconic(hwnd) || IsZoomed(hwnd) || !GetWindowRect(hwnd,&window) ||
        window.left!=30 || window.top!=40 || window.right!=260 || window.bottom!=220) return 122;
    if (GetActiveWindow()!=hwnd || GetFocus()!=hwnd) return 133;
    const int scroll_status=check_scroll(hwnd);
    if (scroll_status) return scroll_status;
    const int system_menu_status=check_system_menu(hwnd);
    if (system_menu_status) return system_menu_status;
    TRACKMOUSEEVENT outside={sizeof(outside),TME_LEAVE,hwnd,0};
    if (!TrackMouseEvent(&outside) || !PeekMessageW(&msg,hwnd,WM_MOUSELEAVE,WM_MOUSELEAVE,PM_REMOVE) ||
        msg.wParam || msg.lParam) return 47;
    if ((status=check_client_dc(hwnd))) return status;
    if (SetFocus(hwnd) == NULL && GetFocus() != hwnd) return 27;
    if ((status=check_mouse(hwnd))) return status;
    unsigned keydowns = 0;
    for (;;) {
        if (GetMessageW(&msg, NULL, 0, 0) != TRUE) return 28;
        if (msg.hwnd == hwnd && msg.message == WM_KEYDOWN && msg.wParam == 'A') {
            if (!TranslateMessage(&msg) || !TranslateMessage(&msg)) return 29;
            keydowns++;
        }
        if (msg.message == WM_CHAR) break;
        DispatchMessageW(&msg);
    }
    if (msg.hwnd != hwnd || msg.wParam != L'a' || keydowns != 1 ||
        PeekMessageW(&msg, hwnd, WM_CHAR, WM_CHAR, PM_REMOVE)) return 30;
    HMENU system=GetSystemMenu(hwnd,FALSE);
    return DestroyWindow(hwnd) && system && !HeapValidate(GetProcessHeap(),0,system) ? 42 : 17;
}
