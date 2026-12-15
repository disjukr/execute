#include <windows.h>

static INT_PTR CALLBACK handle(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_INITDIALOG) {
        HWND control=GetDlgItem(hwnd,20);
        WCHAR value[16];
        if (!control || !IsWindow(hwnd) || !SetDlgItemTextW(hwnd,20,L"Line one\r\nTwo") ||
            GetDlgItemTextW(hwnd,20,value,16)!=13 || value[10]!=L'T' ||
            SendMessageW(control,WM_GETTEXTLENGTH,0,0)!=13)
            ExitProcess(1);
        if (EnableWindow(control,FALSE) || !EnableWindow(control,TRUE))
            ExitProcess(2);
        if (lp==1) EndDialog(hwnd,24);
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL) {
        if (!lp || (HWND)lp!=GetDlgItem(hwnd,IDCANCEL)) ExitProcess(3);
        EndDialog(hwnd,42);
        return TRUE;
    }
    return FALSE;
}
void start(void)
{
    HMODULE self=GetModuleHandleW(NULL);
    HACCEL table=LoadAcceleratorsW(self,MAKEINTRESOURCEW(124));
    ACCEL entry={0};
    if (!table || CopyAcceleratorTableW(table,&entry,1)!=1 || entry.fVirt!=(FVIRTKEY|FCONTROL) ||
        entry.key!='G' || entry.cmd!=77 || !DestroyAcceleratorTable(table) ||
        CopyAcceleratorTableW(table,NULL,0)!=0) ExitProcess(9);
    HCURSOR hand=LoadCursorW(NULL,MAKEINTRESOURCEW(32649));
    CURSORINFO info={sizeof(info)};
    POINT pos;
    HCURSOR old=SetCursor(hand);
    if (!hand || GetCursor()!=hand || ShowCursor(FALSE)!=-1 ||
        !GetCursorInfo(&info) || info.hCursor!=hand || info.flags ||
        !GetCursorPos(&pos) || pos.x!=info.ptScreenPos.x || pos.y!=info.ptScreenPos.y ||
        ShowCursor(TRUE)!=0 || !GetCursorInfo(&info) || info.flags!=CURSOR_SHOWING ||
        SetCursor(old)!=hand) ExitProcess(8);
    if (DialogBoxParamW(self,MAKEINTRESOURCEW(123),NULL,handle,1)!=24) ExitProcess(4);
    INT_PTR code=DialogBoxParamW(self,MAKEINTRESOURCEW(123),NULL,handle,0);
    ExitProcess((DWORD)code);
}
