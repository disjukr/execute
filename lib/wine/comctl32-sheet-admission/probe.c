#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <intrin.h>
#include "admission.h"

extern int __cdecl _cputs(const char *);
static HWND owner;
static HPROPSHEETPAGE first,second;
static UINT_PTR ticket;
static PROPSHEETHEADERW header;
static unsigned added,released,release_order[6];
static BOOL check_reentry,bad;

static UINT CALLBACK page_callback(HWND hwnd,UINT msg,PROPSHEETPAGEW *page)
{
    if (hwnd || !page) bad=TRUE;
    if (msg==PSPCB_ADDREF) ++added;
    else if (msg==PSPCB_RELEASE) {
        if (released>=ARRAYSIZE(release_order)) bad=TRUE;
        else release_order[released++]=(unsigned)page->lParam;
        if (check_reentry) {
            struct sheet_admission_snapshot rejected;
            if (DestroyPropertySheetPage(first) || DestroyPropertySheetPage(second) ||
                ExecuteCloseSheetReservation(ticket) || ExecuteReadSheetReservation(ticket,0,&rejected) ||
                ExecuteReserveSheetPages(&header)) bad=TRUE;
        }
    } else bad=TRUE;
    return 1;
}

static HPROPSHEETPAGE make_page(unsigned id,HINSTANCE instance)
{
    static const struct {DLGTEMPLATE core; WORD menu,cls,caption;} dialog={
        .core={.style=WS_CHILD|DS_CONTROL,.cdit=0,.cx=50,.cy=30},
    };
    PROPSHEETPAGEW desc;
    __stosb((BYTE *)&desc,0,sizeof(desc));
    desc.dwSize=sizeof(desc);
    desc.dwFlags=PSP_DLGINDIRECT|PSP_USECALLBACK;
    desc.hInstance=instance;
    desc.pResource=&dialog.core;
    desc.pfnCallback=page_callback;
    desc.lParam=id;
    return CreatePropertySheetPageW(&desc);
}

static DWORD WINAPI foreign(void *unused)
{
    (void)unused;
    struct sheet_admission_snapshot result;
    return !ExecuteReadSheetReservation(ticket,0,&result) && !ExecuteAdoptReservedSheetPages(ticket) &&
           !ExecuteCloseSheetReservation(ticket) && !ExecuteReserveSheetPages(&header) &&
           !DestroyPropertySheetPage(first) && !DestroyPropertySheetPage(second) ? 42 : 1;
}

int start(void)
{
    const HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW standard={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"Execute Sheet Reservation Owner"};
    if (!instance || !RegisterClassW(&standard)) return 10;
    owner=CreateWindowExW(0,standard.lpszClassName,L"Reservation owner, not a modal",WS_POPUP|WS_VISIBLE,
        10,10,140,90,NULL,NULL,NULL,NULL);
    if (!owner || GetActiveWindow()!=owner || !IsWindowEnabled(owner)) return 11;
    first=make_page(10,instance); second=make_page(20,instance);
    if (!first || !second || first==second || added!=2 || released) return 12;
    HPROPSHEETPAGE input[]={first,second};
    WCHAR caption[]=L"Page settings";
    header.dwSize=sizeof(header);
    header.dwFlags=PSH_NOCONTEXTHELP|PSH_USEICONID|PSH_NOAPPLYNOW;
    header.hwndParent=owner;
    header.hInstance=instance;
    header.pszIcon=MAKEINTRESOURCEW(0x21c);
    header.pszCaption=caption;
    header.nPages=2;
    header.phpage=input;

    if (ExecuteReserveSheetPages(NULL)) return 13;
    --header.dwSize;
    if (ExecuteReserveSheetPages(&header)) return 14;
    ++header.dwSize;
    header.dwFlags|=PSH_PROPSHEETPAGE;
    if (ExecuteReserveSheetPages(&header)) return 15;
    header.dwFlags&=~PSH_PROPSHEETPAGE;
    header.nStartPage=1;
    if (ExecuteReserveSheetPages(&header)) return 16;
    header.nStartPage=0;
    header.nPages=MAXPROPPAGES+1;
    if (ExecuteReserveSheetPages(&header)) return 17;
    header.nPages=2;
    header.hwndParent=(HWND)first;
    if (ExecuteReserveSheetPages(&header)) return 18;
    header.hwndParent=owner;
    header.pszIcon=L"not a declared resource ID";
    if (ExecuteReserveSheetPages(&header)) return 19;
    header.pszIcon=MAKEINTRESOURCEW(0x21c);
    input[1]=first;
    if (ExecuteReserveSheetPages(&header)) return 20;
    input[1]=(HPROPSHEETPAGE)owner;
    if (ExecuteReserveSheetPages(&header)) return 21;
    input[1]=second;
    ticket=ExecuteReserveSheetPages(&header);
    if (!ticket || ExecuteReserveSheetPages(&header) || DestroyPropertySheetPage(first) ||
        DestroyPropertySheetPage((HPROPSHEETPAGE)ticket) || added!=2 || released) return 22;
    HANDLE peer=CreateThread(NULL,0,foreign,NULL,0,NULL);
    DWORD peer_result;
    if (!peer || WaitForSingleObject(peer,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(peer,&peer_result) || peer_result!=42 || !CloseHandle(peer)) return 23;
    /* Caller buffer can change immediately; owned copy and original page leases stay stable. */
    const DWORD flags=header.dwFlags;
    caption[0]=L'X'; input[1]=first;header.dwFlags=0;
    struct sheet_admission_snapshot snapshot;
    if (ExecuteReadSheetReservation(ticket,2,&snapshot) ||
        !ExecuteReadSheetReservation(ticket,1,&snapshot) ||
        snapshot.owner!=owner || snapshot.instance!=instance || snapshot.flags!=flags ||
        snapshot.icon!=0x21c || snapshot.page!=second || snapshot.count!=2 ||
        snapshot.caption[0]!=L'P' || snapshot.caption[13]!=0 ||
        !ExecuteCloseSheetReservation(ticket) || ExecuteCloseSheetReservation(ticket) || released) return 24;
    caption[0]=L'P'; input[1]=second; header.dwFlags=flags;
    _cputs("header-reserved-then-rolled-back");

    const UINT_PTR previous=ticket;
    ticket=ExecuteReserveSheetPages(&header);
    if (!ticket || ticket==previous || ExecuteAdoptReservedSheetPages(previous) ||
        !ExecuteAdoptReservedSheetPages(ticket) || ExecuteAdoptReservedSheetPages(ticket) ||
        DestroyPropertySheetPage(first) || !IsWindowEnabled(owner) || released) return 25;
    check_reentry=TRUE;
    if (!ExecuteCloseSheetReservation(ticket) || ExecuteCloseSheetReservation(ticket) ||
        DestroyPropertySheetPage(first) || DestroyPropertySheetPage(second) || bad || released!=2 ||
        release_order[0]!=20 || release_order[1]!=10) return 26;
    check_reentry=FALSE;
    _cputs("typed-pages-released-once-in-reverse");

    first=make_page(30,instance);
    if (!first || added!=3) return 27;
    input[0]=first; header.nPages=1;
    ticket=ExecuteReserveSheetPages(&header);
    if (!ticket || !DestroyWindow(owner) || ExecuteAdoptReservedSheetPages(ticket) ||
        !ExecuteCloseSheetReservation(ticket) || released!=2 ||
        !DestroyPropertySheetPage(first) || released!=3 || release_order[2]!=30 || bad) return 28;
    _cputs("retired-owner-rolls-back-before-adoption");
    return 42;
}
