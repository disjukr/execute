#include <windows.h>
#include "font.inc"
__declspec(dllimport) int _cputs(const char *);
#define REQUIRE(expr,failure) do { if (!(expr)) return failure; } while (0)
static HWND root,a,b;
static unsigned entered[2],lost[2],updates[2],changes[2],bad_events;
static BOOL retire_during_update;
static BOOL eq(LPCWSTR one,LPCWSTR two)
{
    while (*one && *one==*two) one++,two++;
    return *one==*two;
}
static BOOL has_text(HWND hwnd,LPCWSTR expected)
{
    WCHAR result[12];
    UINT n=0;
    while (expected[n]) ++n;
    return GetWindowTextLengthW(hwnd)==n && GetWindowTextW(hwnd,result,12)==n && eq(result,expected);
}
static LRESULT CALLBACK parent_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_COMMAND) {
        const HWND child=(HWND)l;
        int i=child==a ? 0 : child==b ? 1 : -1;
        if (i<0 || !child || GetParent(child)!=hwnd || LOWORD(w)!=(i==0 ? 123 : 456)) ++bad_events;
        else switch (HIWORD(w)) {
        case EN_UPDATE:
            ++updates[i];
            if (retire_during_update && i==1 && !DestroyWindow(b)) ++bad_events;
            break;
        case EN_CHANGE: ++changes[i]; break;
        case EN_SETFOCUS: ++entered[i]; break;
        case EN_KILLFOCUS: ++lost[i]; break;
        default: ++bad_events;
        }
        return 0;
    }
    if (msg==WM_PAINT) {
        PAINTSTRUCT ps;
        const HDC dc=BeginPaint(hwnd,&ps);
        if (dc) {
            const HBRUSH fill=CreateSolidBrush(RGB(22,24,29));
            if (fill) { FillRect(dc,&ps.rcPaint,fill); DeleteObject(fill); }
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
static DWORD WINAPI other_thread(void *unused)
{
    WCHAR text[]={0x2266,0x2266};
    if (SetWindowTextW(a,L"X") || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED) return 41;
    if (GetWindowTextW(a,text,2) || text[0] || text[1]!=0x2266) return 41;
    return 42;
}
static BOOL select_font(HWND hwnd,HFONT font)
{
    const WNDPROC proc=(WNDPROC)GetWindowLongPtrW(hwnd,GWLP_WNDPROC);
    if (!proc) return FALSE;
    /* The scoped compact DLL does not export generic SendMessageW. Invoke
     * the real same-thread proc through the ordinary subclass API here. */
    CallWindowProcW(proc,hwnd,WM_SETFONT,(WPARAM)font,TRUE);
    return (HFONT)CallWindowProcW(proc,hwnd,WM_GETFONT,0,0)==font;
}
DWORD WINAPI start(void)
{
    static const WCHAR cls[]=L"Execute Edit diagnostic parent";
    const WNDCLASSW wc={.lpfnWndProc=parent_proc,.lpszClassName=cls};
    REQUIRE(RegisterClassW(&wc),31);
    root=CreateWindowExW(0,cls,L"Edit parent",WS_POPUP|WS_VISIBLE,10,10,126,67,NULL,NULL,NULL,NULL);
    REQUIRE(root,32);
    a=CreateWindowExW(0,L"eDiT",L"Edit A",WS_CHILD|WS_VISIBLE,3,4,64,26,root,(HMENU)123,NULL,NULL);
    if (!a) return 40;
    b=CreateWindowExW(0,L"Edit",L"Edit B",WS_CHILD|WS_VISIBLE,53,34,68,26,root,(HMENU)456,NULL,NULL);
    REQUIRE(b && b!=a && GetParent(a)==root && GetParent(b)==root && IsWindowUnicode(a) && IsWindowUnicode(b),33);
    const BOOL active=GetActiveWindow()==root && GetFocus()==root;
    WCHAR name[12];
    REQUIRE(active && GetClassNameW(a,name,12)==4 && eq(name,L"Edit") &&
            has_text(a,L"Edit A") && has_text(b,L"Edit B"),34);
    REQUIRE(!CreateWindowExW(WS_EX_LAYOUTRTL,L"Edit",NULL,WS_CHILD|WS_VISIBLE,0,0,8,8,root,NULL,NULL,NULL) &&
            GetLastError()==ERROR_NOT_SUPPORTED &&
            !CreateWindowExW(0,L"Edit",NULL,WS_CHILD|WS_VISIBLE|ES_MULTILINE,0,0,8,8,root,NULL,NULL,NULL),
            35);
    REQUIRE(SetWindowTextW(a,L"A\uAC00") && has_text(a,L"A\uAC00") && has_text(b,L"Edit B"),36);
    WCHAR short_text[]={0x7766,0x7766,0x7766};
    REQUIRE(GetWindowTextW(a,short_text,2)==1 && short_text[0]==L'A' && short_text[1]==0 &&
            short_text[2]==0x7766 && !SetWindowTextW(a,L"A\rB") && has_text(a,L"A\uAC00"),37);
    const HANDLE other=CreateThread(NULL,0,other_thread,NULL,0,NULL);
    DWORD other_result=0;
    REQUIRE(other && WaitForSingleObject(other,INFINITE)==WAIT_OBJECT_0 && GetExitCodeThread(other,&other_result) &&
            CloseHandle(other) && other_result==42 && has_text(a,L"A\uAC00"),38);
    DWORD faces=0;
    const HANDLE font_resource=AddFontMemResourceEx((void *)font_bytes,sizeof(font_bytes),NULL,&faces);
    const LOGFONTW logfont={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    const HFONT font=CreateFontIndirectW(&logfont);
    REQUIRE(font_resource && faces==1 && font && select_font(a,font) && select_font(b,font),39);
    const HBRUSH not_a_font=CreateSolidBrush(RGB(12,34,56));
    const WNDPROC edit=(WNDPROC)GetWindowLongPtrW(a,GWLP_WNDPROC);
    REQUIRE(edit && not_a_font,51);
    CallWindowProcW(edit,a,WM_SETFONT,(WPARAM)not_a_font,TRUE);
    REQUIRE((HFONT)CallWindowProcW(edit,a,WM_GETFONT,0,0)==font && DeleteObject(not_a_font),51);
    REQUIRE(SetWindowTextW(a,L"AB") && SetWindowTextW(b,L"BA") && updates[0]==2 && changes[0]==2 &&
            updates[1]==1 && changes[1]==1 && !bad_events &&
            SetFocus(a)==root && GetFocus()==a && GetActiveWindow()==root && entered[0]==1,43);
    _cputs("editing-a");
    MSG msg;
    unsigned stage=0;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        DispatchMessageW(&msg);
        REQUIRE(!bad_events,44);
        /* Host surface opening can send its ordinary top-level activation
         * after guest creation. Reassert existing desired guest focus only
         * when that real notification reaches the top-level WndProc. */
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(stage ? b : a);
        if (!stage && msg.hwnd==a && msg.message==WM_KEYDOWN && msg.wParam==VK_BACK) {
            REQUIRE(GetFocus()==a && GetActiveWindow()==root && has_text(a,L"A") && has_text(b,L"BA") &&
                    updates[0]==3 && changes[0]==3 && SetFocus(b)==a && GetFocus()==b &&
                    GetActiveWindow()==root && lost[0]>=1 && entered[1]==1,45);
            stage=1;
            _cputs("editing-b");
        } else if (stage==1 && msg.hwnd==b && msg.message==WM_KEYDOWN && msg.wParam==VK_BACK) {
            REQUIRE(GetFocus()==b && GetActiveWindow()==root && has_text(a,L"A") && has_text(b,L"B") &&
                    updates[1]==2 && changes[1]==2,46);
            stage=2;
            _cputs("edited-b");
        } else if (stage==2 && msg.hwnd==b && msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN) {
            retire_during_update=TRUE;
            REQUIRE(SetWindowTextW(b,L"AA") && !IsWindow(b) && !SetWindowTextW(b,L"B") &&
                    updates[1]==3 && changes[1]==2 && !bad_events && has_text(a,L"A"),47);
            REQUIRE(DestroyWindow(root) && !IsWindow(a) && !IsWindow(root) && !SetWindowTextW(a,L"B"),48);
            REQUIRE(DeleteObject(font) && RemoveFontMemResourceEx(font_resource),49);
            _cputs("all-closed");
            return 42;
        }
    }
    return 50;
}
