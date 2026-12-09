#include <windows.h>
#include <limits.h>
#include <stdint.h>
#include "../../process/process-services.h"
#include "font.inc"
__declspec(dllimport) int _cputs(const char *);
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#define TEST(expr,status) do { if (!(expr)) return status; } while (0)
static HWND root,edit;
static unsigned updates,changes,maxima,bad;

static BOOL text_is(LPCWSTR expected)
{
    WCHAR out[15];
    UINT n=0;
    while (expected[n]) n++;
    if (GetWindowTextLengthW(edit)!=n || GetWindowTextW(edit,out,15)!=n) return FALSE;
    for (UINT i=0;i<=n;i++) if (expected[i]!=out[i]) return FALSE;
    return TRUE;
}

static BOOL modified(void)
{
    return SendMessageW(edit,EM_GETMODIFY,0,0)!=0;
}

#ifdef EXECUTE_EDIT_CLOSE_TEST
static const WCHAR clean_text[]=L"A\r\nB", dirty_text[]=L"BA\r\nB";
enum close_state { CLEAN, WAITING_FOR_EDIT, DIRTY, CANCELLED, DISCARD, CLOSING };
static enum close_state close_state;
static unsigned close_requests,destroyed;

static LRESULT request_close(HWND hwnd)
{
    close_requests++;
    const BOOL dirty=modified();
    if (!IsWindow(edit) || GetParent(edit)!=hwnd || bad || maxima ||
        changes!=updates || dirty!=(close_state!=CLEAN) ||
        !text_is(dirty ? dirty_text : clean_text)) {
        PostQuitMessage(119);
        return 0;
    }
    if (dirty && close_state!=DISCARD) {
        if (close_state!=DIRTY || close_requests!=1) {
            PostQuitMessage(120);
            return 0;
        }
        /* Authored application's policy: default to cancelling dirty close.
         * No modal dialog or save operation is involved in this test. */
        close_state=CANCELLED;
        _cputs("dirty-close-cancelled");
        return 0;
    }
    if (close_requests!=(dirty ? 2 : 1) || changes!=(dirty ? 1 : 0)) {
        PostQuitMessage(121);
        return 0;
    }
    _cputs(dirty ? "dirty-close-discarded" : "clean-close-accepted");
    close_state=CLOSING;
    if (!DestroyWindow(hwnd)) PostQuitMessage(122);
    return 0;
}
#endif

static LRESULT CALLBACK parent(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
#ifdef EXECUTE_EDIT_CLOSE_TEST
    if (msg==WM_CLOSE && hwnd==root) return request_close(hwnd);
    if (msg==WM_DESTROY && hwnd==root) {
        if (++destroyed!=1 || close_state!=CLOSING) PostQuitMessage(123);
        else {
            _cputs("parent-destroyed");
            PostQuitMessage(42);
        }
        return 0;
    }
#endif
    if (msg==WM_COMMAND) {
        if ((HWND)l!=edit || LOWORD(w)!=0x489 || GetParent(edit)!=hwnd) ++bad;
        else switch (HIWORD(w)) {
        case EN_UPDATE: ++updates; if (!modified()) ++bad; break;
        case EN_CHANGE: ++changes; if (!modified()) ++bad; break;
        case EN_MAXTEXT: ++maxima; if (modified()) ++bad; break;
        case EN_SETFOCUS:
        case EN_KILLFOCUS: break;
        default: ++bad;
        }
        return 0;
    }
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        const HDC dc=BeginPaint(hwnd,&paint);
        if (dc) EndPaint(hwnd,&paint);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

/* Match Wine's actual rendered x, recalculated after short-line clamping.
 * Direct movement over proportional glyphs can choose a different UTF-16
 * column. Prove the resulting caret by typing through a real key packet. */
static DWORD navigate(BOOL expect_old,HFONT font,HANDLE resource)
{
    const WCHAR original[]=L"ABAB\r\ni\r\niABA";
    const WCHAR unequal[]=L"ABAB\r\niABA";
    LPCWSTR current=original;
    TEST(SetWindowTextW(edit,original) && text_is(original) && !modified() &&
         !changes && !updates && !bad && SetFocus(edit)==root,93);
    _cputs("nav-down-ready");
    UINT stage=0,vertical=0;
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_PACKET)
            TEST(msg.hwnd==edit && TranslateMessage(&msg),94);
        DispatchMessageW(&msg);
        TEST(!bad,95);
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(edit);
        if (msg.hwnd!=edit) continue;
        if (msg.message==WM_KEYDOWN &&
            (msg.wParam==VK_UP || msg.wParam==VK_DOWN || msg.wParam==VK_LEFT ||
             msg.wParam==VK_RIGHT || msg.wParam==VK_HOME || msg.wParam==VK_END)) {
            TEST(text_is(current) && !modified() && changes==stage && updates==stage && !maxima,96);
            if (msg.wParam==VK_UP || msg.wParam==VK_DOWN) vertical++;
        } else if (msg.message==WM_CHAR) {
            TEST(msg.wParam==(stage==2 ? 0xd55c : L'B') && modified() &&
                 changes==stage+1 && updates==stage+1 && !maxima,97);
            if (expect_old) {
                TEST(!stage && vertical==2 && text_is(L"ABBAB\r\ni\r\niABA") &&
                     DestroyWindow(root) && !IsWindow(edit) && DeleteObject(font) &&
                     RemoveFontMemResourceEx(resource),98);
                _cputs("old-arrows-kept-first-line");
                return 43;
            }
            if (stage==0) {
                TEST(vertical==2 && text_is(L"ABAB\r\ni\r\niBABA"),99);
                TEST(SetWindowTextW(edit,original) && !modified() && changes==1 && updates==1,100);
                stage++;
                vertical=0;
                _cputs("nav-up-ready");
            } else if (stage==1) {
                TEST(vertical==4 && text_is(L"BABAB\r\ni\r\niABA"),101);
                current=unequal;
                TEST(SetWindowTextW(edit,current) && !modified() && changes==2 && updates==2,103);
                stage++;
                vertical=0;
                _cputs("nav-proportional-ready");
            } else {
                TEST(vertical==1 && text_is(L"ABAB\r\niAB한A") &&
                     DestroyWindow(root) && !IsWindow(edit) && DeleteObject(font) &&
                     RemoveFontMemResourceEx(resource),104);
                _cputs("nav-complete");
                return 42;
            }
        }
    }
    return 102;
}

