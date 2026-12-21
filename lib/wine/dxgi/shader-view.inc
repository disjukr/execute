/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct shader_view {
    ID3D11ShaderResourceView iface;
    UINT refs,pins;
    struct wined3d_private_store private_store;
    ID3D11Resource *resource;
    struct browser_surface *surface;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc;
};
static struct shader_view *srv_impl(ID3D11ShaderResourceView *i) {return (struct shader_view *)i;}
static ULONG WINAPI srv_add(ID3D11ShaderResourceView *i)
{
    struct shader_view *v=srv_impl(i);
    wined3d_mutex_lock();
    UINT refs=++v->refs;
    if (refs==1) ID3D11Resource_AddRef(v->resource);
    wined3d_mutex_unlock();
    return refs;
}
static void srv_destroy(struct shader_view *v)
{
    wined3d_private_store_cleanup(&v->private_store);
    heap_free(v);
}
static HRESULT WINAPI srv_query(ID3D11ShaderResourceView *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11ShaderResourceView) &&
        !IsEqualGUID(iid,&IID_ID3D11View) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild)) return E_NOINTERFACE;
    *out=i;
    srv_add(i);
    return S_OK;
}
static ULONG WINAPI srv_release(ID3D11ShaderResourceView *i)
{
    struct shader_view *v=srv_impl(i);
    wined3d_mutex_lock();
    ULONG n=--v->refs;
    BOOL destroy=!n && !v->pins;
    ID3D11Resource *resource=v->resource;
    wined3d_mutex_unlock();
    if (destroy) srv_destroy(v);
    if (!n) ID3D11Resource_Release(resource);
    return n;
}
static void WINAPI srv_resource(ID3D11ShaderResourceView *i,ID3D11Resource **out)
{ *out=srv_impl(i)->resource; ID3D11Resource_AddRef(*out); }
static void WINAPI srv_device(ID3D11ShaderResourceView *i,ID3D11Device **out)
{ ID3D11Resource_GetDevice(srv_impl(i)->resource,out); }
static void WINAPI srv_desc(ID3D11ShaderResourceView *i,D3D11_SHADER_RESOURCE_VIEW_DESC *out)
{ *out=srv_impl(i)->desc; }
D3D_PRIVATE_METHODS(srv,ID3D11ShaderResourceView)
static const ID3D11ShaderResourceViewVtbl srv_vtbl={
    srv_query,srv_add,srv_release,srv_device,srv_GetPrivateData,srv_SetPrivateData,srv_SetPrivateDataInterface,srv_resource,srv_desc
};
#ifdef EXECUTE_ATLAS_DRAW
static void WINAPI d3d_context_GenerateMips(ID3D11DeviceContext *iface,ID3D11ShaderResourceView *view)
{
    if (!view || view->lpVtbl!=&srv_vtbl) return;
    struct shader_view *v=srv_impl(view);
    struct browser_surface *s=v->surface;
    if (v->desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE3D ||
        s->device!=d3d_context_impl(iface)->device ||
        !(s->volume_desc.MiscFlags&D3D11_RESOURCE_MISC_GENERATE_MIPS) ||
        v->desc.Texture3D.MipLevels<2 || InterlockedCompareExchange(&s->busy,2,0)) return;
    const UINT status=gfx_call((struct gfx_request){.command=GFX_GENERATE_VOLUME_MIPS,.resource=s->resource,
        .width=v->desc.Texture3D.MostDetailedMip,.height=v->desc.Texture3D.MipLevels});
    if (!status) s->uploaded=TRUE;
    InterlockedExchange(&s->busy,0);
    if (status) d3d_fixture_unsupported();
}
#endif

