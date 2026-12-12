/* Windows.UI.ViewManagement.IApplicationViewStatics. The guest desktop
 * has no immersive shell to negotiate snapped/filled layouts. */
static const WCHAR app_view_name[]=L"Windows.UI.ViewManagement.ApplicationView";
static const IID app_view_iid={0x010a6306,0xc433,0x44e5,{0xa9,0xf2,0xbd,0x84,0xd4,0x03,0x0a,0x95}};
static HRESULT WINAPI app_view_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&app_view_iid)) return E_NOINTERFACE;
    *out=self;
    IInspectable_AddRef(self);
    return S_OK;
}
static ULONG WINAPI app_view_add(IInspectable *self) { return 2; }
static ULONG WINAPI app_view_release(IInspectable *self) { return 1; }
static HRESULT WINAPI app_view_ids(IInspectable *self,ULONG *count,IID **ids)
{
    return dragdrop_copy_iids(&app_view_iid,1,count,ids);
}
static HRESULT WINAPI app_view_class(IInspectable *self,HSTRING *name)
{
    return WindowsCreateString(app_view_name,ARRAYSIZE(app_view_name)-1,name);
}
static HRESULT WINAPI app_view_state(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    IInspectable *window=NULL;
    HRESULT hr=view_window(&main_view,&window);
    if (FAILED(hr)) return hr;
    if (!window) return E_UNEXPECTED;
    struct view_rect { float x,y,width,height; } bounds;
    typedef HRESULT (WINAPI *get_bounds)(IInspectable *,struct view_rect *);
    hr=((get_bounds *)window->lpVtbl)[7](window,&bounds);
    IInspectable_Release(window);
    if (SUCCEEDED(hr)) *out=bounds.width>=bounds.height ? 0 : 3;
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
