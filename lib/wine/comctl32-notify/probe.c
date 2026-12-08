#include <windows.h>
#include <commctrl.h>

LRESULT WINAPI execute_SendNotify(HWND,HWND,UINT,NMHDR *);

struct Payload { NMHDR header; UINT64 cookie; };
static HWND target,source;
static struct Payload payload;
static UINT id;
static const UINT outer=0xff331ce1,inner=0xff331ce2,provided=0xff331ce3,temporary=0xff331ce4;
static const UINT64 initial=0x25aaace45e11;
static const UINT64 after=0xefd123467891;
static const UINT_PTR wide_id=(UINT_PTR)0x71718192a3b4c5d6ull;
static const LRESULT reply=(LRESULT)0xf36b49508fe363b0ull;
static UINT events;

#define CHECK(expr,code) do { if (!(expr)) ExitProcess(code); } while (0)

static LRESULT CALLBACK wndproc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message!=WM_NOTIFY) return DefWindowProcW(hwnd,message,wparam,lparam);
    const NMHDR *header=(const NMHDR *)lparam;
    CHECK(hwnd==target && header,21);
    switch (header->code) {
    case outer:
        CHECK(++events==1 && header==&payload.header && header->hwndFrom==source &&
            header->idFrom==id && wparam==id && payload.cookie==initial,22);
        CHECK(execute_SendNotify(target,NULL,inner,NULL)==37 && events==2,23);
        payload.cookie=after;
        return reply;
    case inner:
        CHECK(++events==2 && !header->idFrom && !header->hwndFrom && !wparam,24);
        return 37;
    case provided:
        CHECK(++events==3 && header==&payload.header && header->idFrom==wide_id &&
            header->hwndFrom==source && wparam==(UINT)wide_id && payload.cookie==after,25);
        return -77;
    case temporary:
        CHECK(++events==4 && header!=&payload.header && header->hwndFrom==source &&
            header->idFrom==id && wparam==id,26);
        return -78;
    }
    ExitProcess(27);
}

void start(void)
{
    static const WCHAR name[]=L"Execute.SendNotify.Receipt";
    const WNDCLASSW type={.lpfnWndProc=wndproc,.lpszClassName=name};
    CHECK(RegisterClassW(&type),1);
    target=CreateWindowExW(0,name,L"Notify target",WS_POPUP,20,20,80,44,NULL,NULL,NULL,NULL);
    source=CreateWindowExW(0,name,L"Notify source",WS_POPUP,80,20,80,44,NULL,NULL,NULL,NULL);
    CHECK(target && source && target!=source,2);
    /* The compact guest gives these ordinary top-level HWNDs ID zero.
     * Compare the actual stored value instead of fabricating a write. */
    id=(UINT)GetDlgCtrlID(source);
    CHECK(id==0 && IsWindowUnicode(source) && IsWindowUnicode(target),3);

    payload.header=(NMHDR){NULL,72,50};
    payload.cookie=initial;
    CHECK(!execute_SendNotify(NULL,source,outer,&payload.header) &&
        !execute_SendNotify(target,(HWND)(INT_PTR)-1,outer,NULL) &&
        !events && payload.header.code==50,4);
    CHECK(execute_SendNotify(target,source,outer,&payload.header)==reply &&
        events==2 && payload.cookie==after,5);
    payload.header=(NMHDR){source,wide_id,provided};
    CHECK(execute_SendNotify(target,(HWND)(INT_PTR)-1,999,&payload.header)==-77 &&
        events==3 && payload.header.code==provided && payload.header.idFrom==wide_id,6);
    CHECK(execute_SendNotify(target,source,temporary,NULL)==-78 && events==4,7);

    CHECK(DestroyWindow(target),8);
    CHECK(!execute_SendNotify(target,source,outer,&payload.header) && events==4 &&
        payload.header.code==provided && DestroyWindow(source),9);
    ExitProcess(42);
}