static LRESULT line_index(INT line)
{
    return SendMessageW(edit,EM_LINEINDEX,(WPARAM)(INT_PTR)line,0);
}

static LRESULT line_count(void)
{
    return SendMessageW(edit,EM_GETLINECOUNT,0,0);
}

static DWORD query_lines(BOOL expect_old,HFONT font,HANDLE resource)
{
    const WCHAR full[]=L"A\U0001f600B\r\nB\r\n";
    const WCHAR shortened[]=L"A\U0001f600B\r\nB";
    TEST(SetWindowTextW(edit,L""),105);
    SetLastError(9876);
    const LRESULT empty=line_count();
    if (expect_old) {
        TEST(!empty && GetLastError()==ERROR_NOT_SUPPORTED &&
             DestroyWindow(root) && !IsWindow(edit) && DeleteObject(font) &&
             RemoveFontMemResourceEx(resource),106);
        _cputs("old-lines-unsupported");
        return 44;
    }
    TEST(empty==1 && GetLastError()==9876 && line_index(0)==0 &&
         line_index(1)==-1 && line_index(-1)==0 && GetLastError()==9876,107);
    TEST(SetWindowTextW(edit,L"X\r\nY") && line_count()==2 && line_index(0)==0 &&
         line_index(1)==3 && line_index(2)==-1 && line_index(-1)==0,108);
    TEST(SetWindowTextW(edit,full) && line_count()==3 && line_index(0)==0 &&
         line_index(1)==6 && line_index(2)==9 && line_index(3)==-1 &&
         line_index(INT_MAX)==-1 && line_index(-1)==0 && text_is(full),109);

    const HWND single=CreateWindowExW(0,L"Edit",L"Single control",WS_CHILD,0,0,8,8,
                                    root,(HMENU)0x490,NULL,NULL);
    TEST(single && !SendMessageW(single,EM_GETLINECOUNT,0,0) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !SendMessageW(single,EM_LINEINDEX,0,0) && GetLastError()==ERROR_NOT_SUPPORTED &&
         DestroyWindow(single),110);
    TEST(!SendMessageW(edit,EM_GETLINECOUNT,1,0) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !SendMessageW(edit,EM_GETLINECOUNT,0,1) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !SendMessageW(edit,EM_LINEINDEX,0,1) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !line_index(-2) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !SendMessageW(edit,EM_LINEINDEX,(WPARAM)0x100000000ull,0) && GetLastError()==ERROR_NOT_SUPPORTED &&
         !SendMessageW(root,EM_LINEINDEX,0,0) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE,111);
    TEST(!modified() && !updates && !changes && !bad &&
         SetFocus(edit)==root && GetFocus()==edit,112);
    _cputs("line-layout-ready");
    UINT stage=0;
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        DispatchMessageW(&msg);
        TEST(!bad,113);
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(edit);
        if (msg.hwnd!=edit || msg.message!=WM_KEYDOWN) continue;
        if (msg.wParam==VK_END) {
            TEST(line_count()==3 && line_index(-1)==(stage ? 6 : 0) &&
                 !modified() && !updates && !changes && text_is(full),114);
        } else if (msg.wParam==VK_RIGHT) {
            const LRESULT expected=stage==0 ? 6 : 9;
            SetLastError(9876);
            TEST(stage<2 && line_index(-1)==expected &&
                 SendMessageW(edit,EM_LINEINDEX,UINT32_MAX,0)==expected &&
                 line_count()==3 && GetLastError()==9876 &&
                 !modified() && !updates && !changes && text_is(full),115);
            stage++;
            _cputs(stage==1 ? "caret-second-line" : "caret-trailing-line");
        } else if (msg.wParam==VK_BACK) {
            TEST(stage==2 && line_count()==2 && line_index(-1)==6 && line_index(2)==-1 &&
                 modified() && updates==1 && changes==1 && text_is(shortened),116);
            TEST(DestroyWindow(root) && !IsWindow(edit) && DeleteObject(font) &&
                 RemoveFontMemResourceEx(resource),117);
            _cputs("line-queries-complete");
            return 42;
        }
    }
    return 118;
}

