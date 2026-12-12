/* D3D11 renders into a dedicated dirty rectangle. Only the staging copy is
 * CPU-readable, so the update texture stays usable as a render target. */
static HRESULT allocate_update(software_surface *s,RECT r)
{
    const D3D11_TEXTURE2D_DESC desc={.Width=r.right-r.left,.Height=r.bottom-r.top,
        .MipLevels=1,.ArraySize=1,.Format=s->rgba ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={1,0},
        .BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture2D *texture;
    HRESULT hr=ID3D11Device_CreateTexture2D(s->renderer,&desc,NULL,&texture);
    if (FAILED(hr)) return hr;
    hr=ID3D11Texture2D_QueryInterface(texture,&IID_IDXGISurface,(void **)&s->update);
    ID3D11Texture2D_Release(texture);
    return hr;
}

static HRESULT read_update(software_surface *s)
{
    ID3D11Texture2D *src,*copy;
    HRESULT hr=IDXGISurface_QueryInterface(s->update,&IID_ID3D11Texture2D,(void **)&src);
    if (FAILED(hr)) return hr;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(src,&desc);
    desc.BindFlags=0;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    hr=ID3D11Device_CreateTexture2D(s->renderer,&desc,NULL,&copy);
    if (SUCCEEDED(hr)) {
        ID3D11DeviceContext *ctx;
        ID3D11Device_GetImmediateContext(s->renderer,&ctx);
        ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)copy,(ID3D11Resource *)src);
        D3D11_MAPPED_SUBRESOURCE map;
        hr=ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)copy,0,D3D11_MAP_READ,0,&map);
        if (SUCCEEDED(hr)) {
            copy_pixels(s,map.pData,map.RowPitch);
            ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)copy,0);
        }
        ID3D11DeviceContext_Release(ctx);
        ID3D11Texture2D_Release(copy);
    }
    ID3D11Texture2D_Release(src);
    return hr;
}

typedef struct surface_factory {
    vtbl vt;
    ULONG refs;
    device *dev;
    ID3D11Device *renderer;
} surface_factory;

static ULONG WINAPI factory_retain(surface_factory *f) { return ++f->refs; }
static ULONG WINAPI factory_release(surface_factory *f)
{
    ULONG refs=--f->refs;
    if (!refs) {
        ID3D11Device_Release(f->renderer);
        drop(f->dev);
        dispose(f);
    }
    return refs;
}
static HRESULT WINAPI factory_query(surface_factory *f,REFIID iid,void **out)
{
    static const IID factory_iid={0xe334bc12,0x3937,0x4e02,{0x85,0xeb,0xfc,0xf4,0xeb,0x30,0xd2,0xc8}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&factory_iid)) return E_NOINTERFACE;
    *out=f;
    factory_retain(f);
    return S_OK;
}
static HRESULT WINAPI create_raster_surface(surface_factory *,UINT,UINT,unsigned,unsigned,void **);
static HRESULT WINAPI no_virtual_surface(surface_factory *f,UINT w,UINT h,unsigned format,unsigned alpha,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static const void *const factory_vt[]={
    factory_query,factory_retain,factory_release,create_raster_surface,no_virtual_surface
};
static HRESULT WINAPI create_factory(device_iface *iface,IUnknown *renderer,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!renderer) return E_INVALIDARG;
    ID3D11Device *d3d;
    HRESULT hr=IUnknown_QueryInterface(renderer,&IID_ID3D11Device,(void **)&d3d);
    if (FAILED(hr)) return hr;
    surface_factory *f=allocate(sizeof(*f));
    if (!f) {
        ID3D11Device_Release(d3d);
        return E_OUTOFMEMORY;
    }
    f->vt=factory_vt;
    f->refs=1;
    f->dev=iface->owner;
    retain(f->dev);
    f->renderer=d3d;
    *out=f;
    return S_OK;
}
