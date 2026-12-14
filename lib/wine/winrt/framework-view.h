/* Single main view for a guest without the Windows app activation broker.
 * ABI from Wine windows.applicationmodel.core.idl. */
struct framework_view;
struct framework_source {
    const struct {
        IInspectableVtbl base;
        HRESULT (WINAPI *create)(struct framework_source *,struct framework_view **);
    } *vtbl;
};
struct framework_view {
    const struct {
        IInspectableVtbl base;
        HRESULT (WINAPI *initialize)(struct framework_view *,IInspectable *);
        HRESULT (WINAPI *set_window)(struct framework_view *,IInspectable *);
        HRESULT (WINAPI *load)(struct framework_view *,HSTRING);
        HRESULT (WINAPI *run)(struct framework_view *);
        HRESULT (WINAPI *uninitialize)(struct framework_view *);
    } *vtbl;
};

static const IID main_view_iid={0x638bb2db,0x451d,0x4661,{0xb0,0x99,0x41,0x4f,0x34,0xff,0xb9,0xf1}};
static const IID main_view2_iid={0x68eb7adf,0x917f,0x48eb,{0x9a,0xeb,0x7d,0xe5,0x3e,0x08,0x6a,0xb1}};
static const IID main_view3_iid={0x07ebe1b3,0xa4cf,0x4550,{0xab,0x70,0xb0,0x7e,0x85,0x33,0x0b,0xc8}};
static const IID main_view5_iid={0x2bc095a8,0x8ef0,0x446d,{0x9e,0x60,0x3a,0x3e,0x04,0x28,0xc6,0x71}};
static const IID internal_view_iid={0x2e5500b6,0x66ad,0x467f,{0xab,0xb5,0x02,0x2a,0x64,0x28,0x3d,0x88}};
static IInspectable main_view,main_view2,main_view3,main_view5,internal_view;
static LONG view_refs=1;
static void release_typed_handlers(struct list *handlers)
{
    struct list entries=LIST_INIT(entries);
    struct typed_event_handler_entry *entry,*next;

    AcquireSRWLockExclusive(&handlers_cs);
    list_move_tail(&entries,handlers);
    ReleaseSRWLockExclusive(&handlers_cs);

    /* Delegates can call guest code while releasing their last reference. */
    LIST_FOR_EACH_ENTRY_SAFE(entry,next,&entries,struct typed_event_handler_entry,entry)
    {
        list_remove(&entry->entry);
        IUnknown_Release(entry->handler);
        string_free(entry);
    }
}

#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
static void app_view_cleanup(void);
static void power_cleanup(void);
static void activity_cleanup(void);
#endif
static struct list view_handlers=LIST_INIT(view_handlers);

static ULONG WINAPI view_add(IInspectable *self) { return InterlockedIncrement(&view_refs); }
static ULONG WINAPI view_release(IInspectable *self) { return InterlockedDecrement(&view_refs); }
static HRESULT WINAPI view_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&settings_inspectable_iid) &&
        !agile_same_guid(iid,&main_view_iid) && !agile_same_guid(iid,&main_view2_iid) &&
        !agile_same_guid(iid,&main_view3_iid) && !agile_same_guid(iid,&main_view5_iid) &&
        !agile_same_guid(iid,&internal_view_iid)) return E_NOINTERFACE;
    *out=agile_same_guid(iid,&main_view2_iid) ? &main_view2 :
         agile_same_guid(iid,&main_view3_iid) ? &main_view3 :
         agile_same_guid(iid,&main_view5_iid) ? &main_view5 :
         agile_same_guid(iid,&internal_view_iid) ? &internal_view : &main_view;
    view_add(self);
    return S_OK;
}
static HRESULT WINAPI view_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(4*sizeof(IID));
    if (!*ids) return E_OUTOFMEMORY;
    **ids=main_view_iid;
    (*ids)[1]=main_view2_iid;
    (*ids)[2]=main_view3_iid;
    (*ids)[3]=main_view5_iid;
    *count=4;
    return S_OK;
}
static HRESULT WINAPI view_name(IInspectable *self,HSTRING *name)
{
    static const WCHAR value[]=L"Windows.ApplicationModel.Core.CoreApplicationView";
    return WindowsCreateString(value,ARRAYSIZE(value)-1,name);
}
static HRESULT WINAPI view_window(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    return corewindow_static_GetForCurrentThread(&corewindow_statics.ICoreWindowStatic_iface,(ICoreWindow **)out);
}
static HRESULT WINAPI view_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!token || !handler) return E_INVALIDARG;
    return typed_event_handlers_append(&view_handlers,handler,token);
}
static HRESULT WINAPI view_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&view_handlers,&token);
}
static HRESULT WINAPI view_main(IInspectable *self,BYTE *value)
{
    if (!value) return E_POINTER;
    *value=TRUE;
    return S_OK;
}
static HRESULT WINAPI view_hosted(IInspectable *self,BYTE *value)
{
    if (!value) return E_POINTER;
    *value=FALSE;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *window)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
    HRESULT (WINAPI *main)(IInspectable *,BYTE *);
    HRESULT (WINAPI *hosted)(IInspectable *,BYTE *);
} view_methods={
    {view_query,view_add,view_release,view_iids,view_name,settings_trust},
    view_window,view_register,view_revoke,view_main,view_hosted
};
static IInspectable main_view={&view_methods.base};