static HRESULT create_shader_view(struct browser_surface *s,ID3D11Resource *resource,
        D3D11_SHADER_RESOURCE_VIEW_DESC view,ID3D11ShaderResourceView **out)
{
    if (!out) return S_FALSE;
    struct shader_view *v=heap_alloc(sizeof(*v));
    if (!v) return E_OUTOFMEMORY;
    v->iface.lpVtbl=&srv_vtbl;
    v->refs=1;
    v->pins=0;
    v->resource=resource;
    v->surface=s;
    v->desc=view;
    wined3d_private_store_init(&v->private_store);
    ID3D11Resource_AddRef(resource);
    *out=&v->iface;
    return S_OK;
}
static HRESULT WINAPI d3d_device_CreateShaderResourceView(ID3D11Device *i,ID3D11Resource *resource,
        const D3D11_SHADER_RESOURCE_VIEW_DESC *desc,ID3D11ShaderResourceView **out)
{
    if (out) *out=NULL;
#ifdef EXECUTE_ATLAS_DRAW
    if (is_volume(resource)) {
        struct browser_surface *s=d3d_volume_impl((ID3D11Texture3D *)resource);
        const D3D11_TEXTURE3D_DESC *d=&s->volume_desc;
        if (s->device!=d3d_device_impl(i) || !(d->BindFlags&D3D11_BIND_SHADER_RESOURCE)) return E_INVALIDARG;
        D3D11_SHADER_RESOURCE_VIEW_DESC view=desc ? *desc : (D3D11_SHADER_RESOURCE_VIEW_DESC){
            .Format=d->Format,.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE3D,.Texture3D={0,d->MipLevels}};
        if (!view.Format) view.Format=d->Format;
        if (view.Format!=d->Format || view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE3D ||
            view.Texture3D.MostDetailedMip>=d->MipLevels) return E_INVALIDARG;
        if (view.Texture3D.MipLevels==UINT_MAX) view.Texture3D.MipLevels=d->MipLevels-view.Texture3D.MostDetailedMip;
        if (!view.Texture3D.MipLevels || view.Texture3D.MipLevels>d->MipLevels-view.Texture3D.MostDetailedMip)
            return E_INVALIDARG;
        return create_shader_view(s,resource,view,out);
    }
#endif
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl) return E_INVALIDARG;
    struct browser_surface *s=d3d_texture_impl((ID3D11Texture2D *)resource);
    if (s->device!=d3d_device_impl(i) || !(s->texture_desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)) return E_INVALIDARG;
    const UINT levels=s->texture_desc.MipLevels,layers=s->texture_desc.ArraySize;
    const BOOL cube=!!(s->texture_desc.MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE);
    D3D11_SHADER_RESOURCE_VIEW_DESC view=desc ? *desc : (D3D11_SHADER_RESOURCE_VIEW_DESC){
        .Format=s->texture_desc.Format,.ViewDimension=cube ? D3D11_SRV_DIMENSION_TEXTURECUBE :
            layers>1 ? D3D11_SRV_DIMENSION_TEXTURE2DARRAY : D3D11_SRV_DIMENSION_TEXTURE2D,
        .Texture2DArray={0,levels,0,layers}};
    if (view.Format==DXGI_FORMAT_UNKNOWN) view.Format=s->texture_desc.Format;
    DXGI_FORMAT sample_format=s->desc.Format;
    if (s->texture_desc.Format==DXGI_FORMAT_R24G8_TYPELESS) sample_format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (s->texture_desc.Format==DXGI_FORMAT_R32G8X24_TYPELESS) sample_format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    if (s->texture_desc.Format==DXGI_FORMAT_R32_TYPELESS) sample_format=DXGI_FORMAT_R32_FLOAT;
    if (view.Format!=sample_format || !levels) return E_INVALIDARG;
    if (view.Texture2D.MipLevels==UINT_MAX) view.Texture2D.MipLevels=levels;
    if (view.Texture2D.MostDetailedMip || view.Texture2D.MipLevels!=levels) return DXGI_ERROR_UNSUPPORTED;
    switch (view.ViewDimension) {
        case D3D11_SRV_DIMENSION_TEXTURE2D:
            if (layers!=1) return E_INVALIDARG;
            break;
        case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:
            if (view.Texture2DArray.ArraySize==UINT_MAX) view.Texture2DArray.ArraySize=layers;
            if (view.Texture2DArray.FirstArraySlice || view.Texture2DArray.ArraySize!=layers) return E_INVALIDARG;
            break;
        case D3D11_SRV_DIMENSION_TEXTURECUBE:
            if (!cube || layers!=6) return E_INVALIDARG;
            break;
        default: return DXGI_ERROR_UNSUPPORTED;
    }
    return create_shader_view(s,resource,view,out);
}
