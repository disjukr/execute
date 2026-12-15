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

static HCURSOR cursor=(HCURSOR)(UINT_PTR)32512;
HCURSOR WINAPI GetCursor(void) { return cursor; }
HCURSOR WINAPI SetCursor(HCURSOR value)
{
    HCURSOR old=cursor;
    cursor=value;
    if (IS_INTRESOURCE(value)) GuiRequest(NULL,GUI_SET_CURSOR_SHAPE,(UINT_PTR)value,NULL);
    return old;
}
HKL GuestKeyboardLayout(DWORD);
HKL WINAPI GetKeyboardLayout(DWORD thread) { return GuestKeyboardLayout(thread); }

#include "wine-user32-ansi-types.inc"
static struct wm_char_mapping_data *get_wmchar_data(BOOL create)
{
    /* The WoW64 host zeroes TEB32.User32Reserved for each guest thread.
     * Keep Wine's pending DBCS bytes and the 32-bit MSG in this thread. */
    _Static_assert(sizeof(struct wm_char_mapping_data)<=26*sizeof(DWORD),"TEB32.User32Reserved");
    return (void *)(__readfsdword(0x18)+0x44);
}
#include "wine-user32-ansi.inc"
BOOL WINAPI GetKeyboardState(BYTE *out) {return out && GuiRequest(NULL,GUI_KEYBOARD_STATE,0,(unsigned *)out);}
BOOL WINAPI TranslateMessage(const MSG *msg) {return FALSE;}
BOOL WINAPI GetClientRect(HWND h,RECT *r) {unsigned v[4];if(!GuiRequest(h,GUI_CLIENT_RECT,0,v))return FALSE;*r=(RECT){0,0,v[0],v[1]};return TRUE;}
static DWORD window_style(HWND hwnd) {
    unsigned reply[4];return GuiRequest(hwnd,GUI_WINDOW_STYLE,0,reply)?reply[0]:0;
}
static void frame_size(HWND hwnd,int *w,int *h) {
    DWORD style=window_style(hwnd);
    *w=2*GUEST_FRAME_BORDER(style);
    *h=*w+GUEST_CAPTION_INSET(style);
    if((style&WS_CAPTION) && GetMenu(hwnd))*h+=GUEST_FRAME_MENU;
}
BOOL WINAPI GetWindowRect(HWND h,RECT *r) {
    return r && GuiRequest(h,GUI_READ_WINDOW_GEOMETRY,WINDOW_GEOMETRY_RECT,(unsigned *)r);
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
