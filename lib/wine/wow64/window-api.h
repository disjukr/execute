DWORD DisplayTicks(void);
BOOL GuestDisplaySettings(LPCWSTR,DWORD,DEVMODEW *);
HMONITOR GuestMonitor(LONG,LONG,DWORD);
BOOL WINAPI EnumDisplaySettingsW(LPCWSTR name,DWORD mode,DEVMODEW *dm) {return GuestDisplaySettings(name,mode,dm);}
HMONITOR WINAPI MonitorFromPoint(POINT p,DWORD flags) {return GuestMonitor(p.x,p.y,flags);}
UINT GuestMapKey(UINT,UINT);
int GuestKeyboardType(int);
HWND GuestDesktop(void);
UINT WINAPI MapVirtualKeyW(UINT key,UINT mode) {return GuestMapKey(key,mode);}
UINT WINAPI MapVirtualKeyA(UINT key,UINT mode) {return GuestMapKey(key,mode);}
int WINAPI GetKeyboardType(int kind) {return GuestKeyboardType(kind);}
HWND WINAPI GetDesktopWindow(void) {return GuestDesktop();}

static struct window_timer { struct window_timer *next;HWND hwnd;UINT_PTR id;TIMERPROC proc;DWORD period,due; } *timers;
static HCURSOR cursor=(HCURSOR)(UINT_PTR)32512;
HCURSOR WINAPI GetCursor(void) { return cursor; }
HCURSOR WINAPI SetCursor(HCURSOR value)
{
    HCURSOR old=cursor;
    cursor=value;
    if (IS_INTRESOURCE(value)) GuiRequest(NULL,GUI_SET_CURSOR_SHAPE,(UINT_PTR)value,NULL);
    return old;
}
UINT_PTR WINAPI SetTimer(HWND hwnd,UINT_PTR id,UINT period,TIMERPROC proc)
{
    struct window_timer *t=timers;
    while(t && (t->hwnd!=hwnd || t->id!=id)) t=t->next;
    if(!t){t=HeapAlloc(GetProcessHeap(),0,sizeof(*t));if(!t)return 0;t->next=timers;timers=t;}
    t->hwnd=hwnd;t->id=id?id:(UINT_PTR)t;t->proc=proc;t->period=max(10,period);t->due=DisplayTicks()+t->period;
    return t->id;
}
BOOL WINAPI KillTimer(HWND hwnd,UINT_PTR id)
{
    struct window_timer **entry=&timers;
    while (*entry && ((*entry)->hwnd!=hwnd || (*entry)->id!=id)) entry=&(*entry)->next;
    if (!*entry) return FALSE;
    struct window_timer *timer=*entry;
    *entry=timer->next;
    return HeapFree(GetProcessHeap(),0,timer);
}
BOOL WINAPI PeekMessageA(MSG *msg,HWND hwnd,UINT first,UINT last,UINT flags)
{
    if(!msg || hwnd || first || last)return FALSE;
    if(read_window_message(msg,GUI_PEEK_MESSAGE,flags)) return TRUE;
    DWORD now=DisplayTicks();
    for(struct window_timer *t=timers;t;t=t->next) if((LONG)(now-t->due)>=0) {
        *msg=(MSG){.hwnd=t->hwnd,.message=WM_TIMER,.wParam=t->id,.lParam=(LPARAM)t->proc,.time=now};
        if(flags&PM_REMOVE)t->due=now+t->period;
        return TRUE;
    }
    return FALSE;
}
BOOL WINAPI PeekMessageW(MSG *msg,HWND hwnd,UINT first,UINT last,UINT flags)
{
    return PeekMessageA(msg,hwnd,first,last,flags);
}
BOOL WINAPI GetMessageA(MSG *msg,HWND h,UINT first,UINT last)
{
    BOOL ret;
    if(PeekMessageA(msg,h,first,last,PM_REMOVE)) ret=msg->message!=WM_QUIT;
    else ret=GetMessageW(msg,h,first,last);
    return ret;
}
BOOL WINAPI GetKeyboardState(BYTE *out) {return out && GuiRequest(NULL,GUI_KEYBOARD_STATE,0,(unsigned *)out);}
BOOL WINAPI TranslateMessage(const MSG *msg) {return FALSE;}
static void frame_size(HWND,int *,int *);
LRESULT WINAPI DispatchMessageA(const MSG *msg) {
    if(msg->message==0x80000001) {
        set_resize_state(msg);
        int dx,dy;frame_size(msg->hwnd,&dx,&dy);
        return SetWindowPos(msg->hwnd,NULL,0,0,LOWORD(msg->lParam)+dx,HIWORD(msg->lParam)+dy,
                            SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(msg->message==WM_TIMER && msg->lParam) {((TIMERPROC)msg->lParam)(msg->hwnd,WM_TIMER,msg->wParam,DisplayTicks());return 0;}
    return DispatchMessageW(msg);
}
BOOL WINAPI GetClientRect(HWND h,RECT *r) {unsigned v[4];if(!GuiRequest(h,GUI_CLIENT_RECT,0,v))return FALSE;*r=(RECT){0,0,v[0],v[1]};return TRUE;}
static DWORD window_style(HWND hwnd) {
    unsigned reply[4];return GuiRequest(hwnd,GUI_WINDOW_STYLE,0,reply)?reply[0]:0;
}
static void frame_size(HWND hwnd,int *w,int *h) {
    DWORD style=window_style(hwnd);
    *w=(style&WS_THICKFRAME)?2*GetSystemMetrics(SM_CXFRAME):0;
    *h=(style&WS_THICKFRAME)?2*GetSystemMetrics(SM_CYFRAME):0;
    if((style&WS_CAPTION)==WS_CAPTION)*h+=GetSystemMetrics(SM_CYCAPTION);
    if(GetMenu(hwnd))*h+=GetSystemMetrics(SM_CYMENU);
}
BOOL WINAPI GetWindowRect(HWND h,RECT *r) {
    if(!GetClientRect(h,r))return FALSE;
    int dx,dy;frame_size(h,&dx,&dy);r->right+=dx;r->bottom+=dy;return TRUE;
}
HDC WINAPI GetDC(HWND h) {return DisplayWindowDC(h);}
int WINAPI ReleaseDC(HWND h,HDC dc) {
    RECT r;if(!dc || dc!=DisplayWindowDC(h) || !GetClientRect(h,&r))return 0;
    SurfacePresent(h,DisplayBits(dc),(SIZE_T)r.right*r.bottom*4);return 1;
}
LRESULT WINAPI SendMessageA(HWND h,UINT msg,WPARAM w,LPARAM l) {WNDPROC proc=window_procedure(h);return proc?proc(h,msg,w,l):0;}
BOOL WINAPI ShowWindow(HWND h,int cmd) {WNDPROC proc=window_procedure(h);if(!proc)return FALSE;GuiRequest(h,cmd==SW_HIDE?GUI_HIDE:GUI_SHOW,0,NULL);if(cmd!=SW_HIDE) {focus_window(h,proc);InvalidateRect(h,NULL,FALSE);}return TRUE;}
HCURSOR WINAPI LoadCursorA(HINSTANCE mod,LPCSTR name) {return mod?(HCURSOR)FindResourceA(mod,name,(LPCSTR)RT_GROUP_CURSOR):(HCURSOR)name;}
__declspec(dllimport) HMENU DisplayMenu(HDC);
HMENU WINAPI GetMenu(HWND h) {return DisplayMenu(DisplayWindowDC(h));}
LRESULT WINAPI SendMessageW(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    WNDPROC proc=window_procedure(hwnd);
    return proc ? proc(hwnd,msg,wp,lp) : 0;
}
BOOL WINAPI SetWindowTextW(HWND hwnd,LPCWSTR text)
{
    return SendMessageW(hwnd,WM_SETTEXT,0,(LPARAM)text)!=0;
}
HCURSOR WINAPI LoadCursorW(HINSTANCE instance,LPCWSTR name)
{
    return instance ? (HCURSOR)FindResourceW(instance,name,(LPCWSTR)RT_GROUP_CURSOR) : (HCURSOR)name;
}

INT GuestMessageBox(HWND,LPCWSTR,LPCWSTR,UINT);
INT WINAPI MessageBoxW(HWND owner,LPCWSTR text,LPCWSTR title,UINT type)
{
    return GuestMessageBox(owner,text,title,type);
}
static WCHAR *box_string(LPCSTR text)
{
    if (!text) return NULL;
    int len=MultiByteToWideChar(CP_ACP,0,text,-1,NULL,0);
    if (!len) return NULL;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,len*sizeof(WCHAR));
    if (wide && !MultiByteToWideChar(CP_ACP,0,text,-1,wide,len)) {
        HeapFree(GetProcessHeap(),0,wide);
        return NULL;
    }
    return wide;
}
INT WINAPI MessageBoxA(HWND owner,LPCSTR text,LPCSTR title,UINT type)
{
    WCHAR *body=box_string(text),*caption=box_string(title);
    INT id=0;
    if ((!text || body) && (!title || caption)) id=MessageBoxW(owner,body,caption,type);
    if (body) HeapFree(GetProcessHeap(),0,body);
    if (caption) HeapFree(GetProcessHeap(),0,caption);
    return id;
}
#include "window-attributes.h"
#include "dialog-port.h"
BOOL WINAPI SetWindowTextA(HWND hwnd,LPCSTR text)
{
    if (!lookup_control(hwnd)) return SendMessageA(hwnd,WM_SETTEXT,0,(LPARAM)text)!=0;
    WCHAR *wide=box_string(text);
    if (text && !wide) return FALSE;
    BOOL result=SetWindowTextW(hwnd,wide);
    if (wide) HeapFree(GetProcessHeap(),0,wide);
    return result;
}
