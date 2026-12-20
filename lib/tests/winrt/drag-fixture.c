#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#define CHECK(ok,code) do { if (!(ok)) ExitProcess(code); } while (0)

static HWND window;
static IDataObject *payload;
static ULONG refs=1;
static UINT mode,queries,feedback,entered,over,left,dropped;

static HRESULT WINAPI source_query(IDropSource *self,REFIID iid,void **out) { *out=NULL;return E_NOINTERFACE; }
static ULONG WINAPI source_retain(IDropSource *self) { return 2; }
static ULONG WINAPI source_release(IDropSource *self) { return 1; }
static HRESULT WINAPI next_action(IDropSource *self,BOOL escape,DWORD keys)
{
    CHECK(++queries<10,11);
    if (mode==1) return escape ? DRAGDROP_S_CANCEL : S_OK;
    return queries>1 ? DRAGDROP_S_DROP : S_OK;
}
static HRESULT WINAPI show_effect(IDropSource *self,DWORD effect)
{
    CHECK(!(effect&~DROPEFFECT_COPY),12);
    feedback++;
    return DRAGDROP_S_USEDEFAULTCURSORS;
}
static IDropSourceVtbl source_methods={source_query,source_retain,source_release,next_action,show_effect};
static IDropSource source={&source_methods};

static HRESULT WINAPI query(IDropTarget *self,REFIID iid,void **out) { *out=NULL;return E_NOINTERFACE; }
static ULONG WINAPI retain(IDropTarget *self) { return ++refs; }
static ULONG WINAPI release(IDropTarget *self) { return --refs; }
static HRESULT WINAPI on_enter(IDropTarget *self,IDataObject *data,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(data==payload && *effect==DROPEFFECT_COPY && !entered++ && point.x==90 && point.y==90,13);
    *effect|=DROPEFFECT_MOVE;
    return S_OK;
}
static HRESULT WINAPI on_over(IDropTarget *self,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(entered==1 && *effect==DROPEFFECT_COPY,14);
    over++;
    if (mode==2) CHECK(RevokeDragDrop(window)==S_OK && refs==2,15);
    *effect|=DROPEFFECT_LINK;
    return S_OK;
}
static HRESULT WINAPI on_leave(IDropTarget *self) { left++; return S_OK; }
static HRESULT WINAPI on_drop(IDropTarget *self,IDataObject *data,DWORD keys,POINTL point,DWORD *effect)
{
    CHECK(mode==0 && data==payload && over && *effect==DROPEFFECT_COPY && !GetCapture(),16);
    dropped++;
    *effect|=DROPEFFECT_MOVE;
    return S_OK;
}
static IDropTargetVtbl methods={query,retain,release,on_enter,on_over,on_leave,on_drop};
static IDropTarget target={&methods};

void WINAPI start(void)
{
    DWORD effect=0xffffffff;
    CHECK(DoDragDrop(NULL,NULL,0,NULL)==CO_E_NOTINITIALIZED && OleInitialize(NULL)==S_OK,21);
    CHECK(DoDragDrop(NULL,&source,DROPEFFECT_COPY,&effect)==E_INVALIDARG,22);
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"OLE local drag"};
    CHECK(RegisterClassW(&cls),23);
    window=CreateWindowExW(0,cls.lpszClassName,L"OLE local drag",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        15,20,280,220,NULL,NULL,NULL,NULL);
    CHECK(window && RegisterDragDrop(window,&target)==S_OK && refs==2,24);
    CHECK(OpenClipboard(window) && EmptyClipboard() && CloseClipboard(),25);
    CHECK(OleGetClipboard(&payload)==S_OK && payload && SetCursorPos(90,90),26);
    for (mode=0;mode<3;mode++) {
        queries=feedback=entered=over=left=dropped=0;
        effect=0xffffffff;
        CHECK(mode==1 ? PostMessageW(window,WM_KEYDOWN,VK_ESCAPE,0) :
                        PostMessageW(window,WM_LBUTTONUP,0,0),27);
        HRESULT hr=DoDragDrop(payload,&source,DROPEFFECT_COPY,&effect);
        CHECK(hr==(mode==1 ? DRAGDROP_S_CANCEL : DRAGDROP_S_DROP),28);
        CHECK(entered==1 && over && feedback && !GetCapture(),29);
        CHECK(mode==0 ? (dropped==1 && !left && effect==DROPEFFECT_COPY) :
                         (!dropped && left==1 && effect==DROPEFFECT_NONE),30);
        CHECK(refs==(mode==2 ? 1 : 2),31);
    }
    CHECK(DestroyWindow(window) && refs==1,32);
    IDataObject_Release(payload);
    OleUninitialize();
    ExitProcess(42);
}