/* Windows 11 Windows.UI.dll exports PrivateCreateCoreWindow by ordinal.
 * Request an immersive application window in the same guest apartment. */
static HRESULT create_main_window(void)
{
    if (guest_core_window) return S_OK;
    static const IID window_iid={0x79b9d5f2,0x879e,0x4b89,{0xb7,0x98,0x79,0xe4,0x75,0x98,3,0x0c}};
    typedef HRESULT (WINAPI *create_fn)(int,const WCHAR *,int,int,UINT,UINT,DWORD,HWND,REFIID,void **);
    HMODULE ui=LoadLibraryW(L"C:\\Windows\\System32\\Windows.UI.dll");
    if (!ui) return HRESULT_FROM_WIN32(GetLastError());
    create_fn create=(void *)GetProcAddress(ui,(LPCSTR)(ULONG_PTR)1500);
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    /* A CoreWindow is a popup, so USER's overlapped-window default size
     * does not apply. Start with a centered region of the guest desktop. */
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    unsigned screen[2]={0};
    if (!GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_SNAPSHOT,screen))
        return HRESULT_FROM_WIN32(ERROR_NOT_READY);
#else
    unsigned screen[2]={1024,768};
#endif
    UINT width=screen[0]-screen[0]/4,height=screen[1]-screen[1]/4;
    return create(0,L"",(screen[0]-width)/2,(screen[1]-height)/2,width,height,0,NULL,
                  &window_iid,(void **)&guest_core_window);
}

static HRESULT WINAPI view_dispatcher(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    HRESULT hr=create_main_window();
    if (FAILED(hr)) return hr;
    if (!guest_core_window) return E_UNEXPECTED;
    /* ICoreWindow::get_Dispatcher follows AutomationHostProvider, Bounds and CustomProperties. */
    typedef HRESULT (WINAPI *get_dispatcher)(IInspectable *,IInspectable **);
    return ((get_dispatcher *)guest_core_window->lpVtbl)[9](guest_core_window,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *dispatcher)(IInspectable *,IInspectable **);
} view2_methods={
    {view_query,view_add,view_release,view_iids,view_name,settings_trust},view_dispatcher
};
static IInspectable main_view2={&view2_methods.base};
#include "core-titlebar.h"

static HRESULT WINAPI view_get_properties(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(view_property_set,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *properties)(IInspectable *,IInspectable **);
} view5_methods={
    {view_query,view_add,view_release,view_iids,view_name,settings_trust},view_get_properties
};
static IInspectable main_view5={&view5_methods.base};

/* ICoreApplicationViewInternal owns a store separate from the app's
 * public properties. The display statics use it for per-view instances. */
static HRESULT WINAPI view_get_private_properties(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(private_view_set,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *properties)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *other[6])(IInspectable *);
} internal_view_methods={
    {view_query,view_add,view_release,view_iids,view_name,settings_trust},view_get_private_properties,
    {[0 ... 5]=lifetime_reserved}
};
static IInspectable internal_view={&internal_view_methods.base};

#include "launch-activation.h"

static HRESULT WINAPI core_run(IInspectable *self,struct framework_source *source)
{
    if (!source) return E_INVALIDARG;
    if (InterlockedCompareExchange(&view_owner,GetCurrentThreadId(),0)) return (HRESULT)0x8000000e; /* E_ILLEGAL_METHOD_CALL */
    struct framework_view *view=NULL;
    HRESULT hr=source->vtbl->create(source,&view);
    if (SUCCEEDED(hr) && !view) hr=E_UNEXPECTED;
    if (SUCCEEDED(hr)) {
        hr=view->vtbl->initialize(view,&main_view);
        if (SUCCEEDED(hr)) {
            IInspectable *window=NULL;
            hr=create_main_window();
            if (SUCCEEDED(hr)) hr=view_window(&main_view,&window);
            if (SUCCEEDED(hr) && !window) hr=E_NOTIMPL;
            if (SUCCEEDED(hr)) hr=view->vtbl->set_window(view,window);
            if (window) IInspectable_Release(window);
            if (SUCCEEDED(hr)) hr=view->vtbl->load(view,NULL);
            if (SUCCEEDED(hr)) {
                InterlockedExchange(&launch_pending,1);
                hr=view->vtbl->run(view);
                InterlockedExchange(&launch_pending,0);
            }
            HRESULT cleanup=view->vtbl->uninitialize(view);
            if (SUCCEEDED(hr)) hr=cleanup;
        }
        IInspectable_Release((IInspectable *)view);
    }
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    activity_cleanup();
    power_cleanup();
    app_view_cleanup();
#endif
    settings_clear(&settings_interfaces[private_view_map]);
    settings_clear(&settings_interfaces[view_property_map]);
    titlebar_cleanup();
    release_typed_handlers(&view_handlers);
    IInspectable *old=guest_core_window;
    guest_core_window=NULL;
    if (old) IInspectable_Release(old);
    InterlockedExchange(&view_owner,0);
    return hr;
}
