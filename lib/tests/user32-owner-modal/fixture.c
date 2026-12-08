#include <windows.h>
__declspec(dllimport) BOOL WINAPI ExecuteEnterOwnerModalFixture(HWND);
__declspec(dllimport) BOOL WINAPI IsWindowInDestroy(HWND);
__declspec(dllimport) int _cputs(const char *);
#define REQUIRE(expr,failure) do { if (!(expr)) return failure; } while (0)
static const WCHAR cls[]=L"Execute modal owner diagnostic";
static HWND root,root_child,outer,outer_child,nested,unrelated;
static unsigned pointer[5],key[5],disable[5],enable[5],destroyed[16],ndestroy,bad,stage;
static unsigned who(HWND hwnd)
{
    if (hwnd==root) return 0;
    if (hwnd==outer) return 1;
    if (hwnd==nested) return 2;
    if (hwnd==root_child) return 3;
    if (hwnd==outer_child) return 4;
    return 5;
}
static LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    const unsigned id=who(hwnd);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        const HDC dc=BeginPaint(hwnd,&ps);
        if (dc) {
            const COLORREF colors[]={RGB(36,57,93),RGB(65,99,124),RGB(208,97,57),RGB(70,165,102),RGB(93,65,191),RGB(170,144,102)};
            const HBRUSH fill=CreateSolidBrush(colors[id]);
            if (fill) { FillRect(dc,&ps.rcPaint,fill); DeleteObject(fill); }
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    case WM_ENABLE:
        if (id<5) { if (wp) ++enable[id]; else ++disable[id]; }
        return 0;
    case WM_LBUTTONDOWN:
        if (id<5) ++pointer[id];
        return 0;
    case WM_KEYDOWN:
        if (id<5) ++key[id];
        return 0;
    case WM_DESTROY:
    case WM_NCDESTROY:
        if (id<5) {
            if (!IsWindow(hwnd) || !IsWindowInDestroy(hwnd) || ndestroy>=16) ++bad;
            else destroyed[ndestroy++]=2*id+(msg==WM_NCDESTROY);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static HWND popup(const WCHAR *name,HWND owner,int x,int y)
{
    return CreateWindowExW(0,cls,name,WS_POPUP,x,y,70,46,owner,NULL,NULL,NULL);
}
static HWND child(const WCHAR *name,HWND parent)
{
    return CreateWindowExW(0,cls,name,WS_CHILD|WS_VISIBLE,2,2,8,8,parent,(HMENU)321,NULL,NULL);
}
static DWORD WINAPI wrong_thread(void *argument)
{
    return !ExecuteEnterOwnerModalFixture(argument) && GetLastError()==ERROR_NOT_SUPPORTED ? 42 : 41;
}
DWORD WINAPI start(void)
{
    const WNDCLASSW wc={.lpfnWndProc=procedure,.lpszClassName=cls};
    REQUIRE(RegisterClassW(&wc),31);
    root=CreateWindowExW(0,cls,L"Owner",WS_POPUP|WS_VISIBLE,10,12,70,46,NULL,NULL,NULL,NULL);
    REQUIRE(root && GetFocus()==root && GetActiveWindow()==root,32);
    root_child=child(L"Owner focus child",root);
    REQUIRE(root_child && SetFocus(root_child)==root && GetFocus()==root_child,33);

    const HWND disabled=CreateWindowExW(0,cls,L"Originally disabled",WS_POPUP|WS_DISABLED,0,0,24,24,NULL,NULL,NULL,NULL);
    const HWND blocked=popup(L"Cannot enter",disabled,100,30);
    unrelated=CreateWindowExW(0,cls,L"Unrelated",WS_POPUP|WS_VISIBLE,280,10,32,29,NULL,NULL,NULL,NULL);
    outer=popup(L"Outer",root,99,12);
    const HWND sibling=popup(L"Sibling",root,99,75);
    REQUIRE(disabled && blocked && sibling && unrelated && outer && GetWindow(outer,GW_OWNER)==root,34);
    REQUIRE(!ExecuteEnterOwnerModalFixture(blocked) && !IsWindowEnabled(disabled) &&
            !ExecuteEnterOwnerModalFixture(unrelated) && !ExecuteEnterOwnerModalFixture((HWND)(UINT_PTR)LOWORD(outer)) &&
            GetFocus()==root_child && IsWindowEnabled(root) && !IsWindowVisible(outer),35);
    HANDLE thread=CreateThread(NULL,0,wrong_thread,outer,0,NULL);
    DWORD child_code=0;
    REQUIRE(thread && WaitForSingleObject(thread,INFINITE)==WAIT_OBJECT_0 && GetExitCodeThread(thread,&child_code) &&
            CloseHandle(thread) && child_code==42,36);
    if (!ExecuteEnterOwnerModalFixture(outer)) {
        return GetLastError()==ERROR_NOT_SUPPORTED && GetFocus()==root_child && IsWindowEnabled(root) &&
               !IsWindowVisible(outer) ? 40 : 38;
    }
    REQUIRE(!IsWindowEnabled(root) && IsWindowVisible(outer) && IsWindowEnabled(outer) && IsWindowEnabled(unrelated) &&
            GetActiveWindow()==outer && GetFocus()==outer && !ExecuteEnterOwnerModalFixture(outer) &&
            !ExecuteEnterOwnerModalFixture(sibling),41);
    outer_child=child(L"Outer focus child",outer);
    nested=popup(L"Nested",outer,188,12);
    REQUIRE(outer_child && nested && SetFocus(outer_child)==outer && GetFocus()==outer_child &&
            ExecuteEnterOwnerModalFixture(nested) && !IsWindowEnabled(root) && !IsWindowEnabled(outer) &&
            IsWindowEnabled(nested) && IsWindowEnabled(unrelated) &&
            GetActiveWindow()==nested && GetFocus()==nested,43);
    _cputs("nested-ready");

    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        DispatchMessageW(&msg);
        REQUIRE(!bad,44);
        if (msg.message!=WM_KEYDOWN || msg.wParam!='M') continue;
        if (stage==0) {
            REQUIRE(msg.hwnd==nested && pointer[2]==1 && key[2]==1 && !pointer[0] && !pointer[1] &&
                    !key[0] && !key[1] && !key[3] && !key[4] && disable[0]==1 && disable[1]==1,45);
            REQUIRE(DestroyWindow(nested) && !IsWindow(nested) && !ExecuteEnterOwnerModalFixture(nested) &&
                    GetActiveWindow()==outer && GetFocus()==outer_child &&
                    !IsWindowEnabled(root) && IsWindowEnabled(outer),46);
            ++stage;
            _cputs("outer-restored");
        } else if (stage==1) {
            REQUIRE(msg.hwnd==outer_child && key[4]==1 && enable[1]==1 &&
                    DestroyWindow(outer) && !IsWindow(outer_child) && !IsWindow(outer) &&
                    GetActiveWindow()==root && GetFocus()==root_child && IsWindowEnabled(root),47);
            ++stage;
            _cputs("owner-restored");
        } else {
            REQUIRE(msg.hwnd==root_child && key[3]==1 && enable[0]==1,48);
            outer=popup(L"Fallback",root,100,10);
            REQUIRE(outer && ExecuteEnterOwnerModalFixture(outer) && DestroyWindow(root_child) &&
                    DestroyWindow(outer) && GetFocus()==root && IsWindowEnabled(root),49);
            root_child=NULL;
            outer_child=NULL;
            outer=popup(L"Final outer",root,98,12);
            nested=popup(L"Final nested",outer,186,12);
            REQUIRE(outer && nested && ExecuteEnterOwnerModalFixture(outer) &&
                    ExecuteEnterOwnerModalFixture(nested),50);
            const unsigned before=ndestroy;
            REQUIRE(DestroyWindow(root) && !IsWindow(root) && !IsWindow(outer) && !IsWindow(nested) &&
                    !GetFocus() && !GetActiveWindow() && !bad && IsWindowEnabled(unrelated) &&
                    ndestroy==before+6,51);
            const unsigned order[]={4,5,2,3,0,1};
            for (unsigned i=0;i<6;i++) REQUIRE(destroyed[before+i]==order[i],52);
            REQUIRE(DestroyWindow(unrelated) && DestroyWindow(blocked) && DestroyWindow(disabled) && DestroyWindow(sibling),53);
            _cputs("closed-with-real-callbacks");
            return 42;
        }
    }
    return 54;
}
