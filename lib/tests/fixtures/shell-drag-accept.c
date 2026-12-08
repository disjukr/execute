#include <windows.h>
#include <shellapi.h>

static unsigned changing, changed;
static BOOL veto;
static DWORD old_style, new_style;
static const DWORD original=WS_EX_TOPMOST|WS_EX_TOOLWINDOW;

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg==WM_NCCREATE) return TRUE;
    if (msg==WM_STYLECHANGING || msg==WM_STYLECHANGED) {
        STYLESTRUCT *style=(void *)lp;
        if ((INT_PTR)wp!=GWL_EXSTYLE || !style) ExitProcess(1);
        if (msg==WM_STYLECHANGING) {
            if ((DWORD)GetWindowLongW(hwnd,GWL_EXSTYLE)!=style->styleOld) ExitProcess(2);
            if (veto) style->styleNew &= ~WS_EX_ACCEPTFILES;
            ++changing;
        } else {
            if ((DWORD)GetWindowLongW(hwnd,GWL_EXSTYLE)!=style->styleNew) ExitProcess(3);
            old_style=style->styleOld;
            new_style=style->styleNew;
            ++changed;
        }
    }
    return 0;
}
static void check_transition(HWND hwnd, unsigned count, DWORD previous, DWORD current)
{
    if (changing!=count || changed!=count || old_style!=previous || new_style!=current ||
        (DWORD)GetWindowLongPtrW(hwnd,GWL_EXSTYLE)!=current) ExitProcess(5);
}
void start(void)
{
    static const WCHAR name[]=L"ShellDragAcceptFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
    if (!RegisterClassW(&cls)) ExitProcess(6);
    HWND hwnd=CreateWindowExW(original,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND other=CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!hwnd || !other || (DWORD)GetWindowLongA(hwnd,GWL_EXSTYLE)!=original) ExitProcess(7);

    DragAcceptFiles(hwnd,TRUE);
    check_transition(hwnd,1,original,original|WS_EX_ACCEPTFILES);
    DragAcceptFiles(hwnd,TRUE); /* Like Wine: a repeated setting still reaches USER32. */
    check_transition(hwnd,2,original|WS_EX_ACCEPTFILES,original|WS_EX_ACCEPTFILES);
    DragAcceptFiles(hwnd,FALSE);
    check_transition(hwnd,3,original|WS_EX_ACCEPTFILES,original);
    veto=TRUE;
    DragAcceptFiles(hwnd,TRUE);
    check_transition(hwnd,4,original,original);

    SetLastError(123);
    DragAcceptFiles(NULL,TRUE);
    if (GetLastError()!=123 || changing!=4 || changed!=4 || GetWindowLongA(other,GWL_EXSTYLE))
        ExitProcess(8);
    if (!DestroyWindow(hwnd)) ExitProcess(9);
    HWND fresh=CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!fresh || fresh==hwnd) ExitProcess(10);
    SetLastError(123);
    DragAcceptFiles(hwnd,TRUE);
    if (GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || changing!=4 || changed!=4 ||
        GetWindowLongA(fresh,GWL_EXSTYLE) || GetWindowLongA(other,GWL_EXSTYLE))
        ExitProcess(11);
    ExitProcess(42);
}
