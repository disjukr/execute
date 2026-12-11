#include <windows.h>
#include <roapi.h>
#include <winstring.h>

static const IID interop_iid={0x5ad8cba7,0x4c01,0x4dac,{0x90,0x74,0x82,0x78,0x94,0x29,0x2d,0x63}};
static const IID manager_iid={0x7d56d344,0x8464,0x4faf,{0xaa,0x49,0x37,0xea,0x6e,0x2d,0x7b,0xd1}};
static const IID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID missing_iid={0x51150782,0,0,{0}};

struct interop;
struct manager;
struct handler;

struct interop {
    const struct {
        HRESULT (WINAPI *query)(struct interop *,REFIID,void **);
        ULONG (WINAPI *addref)(struct interop *);
        ULONG (WINAPI *release)(struct interop *);
        void *get_iids,*get_class,*get_trust;
        HRESULT (WINAPI *get_for_window)(struct interop *,HWND,REFIID,void **);
    } *vtable;
};

struct manager {
    const struct {
        HRESULT (WINAPI *query)(struct manager *,REFIID,void **);
        ULONG (WINAPI *addref)(struct manager *);
        ULONG (WINAPI *release)(struct manager *);
        void *get_iids,*get_class,*get_trust;
        HRESULT (WINAPI *add_requested)(struct manager *,struct handler *,INT64 *);
        HRESULT (WINAPI *remove_requested)(struct manager *,INT64);
        HRESULT (WINAPI *get_concurrent)(struct manager *,BYTE *);
        HRESULT (WINAPI *put_concurrent)(struct manager *,BYTE);
    } *vtable;
};

struct handler {
    const struct handler_vtable {
        HRESULT (WINAPI *query)(struct handler *,REFIID,void **);
        ULONG (WINAPI *addref)(struct handler *);
        ULONG (WINAPI *release)(struct handler *);
        HRESULT (WINAPI *invoke)(struct handler *,void *,void *);
    } *vtable;
    ULONG refs;
};

static ULONG WINAPI addref(struct handler *handler) { return ++handler->refs; }
static ULONG WINAPI release(struct handler *handler) { return --handler->refs; }
static HRESULT WINAPI query(struct handler *handler,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (iid->Data1 || iid->Data2 || iid->Data3) return E_NOINTERFACE;
    for (unsigned i=0;i<sizeof(iid->Data4);++i)
        if (iid->Data4[i]!=unknown_iid.Data4[i]) return E_NOINTERFACE;
    *out=handler;
    addref(handler);
    return S_OK;
}
static HRESULT WINAPI invoke(struct handler *handler,void *sender,void *args)
{
    ExitProcess(10); /* Registering a callback must not synthesize a drag. */
}
static const struct handler_vtable handler_vtable={query,addref,release,invoke};

static HWND create_window(LPCWSTR name,HINSTANCE instance)
{
    return CreateWindowExW(0,name,L"",WS_POPUP,0,0,16,16,NULL,NULL,instance,NULL);
}

