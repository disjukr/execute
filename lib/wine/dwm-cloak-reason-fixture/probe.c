#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include "../../process/process-services.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

int __cdecl _cputs(const char *);
static HWND owner,popup,grandchild,sibling;
static unsigned ticks;
static BOOL bad;
static const DWORD sentinel=0xedead432;
static const UINT color_owner=0x1e3150,color_popup=0x5a6f17,
                  color_grandchild=0x5b204b,color_sibling=0x234a38;

static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        const DWORD rgb=hwnd==owner?color_owner:hwnd==popup?color_popup:hwnd==grandchild?color_grandchild:color_sibling;
        if(!dc) {bad=TRUE; return 0;}
        HBRUSH brush=CreateSolidBrush(RGB(rgb>>16,rgb>>8,rgb));
        if(!brush || !FillRect(dc,&ps.rcPaint,brush)) bad=TRUE;
        if(brush) DeleteObject(brush);
        if(!EndPaint(hwnd,&ps)) bad=TRUE;
        return 0;
    }
    if(msg==WM_LBUTTONUP && hwnd==sibling) { ++ticks; return 0; }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static BOOL step(const char *label)
{
    const unsigned expected=ticks+1;
    MSG msg;
    _cputs(label);
    while(ticks<expected && !bad) {
        if(GetMessageW(&msg,NULL,0,0)<=0) return FALSE;
        DispatchMessageW(&msg);
    }
    return !bad && ticks==expected;
}
static BOOL cloak(HWND hwnd,BOOL on)
{
    return DwmSetWindowAttribute(hwnd,DWMWA_CLOAK,&on,sizeof(on))==S_OK;
}
static DWORD query(HWND hwnd)
{
    DWORD value=sentinel;
    return DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&value,sizeof(value))==S_OK ? value : sentinel;
}
static BOOL invalid(HWND hwnd)
{
    DWORD value=sentinel;
    return DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&value,sizeof(value))==E_HANDLE && value==sentinel;
}
static BOOL looks_owned(HWND wnd,HWND actual_owner,DWORD actual_reason)
{
    return IsWindow(wnd) && IsWindowVisible(wnd) && GetWindow(wnd,GW_OWNER)==actual_owner && query(wnd)==actual_reason;
}
static BOOL reassign(HWND wnd,HWND old,HWND next)
{
    unsigned reply[4];
    /* The compact ordinary setter still rejects GWLP_HWNDPARENT. Use the
     * real existing owner broker only inside this authored test. */
    return GetWindow(wnd,GW_OWNER)==old &&
        !SetWindowLongPtrW(wnd,GWLP_HWNDPARENT,(LONG_PTR)next) &&
        GetLastError()==ERROR_INVALID_INDEX && GetWindow(wnd,GW_OWNER)==old &&
        GuiRequest(wnd,GUI_SET_OWNER,(unsigned)(ULONG_PTR)next,reply) &&
        GetWindow(wnd,GW_OWNER)==next;
}
int start(void)
{
    const DWORD style=WS_POPUP|WS_VISIBLE;
    WNDCLASSW wc={.lpfnWndProc=proc,.lpszClassName=L"Execute DWM owned cloak proof"};
    if(!RegisterClassW(&wc)) return 20;
    owner=CreateWindowExW(0,wc.lpszClassName,L"Cloak root",style,16,20,116,80,NULL,NULL,NULL,NULL);
    popup=CreateWindowExW(0,wc.lpszClassName,L"Cloak popup",style,151,20,116,80,owner,NULL,NULL,NULL);
    grandchild=CreateWindowExW(0,wc.lpszClassName,L"Cloak grandpopup",style,287,20,116,80,popup,NULL,NULL,NULL);
    sibling=CreateWindowExW(0,wc.lpszClassName,L"Cloak independent",style,423,20,116,80,NULL,NULL,NULL,NULL);
    if(!owner||!popup||!grandchild||!sibling) return 21;
    if(!looks_owned(owner,NULL,0) || !looks_owned(popup,owner,0) || !looks_owned(grandchild,popup,0) ||
       !looks_owned(sibling,NULL,0) || !invalid(NULL) || !invalid((HWND)(ULONG_PTR)0x4321)) return 22;
    if(!step("all-real-windows-visible") || !cloak(owner,TRUE)) return 23;
    DWORD reason=query(popup);
    if(reason!=DWM_CLOAKED_APP && reason!=DWM_CLOAKED_INHERITED) return 24;
    if(!looks_owned(owner,NULL,DWM_CLOAKED_APP) || !looks_owned(popup,owner,reason) ||
       !looks_owned(grandchild,popup,reason) || !looks_owned(sibling,NULL,0)) return 25;
    _cputs(reason==DWM_CLOAKED_INHERITED?"pure-owner-reason-4":"legacy-owner-reason-1");
    if(!step("root-cloaks-own-chain") || !cloak(owner,FALSE) ||
       !looks_owned(owner,NULL,0) || !looks_owned(popup,owner,0) ||
       !looks_owned(grandchild,popup,0)) return 26;
    if(!step("root-chain-revealed") || !cloak(popup,TRUE) ||
       !looks_owned(owner,NULL,0) || !looks_owned(popup,owner,DWM_CLOAKED_APP) ||
       !looks_owned(grandchild,popup,reason)) return 27;
    if(!step("direct-popup-with-inherited-grandpopup") || !reassign(grandchild,popup,sibling) ||
       !looks_owned(grandchild,sibling,0) || !looks_owned(popup,owner,DWM_CLOAKED_APP) ||
       !looks_owned(sibling,NULL,0)) return 28;
    if(!step("reparent-reveals-grandpopup") || !reassign(grandchild,sibling,popup) ||
       !looks_owned(grandchild,popup,reason)) return 29;
    if(!step("same-owner-recloaks-live-grandpopup") ||
       !DestroyWindow(grandchild) || IsWindow(grandchild) || !invalid(grandchild) ||
       !DestroyWindow(popup) || IsWindow(popup) || !invalid(popup) ||
       !looks_owned(owner,NULL,0) || !looks_owned(sibling,NULL,0)) return 30;
    if(!step("retired-cloak-queries-stay-unhandled")) return 31;
    return DestroyWindow(owner)&&DestroyWindow(sibling)&&!bad ? 42:32;
}
