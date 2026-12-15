/* Use the application's in-process dispatcher and its guest ALPC registrar.
 * A separate OS CoreMessaging instance would require the Windows service
 * registrar and would not own the thread's App SDK dispatcher. */
#include <windows.h>
#include <winternl.h>

static LONG desktop_session;
/* Desktop XAML can create a dispatcher queue before it opens a CoreUI session. */
static HMODULE load_dispatcher(void)
{
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) {
        runtime=LoadLibraryW(L"CoreMessagingXP.dll");
        if (runtime) InterlockedExchange(&desktop_session,1);
    }
    return runtime;
}

HRESULT WINAPI CoreUICreateEx(DWORD flags,IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    if ((flags&~7u) || (flags&6)==6) return E_INVALIDARG;
    HMODULE runtime=load_dispatcher();
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *create)(DWORD,IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgCreateSession");
    return create ? create(flags,session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

static HRESULT wrap_session(IUnknown **);
HRESULT WINAPI CoreUICreate(IUnknown **session)
{
    HRESULT hr=CoreUICreateEx(0,session);
    return SUCCEEDED(hr) && InterlockedCompareExchange(&desktop_session,0,0) ? wrap_session(session) : hr;
}

HRESULT WINAPI CoreUIOpenExisting(IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *open)(IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgGetExistingSession");
    return open ? open(session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

/* The desktop registrar lives outside the package. Keep its named endpoints
 * in the guest object namespace and tie each registration to its dispatcher
 * thread. External debugger connections are outside this namespace. */
struct diagnostics_port {
    HANDLE listener;
    FARPROC callback;
    void *context;
};
static LONG port_slot=FLS_OUT_OF_INDEXES;

static void WINAPI release_port(void *value)
{
    struct diagnostics_port *port=value;
    if (!port) return;
    CloseHandle(port->listener);
    HeapFree(GetProcessHeap(),0,port);
}

HRESULT WINAPI VisualDiagnosticsPort_Register(const WCHAR *name,FARPROC callback,void *context)
{
    static const WCHAR prefix[]=L"\\RPC Control\\";
    WCHAR path[MAX_PATH];
    ULONG length=ARRAYSIZE(prefix)-1;
    if (!name || !*name || !callback) return E_INVALIDARG;
    for (ULONG i=0;i<length;i++) path[i]=prefix[i];
    while (*name) {
        if (*name=='\\' || length>=ARRAYSIZE(path)-1) return E_INVALIDARG;
        path[length++]=*name++;
    }
    path[length]=0;
    if (port_slot==-1) {
        DWORD slot=FlsAlloc(release_port);
        if (slot==FLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        if (InterlockedCompareExchange(&port_slot,slot,-1)!=-1) FlsFree(slot);
    }
    if (FlsGetValue(port_slot)) return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);

    NTSTATUS (WINAPI *create)(HANDLE *,OBJECT_ATTRIBUTES *,void *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtAlpcCreatePort");
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    struct diagnostics_port *port=HeapAlloc(GetProcessHeap(),0,sizeof(*port));
    if (!port) return E_OUTOFMEMORY;
    UNICODE_STRING object_name={length*sizeof(WCHAR),sizeof(path),path};
    OBJECT_ATTRIBUTES attrs={.Length=sizeof(attrs),.ObjectName=&object_name,.Attributes=OBJ_CASE_INSENSITIVE};
    NTSTATUS status=create(&port->listener,&attrs,NULL);
    if (status<0) {
        HeapFree(GetProcessHeap(),0,port);
        return HRESULT_FROM_NT(status);
    }
    port->callback=callback;
    port->context=context;
    if (!FlsSetValue(port_slot,port)) {
        release_port(port);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

HRESULT WINAPI VisualDiagnosticsPort_Unregister(void)
{
    struct diagnostics_port *port=port_slot==-1 ? NULL : FlsGetValue(port_slot);
    if (!port) return S_FALSE;
    if (!FlsSetValue(port_slot,NULL)) return HRESULT_FROM_WIN32(GetLastError());
    release_port(port);
    return S_OK;
}

/* The system XAML runtime uses IExportMessageSession to create a local
 * diagnostics endpoint. App SDK sessions lack the desktop port methods.
 * Keep the real dispatcher alive and delegate other interface queries. */
struct local_message {
    const FARPROC *methods;
    LONG refs;
    IUnknown *dispatcher;
    struct local_message *port;
    FARPROC callback;
    void *context;
    BOOL registered;
};

static ULONG WINAPI local_add(struct local_message *obj)
{
    return InterlockedIncrement(&obj->refs);
}
static ULONG WINAPI local_release(struct local_message *obj)
{
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) {
        if (obj->registered) VisualDiagnosticsPort_Unregister();
        if (obj->port) local_release(obj->port);
        if (obj->dispatcher) obj->dispatcher->lpVtbl->Release(obj->dispatcher);
        HeapFree(GetProcessHeap(),0,obj);
    }
    return refs;
}
static HRESULT WINAPI local_query(struct local_message *obj,REFIID iid,void **out)
{
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!iid || !out) return E_POINTER;
    *out=NULL;
    unsigned int i=0;
    while (i<sizeof(unknown) && ((const BYTE *)iid)[i]==((const BYTE *)&unknown)[i]) i++;
    if (i==sizeof(unknown)) {
        local_add(obj);
        *out=obj;
        return S_OK;
    }
    if (!obj->dispatcher) return E_NOINTERFACE;
    return obj->dispatcher->lpVtbl->QueryInterface(obj->dispatcher,iid,out);
}
static HRESULT WINAPI local_unsupported(struct local_message *obj) { return E_NOTIMPL; }
#define LOCAL_BASE (FARPROC)local_query,(FARPROC)local_add,(FARPROC)local_release
#define LOCAL_UNUSED (FARPROC)local_unsupported
static HRESULT local_new(const FARPROC *methods,struct local_message **out)
{
    if (!out) return E_POINTER;
    struct local_message *obj=*out=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->methods=methods;
    obj->refs=1;
    return S_OK;
}
static HRESULT WINAPI local_port(struct local_message *session,void *security,struct local_message **out)
{
    static const FARPROC methods[]={LOCAL_BASE,LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED};
    return local_new(methods,out);
}
static HRESULT WINAPI local_endpoint(struct local_message *session,FARPROC callback,void *context,
                                     struct local_message *port,struct local_message **out)
{
    static const FARPROC methods[]={LOCAL_BASE,LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED};
    if (!callback || !port) return E_INVALIDARG;
    HRESULT hr=local_new(methods,out);
    if (SUCCEEDED(hr)) {
        local_add(port);
        (*out)->port=port;
        (*out)->callback=callback;
        (*out)->context=context;
    }
    return hr;
}
static HRESULT WINAPI local_register(struct local_message *registrar,const WCHAR *name,
                                     struct local_message *endpoint,DWORD flags)
{
    if (!endpoint || !endpoint->port) return E_INVALIDARG;
    HRESULT hr=VisualDiagnosticsPort_Register(name,endpoint->callback,endpoint->context);
    if (SUCCEEDED(hr)) registrar->registered=TRUE;
    return hr;
}
static HRESULT WINAPI local_unregister(struct local_message *registrar,const WCHAR *name)
{
    if (!registrar->registered) return S_FALSE;
    registrar->registered=FALSE;
    return VisualDiagnosticsPort_Unregister();
}
static HRESULT WINAPI local_registrar(struct local_message *session,struct local_message **out)
{
    static const FARPROC methods[]={LOCAL_BASE,LOCAL_UNUSED,LOCAL_UNUSED,
                                    (FARPROC)local_register,(FARPROC)local_unregister};
    return local_new(methods,out);
}
static HRESULT WINAPI local_group(struct local_message *session,void **out)
{
    typedef HRESULT (WINAPI *create_group)(IUnknown *,void **);
    IUnknown *inner=session->dispatcher;
    return ((create_group *)inner->lpVtbl)[5](inner,out);
}
static HRESULT WINAPI local_timer(struct local_message *session,FARPROC callback,void *context,void **out)
{
    typedef HRESULT (WINAPI *create_timer)(IUnknown *,FARPROC,void *,void **);
    IUnknown *inner=session->dispatcher;
    return ((create_timer *)inner->lpVtbl)[18](inner,callback,context,out);
}
static HRESULT wrap_session(IUnknown **session)
{
    static const FARPROC methods[]={
        LOCAL_BASE,(FARPROC)local_registrar,LOCAL_UNUSED,(FARPROC)local_group,LOCAL_UNUSED,LOCAL_UNUSED,
        (FARPROC)local_port,LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED,(FARPROC)local_endpoint,
        LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED,LOCAL_UNUSED,(FARPROC)local_timer,LOCAL_UNUSED,
        /* Desktop session extensions include cross-process conversation setup. */
        [20 ... 63]=LOCAL_UNUSED
    };
    struct local_message *obj;
    HRESULT hr=local_new(methods,&obj);
    if (FAILED(hr)) {
        (*session)->lpVtbl->Release(*session);
        *session=NULL;
        return hr;
    }
    obj->dispatcher=*session;
    *session=(IUnknown *)obj;
    return S_OK;
}

/* Share the same thread queue with the in-process dispatcher. */
struct dispatcher_options { DWORD size,thread,apartment; };

HRESULT WINAPI CreateDispatcherQueueController(struct dispatcher_options options,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (options.size!=sizeof(options)) return E_INVALIDARG;
    HMODULE runtime=load_dispatcher();
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    typedef HRESULT (WINAPI *create_fn)(struct dispatcher_options,IUnknown **);
    create_fn create=(create_fn)GetProcAddress(runtime,"WinUICreateDispatcherQueueController");
    return create ? create(options,out) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

/* Windows.System.DispatcherQueue and the App SDK queue have the same
 * dispatch ABI but use different identifiers for the session accessor. */
static BOOL queue_iid_equal(REFIID a,REFIID b)
{
    for (unsigned i=0;i<sizeof(IID);++i) if (((BYTE *)a)[i]!=((BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static HRESULT WINAPI queue_query(struct local_message *obj,REFIID iid,void **out)
{
    static const IID system_queue={0x603e88e4,0xa338,0x4ffe,{0xa4,0x57,0xa5,0xcf,0xb9,0xce,0xb8,0x99}};
    static const IID inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    static const IID system_partner={0x1574672c,0xd483,0x40de,{0xa9,0x0a,0x83,0x92,0x38,0x81,0xcb,0x6e}};
    static const IID sdk_partner={0x383ce5be,0xa662,0x4f84,{0xb0,0xc5,0xc9,0xc8,0xea,0xdf,0x05,0x95}};
    if (!iid || !out) return E_POINTER;
    if (queue_iid_equal(iid,&system_queue) || queue_iid_equal(iid,&inspectable)) {
        *out=obj;
        local_add(obj);
        return S_OK;
    }
    return local_query(obj,queue_iid_equal(iid,&system_partner) ? &sdk_partner : iid,out);
}
#define QUEUE_METHOD(index) \
static HRESULT WINAPI queue_method_##index(struct local_message *obj,ULONG_PTR a,ULONG_PTR b,ULONG_PTR c) \
{ \
    typedef HRESULT (WINAPI *method)(IUnknown *,ULONG_PTR,ULONG_PTR,ULONG_PTR); \
    return ((method *)obj->dispatcher->lpVtbl)[index](obj->dispatcher,a,b,c); \
}
QUEUE_METHOD(3)
QUEUE_METHOD(4)
QUEUE_METHOD(5)
QUEUE_METHOD(6)
QUEUE_METHOD(7)
QUEUE_METHOD(8)
QUEUE_METHOD(9)
QUEUE_METHOD(10)
QUEUE_METHOD(11)
QUEUE_METHOD(12)
QUEUE_METHOD(14)
#undef QUEUE_METHOD
#include "coremessaging-timer.h"

HRESULT WINAPI GetDispatcherQueueForCurrentThread(IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return S_OK;
    typedef HRESULT (WINAPI *get_fn)(IUnknown **);
    get_fn get=(get_fn)GetProcAddress(runtime,"WinUIGetDispatcherQueueForCurrentThread");
    if (!get) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    HRESULT hr=get(out);
    if (FAILED(hr) || !*out || !InterlockedCompareExchange(&desktop_session,0,0)) return hr;
    static const FARPROC methods[]={
        (FARPROC)queue_query,(FARPROC)local_add,(FARPROC)local_release,
        (FARPROC)queue_method_3,(FARPROC)queue_method_4,(FARPROC)queue_method_5,
        (FARPROC)create_system_timer,(FARPROC)queue_method_7,(FARPROC)queue_method_8,
        (FARPROC)queue_method_9,(FARPROC)queue_method_10,(FARPROC)queue_method_11,(FARPROC)queue_method_12
    };
    struct local_message *wrapper;
    hr=local_new(methods,&wrapper);
    if (FAILED(hr)) { (*out)->lpVtbl->Release(*out); *out=NULL; return hr; }
    wrapper->dispatcher=*out;
    *out=(IUnknown *)wrapper;
    return S_OK;
}
