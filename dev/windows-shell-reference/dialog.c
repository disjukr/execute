// Measure only the fixture's own common file dialogs, with a known folder.
#define _WIN32_WINNT 0x0a00
#define WINVER 0x0a00
#define UNICODE
#define _UNICODE
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include "surface.h"

static IFileDialog *dialog;
static IShellItem *sample;
static const char *name;
static HWND window;
static UINT_PTR timer;
static BOOL captured;
static RECT tree;
static DWORD started;
static void check(HRESULT hr)
{
    if (FAILED(hr)) {
        fprintf(stderr, "File dialog HRESULT %08lx\n",(unsigned long)hr);
        exit(1);
    }
}

static LRESULT CALLBACK position(int code,WPARAM param,LPARAM data)
{
    if (code==HC_ACTION) {
        CWPSTRUCT *event=(CWPSTRUCT *)data;
        if (!window && event->message==WM_INITDIALOG && !GetParent(event->hwnd)) window=event->hwnd;
        if (event->hwnd==window && event->message==WM_WINDOWPOSCHANGING) {
            WINDOWPOS *pos=(WINDOWPOS *)event->lParam;
            if ((pos->flags&SWP_SHOWWINDOW) || !(pos->flags&SWP_NOMOVE)) {
                pos->flags=(pos->flags&~SWP_NOMOVE)|SWP_NOACTIVATE|SWP_NOZORDER;
                pos->x=GetSystemMetrics(SM_XVIRTUALSCREEN)-4096;
                pos->y=GetSystemMetrics(SM_YVIRTUALSCREEN);
            }
        }
    }
    return CallNextHookEx(NULL,code,param,data);
}

