/* Share the x64 accessibility checks with PE32, including WM_GETOBJECT
 * and the COM reference that is consumed exactly once. */
#define COBJMACROS
#include <windows.h>

static FARPROC required(HMODULE module,const char *name)
{
    FARPROC proc=module ? GetProcAddress(module,name) : NULL;
    if (!proc) ExitProcess(101);
    return proc;
}

#include "oleacc-probe.h"

static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_GETOBJECT && (LONG)lp==OBJID_CLIENT && acc_published)
        return acc_last=acc_result(acc_iid,wp,(IUnknown *)acc_published);
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void start(void)
{
    static const WCHAR name[]=L"WoW64 accessibility";
    WNDCLASSW cls={.lpfnWndProc=window_proc,.lpszClassName=name};
    if (!RegisterClassW(&cls)) ExitProcess(102);
    HWND parent=CreateWindowExW(0,name,name,WS_POPUP|WS_CAPTION,10,15,200,100,NULL,NULL,NULL,NULL);
    if (!parent) ExitProcess(108);
    HWND child=CreateWindowExW(0,L"Edit",L"Text",WS_CHILD|WS_VISIBLE,5,6,80,24,parent,NULL,NULL,NULL);
    WCHAR actual[ARRAYSIZE(name)];
    if (!child) ExitProcess(109);
    if (RealGetWindowClassW(parent,actual,ARRAYSIZE(actual))!=ARRAYSIZE(name)-1 ||
        lstrcmpW(actual,name)) ExitProcess(103);

    ShowWindow(parent,SW_SHOW);
    SetFocus(child);
    GUITHREADINFO info={.cbSize=sizeof(info)-1,.flags=0x1234};
    if (GetGUIThreadInfo(0,&info) || GetLastError()!=ERROR_INVALID_PARAMETER || info.flags!=0x1234)
        ExitProcess(104);
    info.cbSize=sizeof(info);
    if (!GetGUIThreadInfo(GetCurrentThreadId(),&info)) ExitProcess(105);
    if (info.hwndFocus!=child) ExitProcess(110);
    if (info.hwndActive!=parent || info.cbSize!=sizeof(info)) ExitProcess(111);
    if (!LoadLibraryW(L"combase.dll")) ExitProcess(106);
    check_oleacc(parent,child,name);
    SendMessageW(parent,WM_CLOSE,0,0);
    if (IsWindow(parent) || IsWindow(child)) ExitProcess(107);
    ExitProcess(42);
}
