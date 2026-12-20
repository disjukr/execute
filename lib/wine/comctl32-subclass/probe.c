#include <windows.h>
#include <commctrl.h>
#include <stdint.h>
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

static const WCHAR type[]=L"Owned COMCTL Subclass Probe";
static const WCHAR marker[]=L"ExecutePrivateCOMCTL.Subclass";
static unsigned count,events[64],destroyed;
static const DWORD_PTR a_ref=(DWORD_PTR)UINT64_C(0xf0b1c2d3e4f56789);
static const DWORD_PTR b_ref=(DWORD_PTR)UINT64_C(0x9f8e7d6c5b4a3210);
enum { OUTER=WM_APP+1, INNER, SECOND, STOP };
static void record(unsigned event)
{
    CHECK(count<sizeof(events)/sizeof(*events),90);
    events[count++]=event;
}
static LRESULT dispatch_test(HWND win,UINT message)
{
    const MSG transfer={.hwnd=win,.message=message,.wParam=0x5678,.lParam=0x1234};
    return DispatchMessageW(&transfer);
}
static LRESULT CALLBACK base(HWND win,UINT message,WPARAM w,LPARAM l)
{
    if (message>=OUTER && message<=STOP) {
        CHECK(w==0x5678 && l==0x1234,91);
        record(300+message-OUTER);
        return message==OUTER?11:7;
    }
    if (message==WM_NCDESTROY) {
        ++destroyed;
        record(399);
    }
    return DefWindowProcW(win,message,w,l);
}
static LRESULT CALLBACK first(HWND win,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR ref)
{
    CHECK((id==10 && ref==a_ref) || (id==11 && ref==b_ref),92);
    if (message>=OUTER && message<=STOP) record((id==10?100:110)+message-OUTER);
    return DefSubclassProc(win,message,w,l)+20;
}
static LRESULT CALLBACK second(HWND win,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR ref)
{
    CHECK(id==20 && ref==b_ref,93);
    if (message>=OUTER && message<=STOP) record(200+message-OUTER);
    if (message==OUTER) {
        CHECK(dispatch_test(win,INNER)==67,94);
        CHECK(RemoveWindowSubclass(win,first,10) && !RemoveWindowSubclass(win,first,10),95);
    }
    if (message==STOP) CHECK(RemoveWindowSubclass(win,second,20),96);
    if (message==WM_NCDESTROY) {
        CHECK(!SetWindowSubclass(win,first,10,a_ref),97);
        record(299);
    }
    return DefSubclassProc(win,message,w,l)+40;
}
static LRESULT CALLBACK foreign_proc(HWND win,UINT message,WPARAM w,LPARAM l)
{
    if (message==SECOND) return 12345;
    return base(win,message,w,l);
}
static DWORD WINAPI sibling(void *value)
{
    HWND window=value;
    DWORD pid=0;
    CHECK(GetWindowThreadProcessId(window,&pid)!=GetCurrentThreadId() &&
          pid==GetCurrentProcessId(),98);
    return !SetWindowSubclass(window,first,10,9) &&
           !RemoveWindowSubclass(window,second,20) &&
           !DefSubclassProc(window,OUTER,0,0) ? 42 : 99;
}