static BOOL CALLBACK measure(HWND hwnd,LPARAM arg)
{
    WCHAR cls[128];
    RECT rect;
    DWORD pid=0;
    GetWindowThreadProcessId(hwnd,&pid);
    if (pid!=GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
    GetClassNameW(hwnd,cls,ARRAYSIZE(cls));
    GetWindowRect(hwnd,&rect);
    MapWindowPoints(NULL,window,(POINT *)&rect,2);
    if (!lstrcmpiW(cls,L"NamespaceTreeControl")) tree=rect;
    printf("  ");
    logtext(cls);
    printf(" id=%d x=%ld y=%ld width=%ld height=%ld style=%08lx",
        GetDlgCtrlID(hwnd),rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,GetWindowLongW(hwnd,GWL_STYLE));
    if (hwnd==GetFocus()) printf(" focus");
    LOGFONTW lf;
    HFONT font=(HFONT)SendMessageW(hwnd,WM_GETFONT,0,0);
    if (font && GetObjectW(font,sizeof(lf),&lf)) {
        printf(" font=%ld/%ld ",lf.lfHeight,lf.lfWeight);
        logtext(lf.lfFaceName);
    }
    if (GetDlgCtrlID(hwnd)==IDOK || GetDlgCtrlID(hwnd)==IDCANCEL) {
        WCHAR label[64];
        if (!lstrcmpiW(cls,L"Button") && GetWindowTextW(hwnd,label,ARRAYSIZE(label))) {
            printf(" label=");
            logtext(label);
        }
    }
    puts("");
    return TRUE;
}

static void CALLBACK capture(HWND unused,UINT msg,UINT_PTR id,DWORD time)
{
    if (time-started>8000) {
        KillTimer(NULL,id);
        IFileDialog_Close(dialog,E_ABORT);
        return;
    }
    if (!window || !IsWindowVisible(window) || time-started<850) return;
    IShellItem *folder=NULL;
    int order=1;
    if (FAILED(IFileDialog_GetFolder(dialog,&folder))) return;
    HRESULT hr=IShellItem_Compare(folder,sample,SICHINT_CANONICAL,&order);
    IShellItem_Release(folder);
    if (FAILED(hr) || order) return;
    RECT rect,frame;
    GetWindowRect(window,&frame);
    GetClientRect(window,&rect);
    const int w=rect.right,h=rect.bottom;
    if (w<=0 || h<=0) return;
    struct surface s=surface(w,h);
    clear(s,RGB(255,255,255));
    RedrawWindow(window,NULL,NULL,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    if (!PrintWindow(window,s.dc,PW_CLIENTONLY|2)) fail("PrintWindow");
    GdiFlush();
    // DirectUI often submits the navigation band a frame after the footer.
    BOOL painted=FALSE;
    for (int i=0;i<w*h/5;i++) {
        if ((s.pixels[i]&0xffffff)!=0xffffff) { painted=TRUE; break; }
    }
    if (!painted) { dispose(s); return; }
    KillTimer(NULL,id);
    printf("%s %dx%d frame=%ldx%ld dpi=%u\n", name,w,h,frame.right-frame.left,frame.bottom-frame.top,
        GetDpiForWindow(window));
    tree=(RECT){0};
    EnumChildWindows(window,measure,0);
    // The navigation tree may contain machine-specific pinned items.
    // Only retain its bounds. The sample folder has no personal files.
    if (IsRectEmpty(&tree)) tree=(RECT){0,60,w/3,h-92};
    FillRect(s.dc,&tree,GetSysColorBrush(COLOR_WINDOW));
    save(s,name);
    dispose(s);
    captured=TRUE;
    fflush(stdout);
    PostMessageW(window,WM_COMMAND,IDCANCEL,(LPARAM)GetDlgItem(window,IDCANCEL));
}

#include "events.h"

static void run(const char *mode,BOOL save_as,BOOL folders,BOOL multi)
{
    const COMDLG_FILTERSPEC types[]={{L"Text documents (*.txt)",L"*.txt"},{L"All files (*.*)",L"*.*"}};
    GUID id;
    check(CoCreateGuid(&id));
    name=mode;
    captured=FALSE;
    window=NULL;
    check(CoCreateInstance(save_as ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog,NULL,
        CLSCTX_INPROC_SERVER,&IID_IFileDialog,(void **)&dialog));
    check(IFileDialog_SetClientGuid(dialog,&id));
    FILEOPENDIALOGOPTIONS options;
    check(IFileDialog_GetOptions(dialog,&options));
    check(IFileDialog_SetOptions(dialog,options|FOS_NOCHANGEDIR|FOS_DONTADDTORECENT|FOS_FORCEFILESYSTEM|
        (folders?FOS_PICKFOLDERS:0)|(multi?FOS_ALLOWMULTISELECT:0)));
    check(IFileDialog_SetFolder(dialog,sample));
    if (!folders) check(IFileDialog_SetFileTypes(dialog,ARRAYSIZE(types),types));
    if (save_as) check(IFileDialog_SetFileName(dialog,L"Notes.txt"));
    DWORD cookie;
    check(IFileDialog_Advise(dialog,&events,&cookie));
    HHOOK hook=SetWindowsHookExW(WH_CALLWNDPROC,position,NULL,GetCurrentThreadId());
    if (!hook) fail("SetWindowsHookEx");
    started=GetTickCount();
    timer=multi ? SetTimer(NULL,0,450,exercise) : SetTimer(NULL,0,150,capture);
    if (!timer) fail("SetTimer");
    HRESULT hr=IFileDialog_Show(dialog,NULL);
    KillTimer(NULL,timer);
    UnhookWindowsHookEx(hook);
    check(IFileDialog_Unadvise(dialog,cookie));
    IFileDialog_ClearClientData(dialog);
    IFileDialog_Release(dialog);
    if (!captured || hr!=HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        fprintf(stderr,"Could not measure %s (%lx)\n",mode,(DWORD)hr);
        exit(1);
    }
}

int main(void)
{
    WCHAR path[MAX_PATH];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    check(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED));
    DWORD length=GetFullPathNameW(L"sample",ARRAYSIZE(path),path,NULL);
    if (!length || length>=ARRAYSIZE(path)) fail("sample");
    check(SHCreateItemFromParsingName(path,NULL,&IID_IShellItem,(void **)&sample));
    run("open",FALSE,FALSE,FALSE);
    run("save",TRUE,FALSE,FALSE);
    run("folder",FALSE,TRUE,FALSE);
    run("multiple",FALSE,FALSE,TRUE);
    IShellItem_Release(sample);
    CoUninitialize();
    return 0;
}
