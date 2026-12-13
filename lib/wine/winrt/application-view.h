/* Windows.UI.ViewManagement.IApplicationViewStatics. The guest desktop
 * has no immersive shell to negotiate snapped/filled layouts. */
static const WCHAR app_view_name[]=L"Windows.UI.ViewManagement.ApplicationView";
static const IID app_view_iid={0x010a6306,0xc433,0x44e5,{0xa9,0xf2,0xbd,0x84,0xd4,0x03,0x0a,0x95}};
static const IID app_view_statics2_iid={0xaf338ae5,0xcf64,0x423c,{0x85,0xe5,0xf3,0xe7,0x24,0x48,0xfb,0x23}};
static const IID app_view_interop_iid={0xc446fb5d,0x4793,0x4896,{0xa8,0xe2,0xbe,0x57,0xa8,0xbb,0x0f,0x50}};
static const IID app_view_interfaces[]={
    {0xd222d519,0x4361,0x451e,{0x96,0xc4,0x60,0xf4,0xf9,0x74,0x2d,0xb0}},
    {0xe876b196,0xa545,0x40dc,{0xb5,0x94,0x45,0x0c,0xba,0x68,0xcc,0x00}},
    {0x903c9ce5,0x793a,0x4fdf,{0xa2,0xb2,0xaf,0x1a,0xc2,0x1e,0x31,0x08}},
    {0x15e5cbec,0x9e0f,0x46b5,{0xbc,0x3f,0x9b,0xf6,0x53,0xe7,0x4b,0x5e}}
};
static IInspectable app_view_statics,app_view_statics2,app_view_interop,app_view,app_view2,app_view3,app_view4;
static BOOL app_view_is_instance(IInspectable *self) { return self==&app_view || self==&app_view2 || self==&app_view3 || self==&app_view4; }
static HRESULT WINAPI app_view_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    BOOL instance=app_view_is_instance(self);
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker)) *out=instance ? &app_view : &app_view_statics;
    else if (instance && agile_same_guid(iid,&app_view_interfaces[0])) *out=&app_view;
    else if (instance && agile_same_guid(iid,&app_view_interfaces[1])) *out=&app_view2;
    else if (instance && agile_same_guid(iid,&app_view_interfaces[2])) *out=&app_view3;
    else if (instance && agile_same_guid(iid,&app_view_interfaces[3])) *out=&app_view4;
    else if (!instance && agile_same_guid(iid,&app_view_iid)) *out=&app_view_statics;
    else if (!instance && agile_same_guid(iid,&app_view_statics2_iid)) *out=&app_view_statics2;
    else if (!instance && agile_same_guid(iid,&app_view_interop_iid)) *out=&app_view_interop;
    else return E_NOINTERFACE;
    IInspectable_AddRef(self);
    return S_OK;
}
static ULONG WINAPI app_view_add(IInspectable *self) { return 2; }
static ULONG WINAPI app_view_release(IInspectable *self) { return 1; }
static HRESULT WINAPI app_view_ids(IInspectable *self,ULONG *count,IID **ids)
{
    const IID statics[]={app_view_iid,app_view_statics2_iid,app_view_interop_iid};
    return dragdrop_copy_iids(app_view_is_instance(self) ? app_view_interfaces : statics,
                              app_view_is_instance(self) ? ARRAYSIZE(app_view_interfaces) : ARRAYSIZE(statics),count,ids);
}
static HRESULT WINAPI app_view_class(IInspectable *self,HSTRING *name)
{
    return WindowsCreateString(app_view_name,ARRAYSIZE(app_view_name)-1,name);
}
static HRESULT WINAPI app_view_bounds(IInspectable *self,Rect *out)
{
    if (!out) return E_POINTER;
    IInspectable *window=NULL;
    HRESULT hr=view_window(&main_view,&window);
    if (FAILED(hr)) return hr;
    if (!window) return E_UNEXPECTED;
    typedef HRESULT (WINAPI *get_bounds)(IInspectable *,Rect *);
    hr=((get_bounds *)window->lpVtbl)[7](window,out);
    IInspectable_Release(window);
    /* Popup CoreWindows occupy the full client area, with no system insets. */
    if (SUCCEEDED(hr)) out->X=out->Y=0;
    return hr;
}
static HRESULT WINAPI app_view_state(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    Rect bounds;
    HRESULT hr=app_view_bounds(self,&bounds);
    if (SUCCEEDED(hr)) *out=bounds.Width>=bounds.Height ? 0 : 3;
    return hr;
}
static HRESULT WINAPI app_view_unsnap(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=TRUE;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *state)(IInspectable *,INT *);
    HRESULT (WINAPI *unsnap)(IInspectable *,BYTE *);
} app_view_methods={
    {app_view_query,app_view_add,app_view_release,app_view_ids,app_view_class,settings_trust},
    app_view_state,app_view_unsnap
};
static IInspectable app_view_statics={&app_view_methods.base};

