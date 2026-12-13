/* ICoreApplicationView3 and ICoreApplicationViewTitleBar for a single
 * popup CoreWindow. There are no system caption buttons over the client. */
static const IID titlebar_iid={0x006d35e3,0xe1f1,0x431b,{0x95,0x08,0x29,0xb9,0x69,0x26,0xac,0x53}};
static const IID titlebar_internal_iid={0x6e470d39,0xe79f,0x453c,{0x92,0xef,0x63,0x10,0xed,0xef,0xd4,0x40}};
struct view_titlebar_object {
    IInspectable public_iface,internal_iface;
    struct weak_reference_source weak;
};
static struct view_titlebar_object *current_titlebar;
static IInspectableVtbl const *titlebar_internal_vtable(void);
static struct view_titlebar_object *titlebar_object(IInspectable *iface)
{
    if (iface->lpVtbl==titlebar_internal_vtable())
        return CONTAINING_RECORD(iface,struct view_titlebar_object,internal_iface);
    return CONTAINING_RECORD(iface,struct view_titlebar_object,public_iface);
}
static ULONG WINAPI titlebar_add(IInspectable *self)
{
    return weak_reference_strong_add_ref(&titlebar_object(self)->weak);
}
static ULONG WINAPI titlebar_release(IInspectable *self)
{
    struct view_titlebar_object *obj=titlebar_object(self);
    ULONG refs=weak_reference_strong_release(&obj->weak);
    if (!refs) free(obj);
    return refs;
}
static double titlebar_metrics[3];
static BYTE titlebar_extended;
static HRESULT WINAPI titlebar_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    struct view_titlebar_object *obj=titlebar_object(self);
    if (agile_same_guid(iid,&ui_settings_weak_source)) *out=&obj->weak.IWeakReferenceSource_iface;
    else if (agile_same_guid(iid,&titlebar_internal_iid)) *out=&obj->internal_iface;
    else if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&settings_inspectable_iid) ||
             agile_same_guid(iid,&titlebar_iid)) *out=&obj->public_iface;
    else return E_NOINTERFACE;
    titlebar_add(self);
    return S_OK;
}
static HRESULT WINAPI titlebar_ids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    if (!(*ids=CoTaskMemAlloc(sizeof(IID)))) return E_OUTOFMEMORY;
    **ids=titlebar_iid;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI titlebar_name(IInspectable *self,HSTRING *name)
{
    static const WCHAR value[]=L"Windows.ApplicationModel.Core.CoreApplicationViewTitleBar";
    return WindowsCreateString(value,ARRAYSIZE(value)-1,name);
}
static HRESULT WINAPI titlebar_get(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_extended;
    return S_OK;
}
static HRESULT WINAPI titlebar_set(IInspectable *self,BYTE value)
{
    titlebar_extended=!!value;
    return S_OK;
}
static HRESULT WINAPI titlebar_left(IInspectable *self,double *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_metrics[0];
    return S_OK;
}
static HRESULT WINAPI titlebar_right(IInspectable *self,double *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_metrics[1];
    return S_OK;
}
static HRESULT WINAPI titlebar_height(IInspectable *self,double *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_metrics[2];
    return S_OK;
}
struct view_event_methods {
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
};
static struct list host_closing=LIST_INIT(host_closing);
static HRESULT WINAPI host_closing_add(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&host_closing,handler,token);
}
static HRESULT WINAPI host_closing_remove(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&host_closing,&token);
}
static struct list title_layout=LIST_INIT(title_layout);
static HRESULT WINAPI title_layout_add(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&title_layout,handler,token);
}
static HRESULT WINAPI title_layout_remove(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&title_layout,&token);
}
static struct list title_visible=LIST_INIT(title_visible);
static HRESULT WINAPI title_visible_add(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&title_visible,handler,token);
}
static HRESULT WINAPI title_visible_remove(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&title_visible,&token);
}
/* XAML Window.SetTitleBar supplies the drag visual through the cloaked
 * ICoreApplicationViewTitleBarInternal interface. The view owns it until
 * replacement or teardown, including reentrant Release calls. */