#ifdef EXECUTE_EDIT_CLOSE_TEST
static DWORD check_close(BOOL dirty_scene,HFONT font,HANDLE resource)
{
#ifdef EXECUTE_EDIT_CAPTION_CLOSE_TEST
    RECT client, box;
    POINT origin={0,0};
    TEST(IsWindowUnicode(edit) && GetClientRect(root,&client) && !client.left && !client.top &&
         client.right==160 && client.bottom==66 &&
         ClientToScreen(root,&origin) && origin.x==9 && origin.y==46 &&
         GetWindowRect(root,&box) && box.left==9 && box.top==12 &&
         box.right==169 && box.bottom==112,132);
    origin=(POINT){0,0};
    TEST(GetClientRect(edit,&client) && !client.left && !client.top &&
         client.right==156 && client.bottom==82 &&
         ClientToScreen(edit,&origin) && origin.x==15 && origin.y==39 &&
         GetWindowRect(edit,&box) && box.left==15 && box.top==39 &&
         box.right==171 && box.bottom==121,133);
#endif
    close_state=dirty_scene ? WAITING_FOR_EDIT : CLEAN;
    TEST(SetWindowTextW(edit,clean_text) && text_is(clean_text) && !modified() &&
         !changes && !updates && !bad && SetFocus(edit)==root && GetFocus()==edit,124);
    _cputs(dirty_scene ? "awaiting-dirty-input" : "clean-close-ready");
    INT got;
    MSG msg;
    while ((got=GetMessageW(&msg,NULL,0,0))>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_PACKET)
            TEST(msg.hwnd==edit && TranslateMessage(&msg),125);
        DispatchMessageW(&msg);
        TEST(!bad,126);
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(edit);
        if (msg.hwnd!=edit) continue;
        if (msg.message==WM_CHAR) {
            TEST(close_state==WAITING_FOR_EDIT && msg.wParam==L'B' &&
                 text_is(dirty_text) && modified() && changes==1 && updates==1,127);
            close_state=DIRTY;
            _cputs("dirty-close-ready");
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_F4) {
#ifdef EXECUTE_EDIT_CAPTION_CLOSE_TEST
            /* This variant must close through the real browser caption. */
            return 134;
#else
            /* The scoped Edit parent cannot have window decorations. Bind
             * the fixture's close command to the existing same-thread
             * server operation instead of pretending it has a caption. */
            TEST((close_state==CLEAN || close_state==DIRTY || close_state==DISCARD) &&
                 GuiRequest(root,GUI_CLOSE,0,NULL),131);
            _cputs("close-request-queued");
#endif
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_F2) {
            TEST(close_state==CANCELLED && close_requests==1 && !destroyed &&
                 IsWindow(root) && IsWindow(edit) && GetParent(edit)==root &&
                 text_is(dirty_text) && modified() && changes==1 && updates==1,128);
            /* Explicit trusted choice for the next real WM_CLOSE. */
            close_state=DISCARD;
            _cputs("dirty-discard-selected");
        }
    }
    if (got<0) return 129;
    if (msg.wParam!=42) return (DWORD)msg.wParam;
    TEST(close_state==CLOSING && destroyed==1 && close_requests==(dirty_scene ? 2 : 1) &&
         !IsWindow(root) && !IsWindow(edit) && DeleteObject(font) &&
         RemoveFontMemResourceEx(resource),130);
    _cputs("guest-loop-quit");
    return 42;
}
#endif