#define APP_VIEW_BASE {app_view_query,app_view_add,app_view_release,app_view_ids,app_view_class,settings_trust}
static LONG terminate_on_close=1;
static HRESULT WINAPI app_view_current(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId() || !guest_core_window)
        return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return app_view_query(&app_view,&app_view_interfaces[0],(void **)out);
}
static HRESULT WINAPI app_view_terminate(IInspectable *self,BYTE *value)
{
    if (!value) return E_POINTER;
    *value=InterlockedCompareExchange(&terminate_on_close,0,0);
    return S_OK;
}
static HRESULT WINAPI app_view_set_terminate(IInspectable *self,BYTE value)
{
    InterlockedExchange(&terminate_on_close,!!value);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *current)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *get)(IInspectable *,BYTE *);
    HRESULT (WINAPI *set)(IInspectable *,BYTE);
} app_view2_statics_methods={APP_VIEW_BASE,app_view_current,app_view_terminate,app_view_set_terminate};
static IInspectable app_view_statics2={&app_view2_statics_methods.base};

static HRESULT WINAPI app_view_orientation(IInspectable *self,INT *out)
{
    HRESULT hr=app_view_state(self,out);
    if (SUCCEEDED(hr)) *out=(*out==3);
    return hr;
}
static HRESULT WINAPI app_view_false(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=FALSE;
    return S_OK;
}
static HRESULT WINAPI app_view_capture(IInspectable *self,BYTE value) { return value ? S_OK : E_NOTIMPL; }
static HSTRING app_view_title;
static HRESULT WINAPI app_view_set_title(IInspectable *self,HSTRING value)
{
    HWND hwnd;
    HRESULT hr=guest_main_hwnd(&hwnd);
    if (FAILED(hr)) return hr;
    typedef BOOL (WINAPI *set_text_fn)(HWND,const WCHAR *);
    set_text_fn set=(set_text_fn)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetWindowTextW");
    if (!set) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    HSTRING copy=NULL;
    hr=WindowsDuplicateString(value,&copy);
    if (FAILED(hr)) return hr;
    if (!set(hwnd,WindowsGetStringRawBuffer(copy,NULL))) {
        WindowsDeleteString(copy);
        return E_FAIL;
    }
    WindowsDeleteString(app_view_title);
    app_view_title=copy;
    return S_OK;
}
static HRESULT WINAPI app_view_get_title(IInspectable *self,HSTRING *out)
{
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    return WindowsDuplicateString(app_view_title,out);
}
static HRESULT WINAPI app_view_id(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=1;
    return S_OK;
}
static HRESULT WINAPI app_view_id_for_window(IInspectable *self,IInspectable *window,INT *out)
{
    if (!out) return E_POINTER;
    *out=0;
    if (!window || !guest_core_window) return E_INVALIDARG;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    IUnknown *given=NULL,*current=NULL;
    HRESULT hr=IInspectable_QueryInterface(window,&agile_unknown,(void **)&given);
    if (FAILED(hr)) return hr;
    hr=IInspectable_QueryInterface(guest_core_window,&agile_unknown,(void **)&current);
    if (SUCCEEDED(hr)) {
        hr=given==current ? app_view_id(&app_view,out) : E_INVALIDARG;
        IUnknown_Release(current);
    }
    IUnknown_Release(given);
    return hr;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *id_for_window)(IInspectable *,IInspectable *,INT *);
} app_view_interop_methods={APP_VIEW_BASE,app_view_id_for_window};
static IInspectable app_view_interop={&app_view_interop_methods.base};