static IUnknown *titlebar_visual;
static INT32 titlebar_overlay;
static HWND titlebar_input;
static HRESULT WINAPI titlebar_set_visual(IInspectable *self,IUnknown *visual)
{
    if (visual) IUnknown_AddRef(visual);
    IUnknown *old=titlebar_visual;
    titlebar_visual=visual;
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT WINAPI titlebar_has_visual(IInspectable *self,BOOL *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_visual!=NULL;
    return S_OK;
}
static HRESULT WINAPI titlebar_input_window(IInspectable *self,HWND window)
{
    titlebar_input=window;
    return S_OK;
}
static HRESULT WINAPI titlebar_get_overlay(IInspectable *self,INT32 *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_overlay;
    return S_OK;
}
static HRESULT WINAPI titlebar_set_overlay(IInspectable *self,INT32 value)
{
    titlebar_overlay=value;
    return S_OK;
}
static BYTE titlebar_visible;
static HRESULT WINAPI titlebar_visibility_changed(IInspectable *self,BOOL visible)
{
    if (titlebar_visible!=!!visible) {
        titlebar_visible=!!visible;
        if (current_titlebar) typed_event_handlers_notify(&title_visible,&current_titlebar->public_iface,NULL);
    }
    return S_OK;
}
static HRESULT WINAPI titlebar_get_visible(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=titlebar_visible;
    return S_OK;
}
static HRESULT WINAPI titlebar_layout_changed(IInspectable *self,double left,double right,double height)
{
    if (titlebar_metrics[0]!=left || titlebar_metrics[1]!=right || titlebar_metrics[2]!=height) {
        titlebar_metrics[0]=left;
        titlebar_metrics[1]=right;
        titlebar_metrics[2]=height;
        if (current_titlebar) typed_event_handlers_notify(&title_layout,&current_titlebar->public_iface,NULL);
    }
    return S_OK;
}
static HRESULT WINAPI titlebar_persisted(IInspectable *self,BOOL value)
{
    return E_NOTIMPL;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *visibility)(IInspectable *,BOOL);
    HRESULT (WINAPI *layout)(IInspectable *,double,double,double);
    HRESULT (WINAPI *input)(IInspectable *,HWND);
    HRESULT (WINAPI *set_visual)(IInspectable *,IUnknown *);
    HRESULT (WINAPI *has_visual)(IInspectable *,BOOL *);
    HRESULT (WINAPI *persisted)(IInspectable *,BOOL);
    HRESULT (WINAPI *get_overlay)(IInspectable *,INT32 *);
    HRESULT (WINAPI *set_overlay)(IInspectable *,INT32);
} titlebar_internal_methods={
    {titlebar_query,titlebar_add,titlebar_release,titlebar_ids,titlebar_name,settings_trust},
    titlebar_visibility_changed,titlebar_layout_changed,titlebar_input_window,titlebar_set_visual,
    titlebar_has_visual,titlebar_persisted,titlebar_get_overlay,titlebar_set_overlay
};
static IInspectableVtbl const *titlebar_internal_vtable(void) { return &titlebar_internal_methods.base; }
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *set)(IInspectable *,BYTE);
    HRESULT (WINAPI *get)(IInspectable *,BYTE *);
    HRESULT (WINAPI *left)(IInspectable *,double *);
    HRESULT (WINAPI *right)(IInspectable *,double *);
    HRESULT (WINAPI *height)(IInspectable *,double *);
    struct view_event_methods layout;
    HRESULT (WINAPI *visible)(IInspectable *,BYTE *);
    struct view_event_methods visibility;
} titlebar_methods={
    {titlebar_query,titlebar_add,titlebar_release,titlebar_ids,titlebar_name,settings_trust},
    titlebar_set,titlebar_get,titlebar_left,titlebar_right,titlebar_height,
    {title_layout_add,title_layout_remove},titlebar_get_visible,{title_visible_add,title_visible_remove}
};
static HRESULT WINAPI view_titlebar(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    if (!current_titlebar) {
        struct view_titlebar_object *obj=calloc(1,sizeof(*obj));
        if (!obj) return E_OUTOFMEMORY;
        obj->public_iface.lpVtbl=&titlebar_methods.base;
        obj->internal_iface.lpVtbl=&titlebar_internal_methods.base;
        HRESULT hr=weak_reference_source_init(&obj->weak,(IUnknown *)&obj->public_iface);
        if (FAILED(hr)) { free(obj); return hr; }
        current_titlebar=obj;
    }
    *out=&current_titlebar->public_iface;
    titlebar_add(*out);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *component)(IInspectable *,BYTE *);
    HRESULT (WINAPI *titlebar)(IInspectable *,IInspectable **);
    struct view_event_methods closing;
} view3_methods={
    {view_query,view_add,view_release,view_iids,view_name,settings_trust},
    view_hosted,view_titlebar,{host_closing_add,host_closing_remove}
};
static IInspectable main_view3={&view3_methods.base};
static void titlebar_cleanup(void)
{
    release_typed_handlers(&title_layout);
    release_typed_handlers(&title_visible);
    release_typed_handlers(&host_closing);
    titlebar_set_visual(NULL,NULL);
    titlebar_extended=titlebar_visible=FALSE;
    titlebar_metrics[0]=titlebar_metrics[1]=titlebar_metrics[2]=0;
    titlebar_overlay=0;
    titlebar_input=NULL;
    if (current_titlebar) {
        titlebar_release(&current_titlebar->public_iface);
        current_titlebar=NULL;
    }
}
