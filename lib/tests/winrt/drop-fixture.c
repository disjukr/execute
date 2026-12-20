#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#define CHECK(ok,code) do { if (!(ok)) ExitProcess(code); } while (0)

static LONG refs=1;
static UINT sequence;
static HWND window;

static HRESULT WINAPI query(IDropTarget *iface,REFIID iid,void **out)
{
    *out=NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI retain(IDropTarget *iface) { return ++refs; }
static ULONG WINAPI release(IDropTarget *iface) { return --refs; }
static HRESULT WINAPI enter(IDropTarget *iface,IDataObject *object,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(!sequence++ && *effect==DROPEFFECT_COPY,11);
    return S_OK;
}
static HRESULT WINAPI over(IDropTarget *iface,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(sequence++==1 && *effect==DROPEFFECT_COPY,12);
    return S_OK;
}
static HRESULT WINAPI leave(IDropTarget *iface) { ExitProcess(13); }
static HRESULT WINAPI drop(IDropTarget *iface,IDataObject *object,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(sequence++==2 && *effect==DROPEFFECT_COPY && point.x>=30 && point.y>=45,14);
    FORMATETC format={CF_UNICODETEXT,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium;
    CHECK(IDataObject_GetData(object,&format,&medium)==S_OK,15);
    const WCHAR *text=GlobalLock(medium.hGlobal);
    CHECK(text && text[0]=='A' && text[1]==0x03b2 && text[2]=='Z' && !text[3],16);
    GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
    CHECK(RevokeDragDrop(window)==S_OK && refs==2,17);
    PostQuitMessage(0);
    return S_OK;
}
static IDropTargetVtbl vtbl={query,retain,release,enter,over,leave,drop};
static IDropTarget target={&vtbl};

void WINAPI start(void)
{
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"OLE drop test"};
    CHECK(RegisterClassW(&cls),21);
    window=CreateWindowExW(0,cls.lpszClassName,L"OLE drop test",WS_OVERLAPPEDWINDOW,
        15,20,280,220,NULL,NULL,NULL,NULL);
    CHECK(window && OleInitialize(NULL)==S_OK,22);
    CHECK(RegisterDragDrop(window,&target)==S_OK,23);
    CHECK(RegisterDragDrop(window,&target)==DRAGDROP_E_ALREADYREGISTERED && refs==2,24);
    /* The browser dispatches a drop as soon as the canvas is visible.
     * Publish it only after the guest has registered the drop target. */
    ShowWindow(window,SW_SHOWNOACTIVATE);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    CHECK(sequence==3 && refs==1 && RevokeDragDrop(window)==DRAGDROP_E_NOTREGISTERED,25);
    CHECK(RegisterDragDrop(window,&target)==S_OK && DestroyWindow(window) && refs==1,26);
    OleUninitialize();
    ExitProcess(42);
}