DWORD WINAPI start(void)
{
    static const WCHAR root_name[]=L"Execute multiline Edit test";
    static const WCHAR unrelated_name[]=L"Execute unrelated control";
    const WCHAR mode=GetCommandLineW()[0];
    const WNDCLASSW root_wc={.lpfnWndProc=parent,.lpszClassName=root_name};
    const WNDCLASSW unrelated_wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=unrelated_name};
    TEST(RegisterClassW(&root_wc),71);
    const ATOM unrelated=RegisterClassW(&unrelated_wc);
    TEST(unrelated,72);
    DWORD root_style=WS_POPUP|WS_VISIBLE;
    int edit_y=5,edit_width=120,edit_height=72;
#ifdef EXECUTE_EDIT_CAPTION_CLOSE_TEST
    root_style|=WS_CAPTION|WS_SYSMENU;
    edit_y=-7;
    edit_width=156;
    edit_height=82;
#endif
    root=CreateWindowExW(0,root_name,L"Multiline test",root_style,9,12,160,100,NULL,NULL,NULL,NULL);
    TEST(root,73);
    edit=CreateWindowExW(0,L"Edit",L"Multiline Edit",WS_CHILD|WS_VISIBLE|ES_MULTILINE,
                         6,edit_y,edit_width,edit_height,root,(HMENU)0x489,NULL,NULL);
    const BOOL navigating=mode==L'v' || mode==L'b';
    const BOOL querying=mode==L'q' || mode==L'z';
    const BOOL closing=mode==L'c' || mode==L'd';
#ifdef EXECUTE_EDIT_CAPTION_CLOSE_TEST
    if (mode==L'r') {
        TEST(!edit && GetLastError()==ERROR_INVALID_PARAMETER,135);
        const HWND rejected=root;
        root=NULL;
        TEST(DestroyWindow(rejected),135);
        _cputs("decorated-edit-parent-rejected");
        return 40;
    }
#endif
    if (mode!=L'p' && !navigating && !querying && !closing) {
        const DWORD expected=mode==L'o' ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER;
        TEST(!edit && GetLastError()==expected && DestroyWindow(root),74);
        _cputs("multiline-style-rejected");
        return 40;
    }
    TEST(edit && GetParent(edit)==root &&
         GetWindowLongPtrW(edit,GWL_STYLE)==(WS_CHILD|WS_VISIBLE|ES_MULTILINE),75);
    /* Send an exact existing child-create request directly to the broker:
       same parent and otherwise allowed multiline style, wrong registered atom. */
    const struct {
        UINT_PTR title,cls,id;
        INT x,y,dx,dy;
        DWORD style,ex;
    } wrong={0,unrelated,0x490,10,10,50,20,WS_CHILD|WS_VISIBLE|ES_MULTILINE,0};
    _Static_assert(sizeof(wrong)==48,"existing child fixture wire size");
    TEST(!GuiRequest(root,GUI_OPEN_VISIBLE_CHILD_FIXTURE,0,(unsigned *)&wrong),76);
    TEST(!CreateWindowExW(0,L"Edit",NULL,WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_PASSWORD,
                          0,0,8,8,root,NULL,NULL,NULL) && GetLastError()==ERROR_NOT_SUPPORTED,77);
    TEST(!CreateWindowExW(WS_EX_LAYOUTRTL,L"Edit",NULL,WS_CHILD|WS_VISIBLE|ES_MULTILINE,
                          0,0,8,8,root,NULL,NULL,NULL) && GetLastError()==ERROR_NOT_SUPPORTED,78);

