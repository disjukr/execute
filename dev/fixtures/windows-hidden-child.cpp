#include <windows.h>
#include <dcomp.h>

static HWND child;
static unsigned child_destroyed;

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (hwnd==child && message==WM_NCDESTROY) ++child_destroyed;
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

static void check_composition_target(HWND window)
{
    HMODULE dcomp=LoadLibraryW(L"dcomp.dll");
    auto create=(HRESULT (WINAPI *)(IDXGIDevice *,REFIID,void **))
        GetProcAddress(dcomp,"DCompositionCreateDevice");
    IDCompositionDevice *device=NULL;
    if (!create || create(NULL,__uuidof(IDCompositionDevice),(void **)&device)!=S_OK || !device)
        ExitProcess(5);
    IDCompositionTarget *target=NULL;
    if (device->CreateTargetForHwnd(window,TRUE,&target)!=S_OK || !target)
        ExitProcess(6);
    IDCompositionVisual *root=NULL;
    if (device->CreateVisual(&root)!=S_OK || !root ||
        root->SetOffsetX(1.0f)!=S_OK || target->SetRoot(root)!=S_OK ||
        root->Release()!=1 || device->Commit()!=S_OK)
        ExitProcess(7);
    IDCompositionTarget *duplicate=NULL;
    if (device->CreateTargetForHwnd(window,TRUE,&duplicate)!=E_ACCESSDENIED ||
        duplicate || target->Release()!=0 ||
        device->CreateTargetForHwnd(window,TRUE,&target)!=S_OK || !target ||
        device->Commit()!=S_OK || target->Release()!=0 ||
        device->Release()!=0 || !FreeLibrary(dcomp))
        ExitProcess(8);
}

extern "C" void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,
                         .lpszClassName=L"Execute hidden child probe"};
    ATOM atom=RegisterClassW(&cls);
    if (!atom) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,40,40,
                                NULL,NULL,instance,NULL);
    if (!parent || IsWindowVisible(parent)) ExitProcess(2);

    child=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,(LPCWSTR)MAKEINTATOM(atom),L"",WS_CHILD,
                           0,0,1,1,parent,NULL,instance,NULL);
    if (!child) ExitProcess(0x10000|GetLastError());
    RECT client;
    if (GetParent(child)!=parent || GetDlgCtrlID(child)!=0 ||
        (GetWindowLongPtrW(child,GWL_STYLE)&(WS_CHILD|WS_VISIBLE))!=WS_CHILD ||
        !(GetWindowLongPtrW(child,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP) ||
        IsWindowVisible(child) || !GetClientRect(child,&client) ||
        client.left || client.top || client.right!=1 || client.bottom!=1)
        ExitProcess(3);
    check_composition_target(child);
    if (!DestroyWindow(child) || IsWindow(child) || child_destroyed!=1 ||
        !IsWindow(parent) || !DestroyWindow(parent) || IsWindow(parent))
        ExitProcess(4);
    ExitProcess(42);
}
