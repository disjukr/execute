/* SPDX-License-Identifier: MIT */
#include <windows.h>

static DWORD owner;
static LONG changed;
static LRESULT CALLBACK proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_WINDOWPOSCHANGED) {
        if (GetCurrentThreadId()!=owner) ExitProcess(11);
        changed++;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}

static DWORD WINAPI layout(void *hwnd)
{
    return SetWindowPos(hwnd,NULL,7,9,64,32,SWP_NOZORDER|SWP_NOACTIVATE);
}

void start(void)
{
    owner=GetCurrentThreadId();
    WNDCLASSW cls={.lpfnWndProc=proc,.hInstance=GetModuleHandleW(NULL),.lpszClassName=L"GuestLayout"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,100,80,NULL,NULL,cls.hInstance,NULL);
    HWND child=CreateWindowExW(0,cls.lpszClassName,L"",WS_CHILD,0,0,100,80,parent,NULL,cls.hInstance,NULL);
    if (!parent || !child) ExitProcess(2);
    changed=0;
    HANDLE thread=CreateThread(NULL,0,layout,child,0,NULL);
    if (!thread) ExitProcess(3);
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        DWORD status=WaitForSingleObject(thread,5);
        if (status==WAIT_OBJECT_0) break;
        if (status!=WAIT_TIMEOUT) ExitProcess(4);
    }
    DWORD result=0;
    GetExitCodeThread(thread,&result);
    CloseHandle(thread);
    RECT r;
    if (!result || !changed || !GetClientRect(child,&r) || r.right!=64 || r.bottom!=32) ExitProcess(5);
    HRGN exposed=CreateRectRgn(0,0,0,0);
    if (ScrollWindowEx(child,0,-5,NULL,NULL,exposed,&r,SW_INVALIDATE)!=SIMPLEREGION ||
        r.left || r.top!=27 || r.right!=64 || r.bottom!=32) ExitProcess(6);
    if (GetRgnBox(exposed,&r)!=SIMPLEREGION || r.top!=27 || r.bottom!=32) ExitProcess(7);
    DeleteObject(exposed);
    DestroyWindow(parent);
    ExitProcess(42);
}