#ifdef EXECUTE_EDIT_CAPTION_CLOSE_TEST
    TEST(!CreateWindowExW(0,unrelated_name,NULL,WS_CHILD|WS_VISIBLE,0,0,8,8,
                          root,NULL,NULL,NULL) && GetLastError()==ERROR_INVALID_PARAMETER &&
         !CreateWindowExW(0,L"Edit",NULL,WS_CHILD|WS_VISIBLE,0,0,8,8,
                          root,NULL,NULL,NULL) && GetLastError()==ERROR_INVALID_PARAMETER,136);
    const struct {DWORD style,ex; HWND owner;} others[]={
        {root_style|WS_THICKFRAME,0,NULL},
        {root_style,WS_EX_LAYOUTRTL,NULL},
        {root_style,0,root},
    };
    /* This separate clean scene exercises extra visible windows without
     * diverting the dirty scene's real keyboard input to a different one. */
    for (unsigned i=0;mode==L'c' && i<sizeof(others)/sizeof(others[0]);i++) {
        HWND other=CreateWindowExW(others[i].ex,root_name,L"Outside caption scope",others[i].style,
                                  205,12,160,100,others[i].owner,NULL,NULL,NULL);
        TEST(other && !CreateWindowExW(0,L"Edit",NULL,WS_CHILD|WS_VISIBLE|ES_MULTILINE,
                                       0,0,8,8,other,NULL,NULL,NULL) &&
             GetLastError()==ERROR_INVALID_PARAMETER && DestroyWindow(other),137+i);
    }
#endif
    DWORD faces=0;
    const HANDLE resource=AddFontMemResourceEx((void *)font_bytes,sizeof(font_bytes),NULL,&faces);
    const LOGFONTW face={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    const HFONT font=CreateFontIndirectW(&face);
    const WNDPROC proc=(WNDPROC)GetWindowLongPtrW(edit,GWLP_WNDPROC);
    TEST(resource && faces==1 && font && proc,79);
    CallWindowProcW(proc,edit,WM_SETFONT,(WPARAM)font,TRUE);
    TEST((HFONT)CallWindowProcW(proc,edit,WM_GETFONT,0,0)==font,80);
    if (navigating) return navigate(mode==L'b',font,resource);
    if (querying) return query_lines(mode==L'z',font,resource);
#ifdef EXECUTE_EDIT_CLOSE_TEST
    if (closing) return check_close(mode==L'd',font,resource);
#endif
    TEST(SetWindowTextW(edit,L"A\r\nB") && text_is(L"A\r\nB") && !modified() &&
         !updates && !changes && !SetWindowTextW(edit,L"A\nB") && text_is(L"A\r\nB") &&
         !SetWindowTextW(edit,L"A\rB") && text_is(L"A\r\nB"),81);
    TEST(SetWindowTextW(edit,L"AB") && text_is(L"AB") && !modified() &&
         !updates && !changes && !bad && SetFocus(edit)==root && GetFocus()==edit,82);
    SendMessageW(edit,EM_LIMITTEXT,3,0);
    _cputs("one-line-clean");

    MSG msg;
    UINT stage=0;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_PACKET)
            TEST(msg.hwnd==edit && TranslateMessage(&msg),83);
        DispatchMessageW(&msg);
        TEST(!bad,84);
        if (msg.hwnd==root && msg.message==WM_SETFOCUS && GetFocus()==root)
            SetFocus(edit);
        if (msg.hwnd!=edit) continue;
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN && stage==0) {
            TEST(text_is(L"AB") && !modified() && !updates && !changes && maxima==1,85);
            SendMessageW(edit,EM_LIMITTEXT,6,0);
            stage=1;
            _cputs("atomic-limit-rejected");
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN && stage==1) {
            TEST(text_is(L"AB\r\n") && modified() && updates==1 && changes==1 && maxima==1,86);
            stage=2;
            _cputs("crlf-inserted");
        } else if (msg.message==WM_CHAR && stage==2) {
            TEST(msg.wParam==L'A' && text_is(L"AB\r\nA") && modified() && updates==2 && changes==2,87);
            SendMessageW(edit,EM_SETMODIFY,0,0);
            TEST(!modified(),88);
            stage=3;
            _cputs("two-lines-visible");
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_BACK && stage==3) {
            TEST(text_is(L"ABA") && modified() && updates==3 && changes==3 && maxima==1,89);
            stage=4;
            _cputs("atomic-crlf-delete");
        } else if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && stage==4) {
            TEST(SetWindowTextW(edit,L"") && text_is(L"") && !modified() &&
                 updates==3 && changes==3 && !bad,90);
            TEST(DestroyWindow(root) && !IsWindow(root) && !IsWindow(edit) &&
                 DeleteObject(font) && RemoveFontMemResourceEx(resource),91);
            _cputs("multiline-closed");
            return 42;
        }
    }
    return 92;
}
