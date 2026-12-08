#include <windows.h>
#include "font.inc"
__declspec(dllimport) int _cputs(const char *);
#define TEST(expr,status) do { if (!(expr)) return status; } while (0)
static HWND root,a,b;
static UINT changes[2],updates[2],maxima[2],bad;
static LRESULT CALLBACK parent(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_COMMAND) {
        const HWND child=(HWND)l;
        int index=child==a ? 0 : child==b ? 1 : -1;
        if (index<0 || !child || GetParent(child)!=hwnd || LOWORD(w)!=(index ? 0x481 : 0x482)) ++bad;
        else switch (HIWORD(w)) {
            case EN_UPDATE: ++updates[index]; break;
            case EN_CHANGE: ++changes[index]; break;
            case EN_MAXTEXT: ++maxima[index]; break;
            case EN_SETFOCUS:
            case EN_KILLFOCUS: break;
            default: ++bad;
        }
        return 0;
    }
    if (msg==WM_PAINT) {
        PAINTSTRUCT p;
        const HDC dc=BeginPaint(hwnd,&p);
        if (dc) {
            const HBRUSH brush=CreateSolidBrush(RGB(21,28,37));
            if (brush) { FillRect(dc,&p.rcPaint,brush); DeleteObject(brush); }
            EndPaint(hwnd,&p);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
static BOOL matches(HWND hwnd,const WCHAR *text)
{
    WCHAR out[40];
    UINT n=0;
    while (text[n]) ++n;
    if (GetWindowTextLengthW(hwnd)!=n || GetWindowTextW(hwnd,out,40)!=n) return FALSE;
    for (UINT i=0;i<=n;i++) if (text[i]!=out[i]) return FALSE;
    return TRUE;
}
static BOOL assign_font(HWND hwnd,HFONT font)
{
    const WNDPROC proc=(WNDPROC)GetWindowLongPtrW(hwnd,GWLP_WNDPROC);
    if (!proc) return FALSE;
    CallWindowProcW(proc,hwnd,WM_SETFONT,(WPARAM)font,TRUE);
    return (HFONT)CallWindowProcW(proc,hwnd,WM_GETFONT,0,0)==font;
}
DWORD WINAPI start(void)
{
    const BOOL negative=GetCommandLineW()[0]==L'n';
    static const WCHAR name[]=L"Edit packet diagnostic parent";
    const WNDCLASSW wc={.lpfnWndProc=parent,.lpszClassName=name};
    TEST(RegisterClassW(&wc),31);
    root=CreateWindowExW(0,name,L"Edit packet root",WS_POPUP|WS_VISIBLE,9,12,140,65,NULL,NULL,NULL,NULL);
    a=CreateWindowExW(0,L"Edit",L"Limited Edit",WS_CHILD|WS_VISIBLE,2,4,90,26,root,(HMENU)0x482,NULL,NULL);
    b=CreateWindowExW(0,L"Edit",L"Other Edit",WS_CHILD|WS_VISIBLE,38,35,91,26,root,(HMENU)0x481,NULL,NULL);
    TEST(root && a && b && GetActiveWindow()==root && SetFocus(a)==root && GetFocus()==a,32);

    DWORD faces=0;
    const HANDLE resource=AddFontMemResourceEx((void *)font_bytes,sizeof(font_bytes),NULL,&faces);
    const LOGFONTW face={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    const HFONT font=CreateFontIndirectW(&face);
    TEST(resource && faces==1 && font && assign_font(a,font) && assign_font(b,font),33);
    TEST(SendMessageW(a,EM_GETLIMITTEXT,0,0)==30000 && SendMessageW(b,EM_GETLIMITTEXT,0,0)==30000,34);
    SetLastError(9876);
    TEST(!SendMessageW(a,EM_LIMITTEXT,4,0) && GetLastError()==9876 &&
         SendMessageW(a,EM_GETLIMITTEXT,0,0)==4 && SendMessageW(b,EM_GETLIMITTEXT,0,0)==30000,35);
    TEST(!SendMessageW(a,EM_LIMITTEXT,8,1) && GetLastError()==ERROR_NOT_SUPPORTED &&
         SendMessageW(a,EM_GETLIMITTEXT,0,0)==4,36);
    TEST(!SendMessageW(root,EM_LIMITTEXT,4,0) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE,37);
    TEST(SetWindowTextW(a,L"ABABAB") && matches(a,L"ABABAB") && !maxima[0] &&
         SetWindowTextW(a,L"") && SetWindowTextW(b,L"") && updates[0]==2 && changes[0]==2,38);
    MSG fake={.hwnd=a,.message=WM_KEYDOWN,.wParam=VK_PACKET,.lParam=MAKELONG(1,L'A')};
    TEST(!TranslateMessage(&fake) && !bad && !maxima[0],39);
    _cputs("limit-ready");
    UINT typed=0, char_attempts=0, stale=0, bmp_count=0, rejected_raw=0;
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_PACKET) {
            TEST(!negative && GetFocus()==msg.hwnd,50);
            if (HIWORD(msg.lParam)==L'C' && msg.hwnd==b) {
                TEST(SetFocus(a)==b && !TranslateMessage(&msg) &&
                     SetFocus(b)==a && !TranslateMessage(&msg),51);
                ++stale;
                _cputs("focus-revoked-packet");
            } else {
                MSG wrong=msg;
                wrong.hwnd=msg.hwnd==a ? b : a;
                TEST(!TranslateMessage(&wrong) && TranslateMessage(&msg) && !TranslateMessage(&msg),52);
                ++typed;
            }
        } else if (msg.message==WM_KEYDOWN && msg.wParam=='X') {
            ++rejected_raw;
            TEST(!TranslateMessage(&msg),53);
        }
        DispatchMessageW(&msg);
        TEST(!bad,54);
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(char_attempts>=5 ? b : a);
        if (msg.message==WM_CHAR && msg.hwnd==a) {
            ++char_attempts;
            if (char_attempts==4) {
                TEST(matches(a,L"ABAB") && updates[0]==6 && changes[0]==6 && maxima[0]==0,55);
                _cputs("four-typed");
            } else if (char_attempts==5) {
                TEST(matches(a,L"ABAB") && updates[0]==6 && changes[0]==6 && maxima[0]==1 &&
                     GetActiveWindow()==root && GetFocus()==a && matches(b,L""),56);
                _cputs("limit-rejected-fifth");
            } else if (char_attempts==6) {
                TEST(matches(a,L"ABAB") && updates[0]==8 && changes[0]==8 && maxima[0]==1 &&
                     GetActiveWindow()==root && SetFocus(b)==a && GetFocus()==b,62);
                _cputs("caret-edit-restored");
            }
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_BACK && msg.hwnd==a &&
                   char_attempts==5) {
            /* Physical Left then Backspace deletes the earlier A only if
             * rejection left the caret exactly where it was: after ABAB. */
            TEST(matches(a,L"ABB") && updates[0]==7 && changes[0]==7 && maxima[0]==1 &&
                 GetFocus()==a,63);
            _cputs("caret-retained-after-limit");
        } else if (msg.message==WM_CHAR && msg.hwnd==b) {
            TEST(msg.wParam==0xd55c && matches(b,L"한") && updates[1]==2 && changes[1]==2 && !maxima[1],57);
            ++bmp_count;
            _cputs("other-edit-received-bmp");
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN) {
            if (negative) {
                TEST(!typed && !char_attempts && !bmp_count && !maxima[0] &&
                     matches(a,L"") && matches(b,L"") && updates[0]==2 && changes[0]==2,58);
            } else {
                TEST(typed==7 && char_attempts==6 && stale==1 && bmp_count==1 && rejected_raw>=1 &&
                     matches(a,L"ABAB") && matches(b,L"한") && maxima[0]==1 &&
                     updates[0]==8 && changes[0]==8 && !maxima[1] && GetActiveWindow()==root,59);
            }
            TEST(DestroyWindow(root) && !IsWindow(a) && !IsWindow(b) &&
                 DeleteObject(font) && RemoveFontMemResourceEx(resource),60);
            _cputs(negative ? "untrusted-provider-had-no-packet" : "verified-edit-limit");
            return negative ? 40 : 42;
        }
    }
    return 61;
}