void start(void)
{
    static const WCHAR name[]=L"Windows.ApplicationModel.DataTransfer.DragDrop.Core.CoreDragDropManager";
    HSTRING class_name=NULL;
    struct interop *interop=NULL;
    if (RoInitialize(RO_INIT_MULTITHREADED)!=S_OK ||
        WindowsCreateString(name,ARRAYSIZE(name)-1,&class_name)!=S_OK)
        ExitProcess(1);
    HRESULT hr=RoGetActivationFactory(class_name,&interop_iid,(void **)&interop);
    WindowsDeleteString(class_name);
    if (hr!=S_OK || !interop) ExitProcess(hr==S_OK ? 11 : (DWORD)hr);
    HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.hInstance=instance,
                         .lpszClassName=L"Execute drag manager probe"};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND hwnd=create_window(cls.lpszClassName,instance);
    HWND other_hwnd=create_window(cls.lpszClassName,instance);
    struct manager *manager=NULL,*same=NULL,*other=NULL;
    if (!hwnd || !other_hwnd) ExitProcess(2);

    struct manager *invalid=(void *)1;
    if (interop->vtable->get_for_window(interop,NULL,&manager_iid,(void **)&invalid)!=
            HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) || invalid ||
        interop->vtable->get_for_window(interop,GetDesktopWindow(),&manager_iid,(void **)&invalid)!=
            E_ACCESSDENIED || invalid)
        ExitProcess(3);
    if (interop->vtable->get_for_window(interop,hwnd,&missing_iid,(void **)&invalid)!=E_NOINTERFACE ||
        invalid || interop->vtable->get_for_window(interop,hwnd,&manager_iid,(void **)&manager)!=S_OK ||
        !manager || interop->vtable->get_for_window(interop,hwnd,&manager_iid,(void **)&same)!=S_OK ||
        !same || interop->vtable->get_for_window(interop,other_hwnd,&manager_iid,(void **)&other)!=S_OK ||
        !other)
        ExitProcess(4);
    IUnknown *identity=NULL,*same_identity=NULL;
    if (manager->vtable->query(manager,&unknown_iid,(void **)&identity)!=S_OK || !identity ||
        same->vtable->query(same,&unknown_iid,(void **)&same_identity)!=S_OK || identity!=same_identity)
        ExitProcess(12);
    identity->lpVtbl->Release(identity);
    same_identity->lpVtbl->Release(same_identity);

    BYTE enabled=1;
    if (manager->vtable->get_concurrent(manager,&enabled)!=S_OK || enabled ||
        manager->vtable->put_concurrent(manager,1)!=S_OK ||
        same->vtable->get_concurrent(same,&enabled)!=S_OK || enabled!=1 ||
        other->vtable->get_concurrent(other,&enabled)!=S_OK || enabled)
        ExitProcess(5);
    if (manager->vtable->put_concurrent(manager,0)!=S_OK ||
        manager->vtable->get_concurrent(manager,&enabled)!=S_OK || enabled)
        ExitProcess(6);

    struct handler handler={&handler_vtable,1};
    INT64 first=0,second=0;
    if (manager->vtable->add_requested(manager,&handler,&first)!=S_OK || !first || handler.refs!=2 ||
        manager->vtable->add_requested(manager,&handler,&second)!=S_OK ||
        !second || first==second || handler.refs!=3)
        ExitProcess(7);
    if (manager->vtable->remove_requested(manager,0)!=S_OK || handler.refs!=3 ||
        manager->vtable->remove_requested(manager,first)!=S_OK || handler.refs!=2 ||
        manager->vtable->remove_requested(manager,first)!=S_OK || handler.refs!=2 ||
        manager->vtable->remove_requested(manager,second)!=S_OK || handler.refs!=1)
        ExitProcess(8);

    INT64 retained=0;
    if (manager->vtable->add_requested(manager,&handler,&retained)!=S_OK || !retained ||
        handler.refs!=2)
        ExitProcess(13);
    same->vtable->release(same);
    manager->vtable->release(manager);
    if (handler.refs!=2 || !DestroyWindow(hwnd) || handler.refs!=1)
        ExitProcess(14);

    struct handler kept={&handler_vtable,1};
    retained=0;
    if (other->vtable->add_requested(other,&kept,&retained)!=S_OK || !retained ||
        other->vtable->put_concurrent(other,1)!=S_OK ||
        !DestroyWindow(other_hwnd) || kept.refs!=2 ||
        other->vtable->get_concurrent(other,&enabled)!=S_OK || enabled!=1)
        ExitProcess(15);
    other->vtable->release(other);
    if (kept.refs!=1 ||
        interop->vtable->get_for_window(interop,hwnd,&manager_iid,(void **)&invalid)!=
            HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) || invalid)
        ExitProcess(9);
    interop->vtable->release(interop);
    RoUninitialize();
    ExitProcess(42);
}
