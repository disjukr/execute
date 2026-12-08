#include <windows.h>
#include <stdint.h>
__declspec(dllimport) int _cputs(const char *);
__declspec(dllimport) BOOL WINAPI IsWindowInDestroy(HWND);
#define CHECK(test,code) do { if (!(test)) return code; } while (0)
#define ID_A UINT64_C(0x123456789abc0123)
#define ID_B UINT64_C(0x223456789abc0321)
static HWND root,a,b,c,hroot,hidden;
static unsigned seen_create,seen_nc,errors;
static UINT order[16],count;
static LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_NCCREATE) {
        CREATESTRUCTW *spec=(void *)l;
        if (!IsWindow(hwnd) || !spec) ++errors;
    } else if (msg==WM_CREATE) {
        CREATESTRUCTW *spec=(void *)l;
        if (spec->style&WS_CHILD) {
            if (GetParent(hwnd)!=spec->hwndParent || GetWindow(hwnd,GW_OWNER) ||
                (UINT_PTR)GetWindowLongPtrW(hwnd,GWLP_ID)!=(UINT_PTR)spec->hMenu) ++errors;
            ++seen_create;
        }
    } else if (msg==WM_DESTROY || msg==WM_NCDESTROY) {
        if (!IsWindow(hwnd) || !IsWindowInDestroy(hwnd)) ++errors;
        if (msg==WM_NCDESTROY) ++seen_nc;
        const unsigned label=hwnd==root ? 1 : hwnd==a ? 2 : hwnd==b ? 3 : hwnd==c ? 4 : hwnd==hroot ? 5 : hwnd==hidden ? 6 : 0;
        if (!label || count==16) ++errors;
        else order[count++]=label*10+(msg==WM_NCDESTROY ? 2 : 1);
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
static BOOL paint(HWND hwnd,COLORREF colour,int width,int height)
{
    PAINTSTRUCT ps;
    RECT fill={0,0,width,height};
    const HBRUSH brush=CreateSolidBrush(colour);
    HDC dc=BeginPaint(hwnd,&ps);
    return brush && dc && ps.rcPaint.right==width && ps.rcPaint.bottom==height &&
        FillRect(dc,&fill,brush) && DeleteObject(brush) && EndPaint(hwnd,&ps);
}
static const WCHAR cls[]=L"Real visible child test";
static DWORD WINAPI wrong_owner(void *raw)
{
    const HWND parent=raw;
    CHECK(parent==root && IsWindow(parent),66);
    return !CreateWindowExW(0,cls,L"Wrong owner",WS_CHILD|WS_VISIBLE,0,0,10,10,
                            parent,0,0,0) ? 42 : 67;
}
DWORD WINAPI start(void)
{
    const WNDCLASSW wc={.lpfnWndProc=procedure,.lpszClassName=cls};
    CHECK(RegisterClassW(&wc),31);
    root=CreateWindowExW(0,cls,L"Fixture parent",WS_POPUP|WS_VISIBLE,20,30,44,32,0,0,0,0);
    CHECK(root,32);
    a=CreateWindowExW(0,cls,L"Fixture child A",WS_CHILD|WS_VISIBLE,-7,3,20,16,
                     root,(HMENU)(UINT_PTR)ID_A,0,0);
    if (!a) return 40;
    b=CreateWindowExW(0,cls,L"Fixture child B",WS_CHILD|WS_VISIBLE,8,10,46,17,
                     root,(HMENU)(UINT_PTR)ID_B,0,0);
    c=CreateWindowExW(0,cls,L"Fixture grandchild C",WS_CHILD|WS_VISIBLE,2,1,9,5,
                     a,(HMENU)(UINT_PTR)11,0,0);
    hroot=CreateWindowExW(0,cls,L"Fixture hidden parent",WS_POPUP,100,100,30,20,0,0,0,0);
    hidden=CreateWindowExW(0,cls,L"Fixture hidden descendant",WS_CHILD|WS_VISIBLE,1,2,10,8,hroot,
                          (HMENU)(UINT_PTR)33,0,0);
    CHECK(b && c && hroot && hidden && seen_create==4 && !errors,41);
    HANDLE thread=CreateThread(NULL,0,wrong_owner,root,0,NULL);
    DWORD thread_code=0;
    CHECK(thread && WaitForSingleObject(thread,INFINITE)==WAIT_OBJECT_0 &&
          GetExitCodeThread(thread,&thread_code) && CloseHandle(thread) && thread_code==42 &&
          GetWindow(root,GW_CHILD)==b && !CreateWindowExW(0,cls,L"Forged parent",
              WS_CHILD|WS_VISIBLE,0,0,10,10,(HWND)(UINT_PTR)LOWORD(root),0,0,0),46);
    CHECK(IsWindowVisible(root) && IsWindowVisible(a) && IsWindowVisible(b) && IsWindowVisible(c) &&
          !IsWindowVisible(hroot) && !IsWindowVisible(hidden),43);
    CHECK(GetWindow(root,GW_CHILD)==b && GetWindow(b,GW_HWNDNEXT)==a &&
          GetWindow(a,GW_CHILD)==c && GetAncestor(c,GA_ROOT)==root &&
          GetParent(hidden)==hroot,44);
    RECT box;
    POINT origin={0,0};
    CHECK(GetWindowRect(a,&box) && box.left==13 && box.top==33 && box.right==33 && box.bottom==49 &&
          GetWindowRect(c,&box) && box.left==15 && box.top==34 && box.right==24 && box.bottom==39 &&
          GetClientRect(c,&box) && box.left==0 && box.top==0 && box.right==9 && box.bottom==5 &&
          ClientToScreen(c,&origin) && origin.x==15 && origin.y==34,45);
    CHECK(!CreateWindowExW(WS_EX_LAYOUTRTL,cls,L"Unsupported",WS_CHILD|WS_VISIBLE,0,0,10,10,root,0,0,0) &&
          GetLastError()==ERROR_NOT_SUPPORTED,47);
    CHECK(paint(root,RGB(22,24,29),44,32) && paint(a,RGB(219,44,88),20,16) &&
          paint(b,RGB(38,70,219),46,17) && paint(c,RGB(35,241,120),9,5),48);
    _cputs("clip-z-live");
    CHECK(DestroyWindow(root) && !IsWindow(root) && !IsWindow(a) && !IsWindow(b) && !IsWindow(c) &&
          DestroyWindow(hroot) && !IsWindow(hidden) && seen_nc==6 && !errors && count==12,49);
    CHECK(!CreateWindowExW(0,cls,L"Stale parent",WS_CHILD|WS_VISIBLE,
                          0,0,10,10,root,0,0,0),51);
    const unsigned expected[]={11,31,21,41,32,42,22,12,51,61,62,52};
    for (unsigned i=0;i<12;++i) CHECK(order[i]==expected[i],50);
    _cputs("all-children-closed");
    return 42;
}