void start(void)
{
    const WNDCLASSW klass={.lpfnWndProc=base,.lpszClassName=type};
    CHECK(RegisterClassW(&klass),1);
    HWND a=CreateWindowExW(0,type,L"Subclass A",WS_POPUP|WS_VISIBLE,10,20,66,48,NULL,NULL,NULL,NULL);
    HWND b=CreateWindowExW(0,type,L"Subclass B",WS_POPUP|WS_VISIBLE,89,36,66,48,NULL,NULL,NULL,NULL);
    CHECK(a && b && a!=b && IsWindowUnicode(a) && IsWindowUnicode(b),2);
    DWORD pid=0;
    CHECK(GetWindowThreadProcessId(a,&pid)==GetCurrentThreadId(),31);
    CHECK(pid==GetCurrentProcessId(),32);
    CHECK((WNDPROC)GetWindowLongPtrW(a,GWLP_WNDPROC)==base,33);
    CHECK(!SetWindowSubclass(NULL,first,10,a_ref) && !SetWindowSubclass(a,NULL,10,a_ref) &&
          !RemoveWindowSubclass(b,first,10) && !DefSubclassProc(b,OUTER,0,0),4);
    CHECK(SetPropW(b,marker,(HANDLE)(UINT_PTR)0x4321) && !SetWindowSubclass(b,first,10,a_ref) &&
          RemovePropW(b,marker)==(HANDLE)(UINT_PTR)0x4321,5);
    CHECK(SetWindowSubclass(a,first,10,1) && SetWindowSubclass(a,second,20,b_ref) &&
          SetWindowSubclass(a,first,10,a_ref) && !RemoveWindowSubclass(a,first,11),6);
    DWORD_PTR data=0;
    CHECK(GetWindowSubclass(a,first,10,&data) && data==a_ref &&
          GetWindowSubclass(a,second,20,NULL) && !GetWindowSubclass(a,second,10,&data) && !data,26);

    HANDLE peer=CreateThread(NULL,0,sibling,a,0,NULL);
    DWORD exit=0;
    CHECK(peer && WaitForSingleObject(peer,10000)==WAIT_OBJECT_0 &&
          GetExitCodeThread(peer,&exit) && exit==42 && CloseHandle(peer),7);

    CHECK(dispatch_test(a,OUTER)==51 && count==5,8);
    CHECK(events[0]==200 && events[1]==201 && events[2]==101 && events[3]==301 && events[4]==300,9);
    CHECK((WNDPROC)GetWindowLongPtrW(a,GWLP_WNDPROC)!=base &&
          (WNDPROC)GetWindowLongPtrW(b,GWLP_WNDPROC)==base && dispatch_test(b,SECOND)==7 &&
          events[5]==302 && count==6,10);
    CHECK(dispatch_test(a,STOP)==47 && count==8 && events[6]==203 && events[7]==303 &&
          !GetPropW(a,marker) && (WNDPROC)GetWindowLongPtrW(a,GWLP_WNDPROC)==base,11);
    CHECK(!RemoveWindowSubclass(a,second,20) && dispatch_test(a,SECOND)==7 && events[8]==302,12);

    CHECK(SetWindowSubclass(b,second,20,b_ref) &&
          (WNDPROC)SetWindowLongPtrW(b,GWLP_WNDPROC,(LONG_PTR)foreign_proc)!=NULL &&
          RemoveWindowSubclass(b,second,20) &&
          (WNDPROC)GetWindowLongPtrW(b,GWLP_WNDPROC)==foreign_proc && !GetPropW(b,marker) &&
          dispatch_test(b,SECOND)==12345,13);

    CHECK(SetWindowSubclass(a,second,20,b_ref),14);
    const unsigned before=count;
    CHECK(DestroyWindow(a) && destroyed==1 && count==before+2 &&
          events[before]==299 && events[before+1]==399 &&
          !SetWindowSubclass(a,second,20,b_ref) && !RemoveWindowSubclass(a,second,20),15);
    HWND c=CreateWindowExW(0,type,L"Subclass C",WS_POPUP,115,84,44,38,NULL,NULL,NULL,NULL);
    CHECK(c && (WNDPROC)GetWindowLongPtrW(c,GWLP_WNDPROC)==base && !GetPropW(c,marker),16);
    const unsigned aliases=count;
    CHECK(SetWindowSubclass(c,first,10,a_ref) && SetWindowSubclass(c,first,11,b_ref) &&
          dispatch_test(c,SECOND)==47 && count==aliases+3 &&
          events[aliases]==112 && events[aliases+1]==102 && events[aliases+2]==302,17);
    CHECK(RemoveWindowSubclass(c,first,10) && !RemoveWindowSubclass(c,first,10) &&
          dispatch_test(c,SECOND)==27 && events[aliases+3]==112 && events[aliases+4]==302 &&
          RemoveWindowSubclass(c,first,11) && !GetPropW(c,marker) &&
          (WNDPROC)GetWindowLongPtrW(c,GWLP_WNDPROC)==base,18);
    CHECK(DestroyWindow(c) && DestroyWindow(b) && destroyed==3,19);
    ExitProcess(42);
}