static struct list consolidated_handlers=LIST_INIT(consolidated_handlers);
static HRESULT WINAPI app_view_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&consolidated_handlers,handler,token);
}
static HRESULT WINAPI app_view_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&consolidated_handlers,&token);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *orientation)(IInspectable *,INT *);
    HRESULT (WINAPI *flags[5])(IInspectable *,BYTE *);
    HRESULT (WINAPI *set_capture)(IInspectable *,BYTE);
    HRESULT (WINAPI *set_title)(IInspectable *,HSTRING);
    HRESULT (WINAPI *title)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *id)(IInspectable *,INT *);
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
} app_view_instance_methods={
    APP_VIEW_BASE,app_view_orientation,
    {app_view_false,app_view_false,app_view_false,app_view_false,app_view_unsnap},
    app_view_capture,app_view_set_title,app_view_get_title,app_view_id,app_view_register,app_view_revoke
};
static IInspectable app_view={&app_view_instance_methods.base};
static BYTE app_view_suppressed;
static INT app_view_mode;
static struct list bounds_handlers=LIST_INIT(bounds_handlers);
static HRESULT WINAPI app_view_get_suppressed(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=app_view_suppressed;
    return S_OK;
}
static HRESULT WINAPI app_view_set_suppressed(IInspectable *self,BYTE value)
{
    app_view_suppressed=!!value;
    return S_OK;
}
static HRESULT WINAPI app_view_bounds_add(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&bounds_handlers,handler,token);
}
static HRESULT WINAPI app_view_bounds_remove(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&bounds_handlers,&token);
}
static HRESULT WINAPI app_view_set_mode(IInspectable *self,INT mode,BYTE *success)
{
    if (!success) return E_POINTER;
    *success=FALSE;
    if (mode!=0 && mode!=1) return E_INVALIDARG;
    app_view_mode=mode;
    *success=TRUE;
    return S_OK;
}
static HRESULT WINAPI app_view_get_mode(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=app_view_mode;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_suppressed)(IInspectable *,BYTE *);
    HRESULT (WINAPI *set_suppressed)(IInspectable *,BYTE);
    HRESULT (WINAPI *bounds)(IInspectable *,Rect *);
    struct view_event_methods changed;
    HRESULT (WINAPI *set_mode)(IInspectable *,INT,BYTE *);
    HRESULT (WINAPI *get_mode)(IInspectable *,INT *);
} app_view2_methods={
    APP_VIEW_BASE,app_view_get_suppressed,app_view_set_suppressed,app_view_bounds,
    {app_view_bounds_add,app_view_bounds_remove},app_view_set_mode,app_view_get_mode
};
static IInspectable app_view2={&app_view2_methods.base};
static Size app_view_min;
static HRESULT WINAPI app_view_minimum(IInspectable *self,Size size)
{
    if (!(size.Width>=0 && size.Height>=0 && size.Width<32768 && size.Height<32768))
        return E_INVALIDARG;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    app_view_min=size;
    return S_OK;
}
static HRESULT WINAPI app_view_resize(IInspectable *self,Size size,BYTE *success)
{
    if (!success) return E_POINTER;
    *success=FALSE;
    HWND hwnd;
    HRESULT hr=guest_main_hwnd(&hwnd);
    if (FAILED(hr)) return hr;
    if (!(size.Width>0 && size.Height>0 && size.Width<32768 && size.Height<32768)) return E_INVALIDARG;
    if (size.Width<app_view_min.Width || size.Height<app_view_min.Height) return S_OK;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    typedef UINT (WINAPI *get_dpi_fn)(HWND);
    typedef BOOL (WINAPI *set_pos_fn)(HWND,HWND,INT,INT,INT,INT,UINT);
    get_dpi_fn dpi=(get_dpi_fn)GetProcAddress(user,"GetDpiForWindow");
    set_pos_fn resize=(set_pos_fn)GetProcAddress(user,"SetWindowPos");
    if (!dpi || !resize) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    float scale=dpi(hwnd)/96.f;
    if (!(scale>0)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    Rect before,after;
    BOOL tracked=!list_empty(&bounds_handlers) && SUCCEEDED(app_view_bounds(self,&before));
    *success=!!resize(hwnd,NULL,0,0,(int)(size.Width*scale+.5f),(int)(size.Height*scale+.5f),
                      SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
    if (*success && tracked && SUCCEEDED(app_view_bounds(self,&after)) &&
        (before.Width!=after.Width || before.Height!=after.Height))
        typed_event_handlers_notify(&bounds_handlers,&app_view,NULL);
    return S_OK;
}
static HRESULT WINAPI app_view_overlay(IInspectable *self,INT mode) { return E_NOTIMPL; }
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *titlebar)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *overlay)(IInspectable *,INT *);
    HRESULT (WINAPI *set_overlay)(IInspectable *,INT);
    HRESULT (WINAPI *full)(IInspectable *,BYTE *);
    HRESULT (WINAPI *enter)(IInspectable *,BYTE *);
    HRESULT (WINAPI *exit)(IInspectable *);
    HRESULT (WINAPI *show)(IInspectable *);
    HRESULT (WINAPI *resize)(IInspectable *,Size,BYTE *);
    HRESULT (WINAPI *minimum)(IInspectable *,Size);
} app_view3_methods={
    APP_VIEW_BASE,launch_absent,launch_zero,app_view_overlay,app_view_false,app_view_false,
    lifetime_reserved,lifetime_reserved,app_view_resize,app_view_minimum
};
static IInspectable app_view3={&app_view3_methods.base};

