#include <windows.h>

static HWND edited_window;
static DWORD previous_style, proposed_style, amended_style, committed_style;
static unsigned changing, changed;

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (hwnd==edited_window && (INT)wparam==GWL_STYLE) {
        STYLESTRUCT *style=(STYLESTRUCT *)lparam;
        if (message==WM_STYLECHANGING) {
            if (changing!=changed || style->styleOld!=previous_style ||
                style->styleNew!=proposed_style ||
                (DWORD)GetWindowLongW(hwnd,GWL_STYLE)!=previous_style)
                ExitProcess(5);
            style->styleNew=amended_style;
            ++changing;
        } else if (message==WM_STYLECHANGED) {
            if (changing!=changed+1 || style->styleOld!=previous_style ||
                style->styleNew!=committed_style ||
                (DWORD)GetWindowLongPtrW(hwnd,GWL_STYLE)!=committed_style)
                ExitProcess(6);
            ++changed;
        }
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,
                         .lpszClassName=L"Execute child style probe"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,40,40,
                                NULL,NULL,instance,NULL);
    edited_window=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,cls.lpszClassName,L"",WS_POPUP,
                                  0,0,1,1,NULL,NULL,instance,NULL);
    if (!parent || !edited_window || GetParent(edited_window) || IsWindowVisible(edited_window))
        ExitProcess(2);

    previous_style=(DWORD)GetWindowLongW(edited_window,GWL_STYLE);
    proposed_style=(previous_style&~WS_POPUP)|WS_CHILD;
    amended_style=proposed_style|WS_CLIPCHILDREN;
    committed_style=amended_style|WS_CLIPSIBLINGS;
    SetLastError(0);
    LONG old=SetWindowLongW(edited_window,GWL_STYLE,(LONG)proposed_style);
    if ((DWORD)old!=previous_style) ExitProcess(0x10000|GetLastError());
    if (changing!=1 || changed!=1 || (DWORD)GetWindowLongW(edited_window,GWL_STYLE)!=committed_style)
        ExitProcess(3);

    previous_style=committed_style;
    proposed_style=previous_style|WS_DISABLED;
    amended_style=proposed_style&~WS_CLIPCHILDREN;
    committed_style=amended_style|WS_CLIPSIBLINGS;
    LONG_PTR old_ptr=SetWindowLongPtrW(edited_window,GWL_STYLE,(LONG_PTR)proposed_style);
    if ((DWORD)old_ptr!=previous_style || changing!=2 || changed!=2 ||
        (DWORD)GetWindowLongPtrW(edited_window,GWL_STYLE)!=committed_style)
        ExitProcess(4);

    SetLastError(0);
    HWND old_parent=SetParent(edited_window,parent);
    if (!old_parent && GetLastError()) ExitProcess(0x20000|GetLastError());
    if ((old_parent && old_parent!=GetDesktopWindow()) || GetParent(edited_window)!=parent ||
        IsWindowVisible(edited_window) || (DWORD)GetWindowLongW(edited_window,GWL_STYLE)!=committed_style ||
        !(GetWindowLongW(edited_window,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP) ||
        changing!=2 || changed!=2)
        ExitProcess(7);
    if (!DestroyWindow(edited_window) || IsWindow(edited_window) || !DestroyWindow(parent))
        ExitProcess(8);
    ExitProcess(42);
}
