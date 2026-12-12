/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* FrameworkUdk obtains an InputSite from an existing guest input sink,
 * then asks the result for its IUnknown identity. */
static const WCHAR input_site_name[]=L"Windows.UI.Internal.Input.InputSite";
static const IID input_site_statics_iid={0x73f80911,0x7a51,0x5b0f,{0x90,0x6b,0xf6,0x40,0x2e,0xa6,0xc3,0xcb}};
static const IID input_site_iid={0xcfb32fa7,0x5399,0x5f3d,{0x82,0xba,0x96,0x41,0xf1,0x06,0xff,0xcd}};
static const WCHAR input_config_name[]=L"Windows.UI.Internal.Input.ActivationConfigurationInputObject";
static const IID input_config_statics_iid={0x4c8421ca,0x3863,0x5236,{0xb0,0x9a,0x75,0x7c,0xf6,0x8c,0x5f,0xa5}};
static const IID input_sink_iid={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
static IInspectable input_site_factory,input_config_factory;
struct guest_input_site {
    IInspectable iface;
    LONG refs;
    IUnknown *sink;
    HWND hwnd;
    IInspectable config;
    LONG properties[2];
};

static BOOL input_is_factory(IInspectable *self)
{
    return self==&input_site_factory || self==&input_config_factory;
}
static const IInspectableVtbl input_site_vt;
static struct guest_input_site *input_site_owner(IInspectable *self)
{
    return self->lpVtbl==&input_site_vt ? (struct guest_input_site *)self :
        CONTAINING_RECORD(self,struct guest_input_site,config);
}

static ULONG WINAPI input_site_add(IInspectable *self)
{
    if (input_is_factory(self)) return 2;
    return InterlockedIncrement(&input_site_owner(self)->refs);
}
static ULONG WINAPI input_site_release(IInspectable *self)
{
    if (input_is_factory(self)) return 1;
    struct guest_input_site *site=input_site_owner(self);
    ULONG refs=InterlockedDecrement(&site->refs);
    if (!refs) {
        if (site->sink) IUnknown_Release(site->sink);
        string_free(site);
    }
    return refs;
}
static HRESULT WINAPI input_site_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    BOOL supported=agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable);
    if (input_is_factory(self))
        supported|=agile_same_guid(iid,&agile_marker) ||
            agile_same_guid(iid,self==&input_site_factory ? &input_site_statics_iid : &input_config_statics_iid);
    else if (self->lpVtbl==&input_site_vt) supported|=agile_same_guid(iid,&input_site_iid);
    if (!supported) return E_NOINTERFACE;
    *out=self;
    input_site_add(self);
    return S_OK;
}
static HRESULT WINAPI input_site_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    if (input_is_factory(self)) return dragdrop_copy_iids(self==&input_site_factory ?
        &input_site_statics_iid : &input_config_statics_iid,1,count,ids);
    if (self->lpVtbl==&input_site_vt) return dragdrop_copy_iids(&input_site_iid,1,count,ids);
    *count=0;
    *ids=NULL;
    return S_OK;
}
static HRESULT WINAPI input_site_class(IInspectable *self,HSTRING *name)
{
    if (self==&input_site_factory || self->lpVtbl==&input_site_vt)
        return WindowsCreateString(input_site_name,ARRAYSIZE(input_site_name)-1,name);
    return WindowsCreateString(input_config_name,ARRAYSIZE(input_config_name)-1,name);
}
#define INPUT_SITE_BASE {input_site_query,input_site_add,input_site_release,input_site_iids,input_site_class,compositor_trust}
static const IInspectableVtbl input_site_vt=INPUT_SITE_BASE;
/* FrameworkUdk forwards two pairs of 32-bit activation properties.
 * Each site owns its own configuration and both interfaces share its lifetime. */
static HRESULT input_config_read(IInspectable *self,unsigned index,LONG *out)
{
    if (!out) return E_POINTER;
    *out=InterlockedCompareExchange(&input_site_owner(self)->properties[index],0,0);
    return S_OK;
}
static HRESULT WINAPI config_get_first(IInspectable *self,LONG *out) { return input_config_read(self,0,out); }
static HRESULT WINAPI config_get_second(IInspectable *self,LONG *out) { return input_config_read(self,1,out); }
static HRESULT WINAPI config_put_first(IInspectable *self,LONG value)
{
    InterlockedExchange(&input_site_owner(self)->properties[0],value);
    return S_OK;
}
static HRESULT WINAPI config_put_second(IInspectable *self,LONG value)
{
    InterlockedExchange(&input_site_owner(self)->properties[1],value);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_first)(IInspectable *,LONG *);
    HRESULT (WINAPI *put_first)(IInspectable *,LONG);
    HRESULT (WINAPI *get_second)(IInspectable *,LONG *);
    HRESULT (WINAPI *put_second)(IInspectable *,LONG);
} input_config_vt={INPUT_SITE_BASE,config_get_first,config_put_first,config_get_second,config_put_second};
static HRESULT WINAPI input_config_for_site(IInspectable *self,IInspectable *site,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!site || site->lpVtbl!=&input_site_vt) return E_INVALIDARG;
    *out=&input_site_owner(site)->config;
    input_site_add(site);
    return S_OK;
}
static HRESULT input_site_create(HWND hwnd,IUnknown *retained,IInspectable **out)
{
    struct guest_input_site *site=string_alloc(sizeof(*site));
    if (!site) { if (retained) IUnknown_Release(retained); return E_OUTOFMEMORY; }
    site->iface.lpVtbl=&input_site_vt;
    site->config.lpVtbl=&input_config_vt.base;
    site->properties[0]=site->properties[1]=0;
    site->refs=1;
    site->hwnd=hwnd;
    site->sink=retained;
    *out=&site->iface;
    return S_OK;
}
static HRESULT WINAPI input_site_for_sink(IInspectable *self,IUnknown *sink,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!sink) return E_INVALIDARG;
    IUnknown *retained=NULL;
    HRESULT hr=IUnknown_QueryInterface(sink,&input_sink_iid,(void **)&retained);
    if (FAILED(hr)) return hr;
    return input_site_create(NULL,retained,out);
}
static HRESULT WINAPI input_site_for_hwnd(IInspectable *self,HWND hwnd,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!GuiRequest(hwnd,GUI_IS_WINDOW,0,NULL)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    return input_site_create(hwnd,NULL,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *for_sink)(IInspectable *,IUnknown *,IInspectable **);
    HRESULT (WINAPI *for_hwnd)(IInspectable *,HWND,IInspectable **);
} input_site_factory_vt={INPUT_SITE_BASE,input_site_for_sink,input_site_for_hwnd};
static IInspectable input_site_factory={&input_site_factory_vt.base};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,IInspectable *,IInspectable **);
} input_config_factory_vt={INPUT_SITE_BASE,input_config_for_site};
static IInspectable input_config_factory={&input_config_factory_vt.base};
#undef INPUT_SITE_BASE