/* The browser window is a normal view. CompactOverlay requires shell
 * support for a persistent floating window above other applications. */
static HRESULT WINAPI app_view_supports_mode(IInspectable *self,INT mode,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=mode==0;
    return S_OK;
}

static HRESULT WINAPI app_view_async_unavailable(IInspectable *self,IInspectable **operation)
{
    if (!operation) return E_POINTER;
    *operation=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI app_view_enter_mode(IInspectable *self,INT mode,IInspectable **operation)
{
    return app_view_async_unavailable(self,operation);
}

static HRESULT WINAPI app_view_enter_preferences(IInspectable *self,INT mode,IInspectable *preferences,
                                                  IInspectable **operation)
{
    return app_view_enter_mode(self,mode,operation);
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *mode)(IInspectable *,INT *);
    HRESULT (WINAPI *supports)(IInspectable *,INT,BYTE *);
    HRESULT (WINAPI *enter)(IInspectable *,INT,IInspectable **);
    HRESULT (WINAPI *enter_preferences)(IInspectable *,INT,IInspectable *,IInspectable **);
    HRESULT (WINAPI *consolidate)(IInspectable *,IInspectable **);
} app_view4_methods={
    APP_VIEW_BASE,launch_zero,app_view_supports_mode,app_view_enter_mode,app_view_enter_preferences,app_view_async_unavailable
};
static IInspectable app_view4={&app_view4_methods.base};
#undef APP_VIEW_BASE

static void app_view_cleanup(void)
{
    release_typed_handlers(&consolidated_handlers);
    release_typed_handlers(&bounds_handlers);
    app_view_mode=0;
    app_view_suppressed=FALSE;
    WindowsDeleteString(app_view_title);
    app_view_title=NULL;
    app_view_min=(Size){0};
}
