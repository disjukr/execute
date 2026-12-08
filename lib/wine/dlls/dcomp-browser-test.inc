/* Opt-in same-browser DXGI renderer only. No default or native forwarding. */
__declspec(dllimport) BOOL WINAPI ExecuteDxgiAttestDevice(IUnknown *,IDXGIDevice *);
__declspec(dllimport) HRESULT WINAPI ExecuteDxgiFreezeSurfaceWithAlpha(IDXGIDevice *,IDXGISurface *,BOOL,UINT *);
__declspec(dllimport) void WINAPI ExecuteDxgiDropSnapshot(UINT);

#define BROWSER_IN_DRAW ((HRESULT)0x88980801)
#define BROWSER_NOT_IN_DRAW ((HRESULT)0x88980802)
static const IID browser_surface_iid={0xbb8a4953,0x2c99,0x4f5a,{0x96,0xf5,0x48,0x19,2,0x7f,0xa3,0xac}};
static HRESULT WINAPI no_surface(device_iface *,UINT,UINT,unsigned,unsigned,void **);
static const void *const browser_raster_vt[];
struct browser_raster {
    vtbl vt;
    ULONG refs;
    device *dev;
    UINT width,height,snapshot;
    BOOL opaque;
    IDXGISurface *update;
};
static ULONG WINAPI browser_raster_retain(browser_raster *s) { return ++s->refs; }
static void close_browser_update(browser_raster *s)
{
    s->dev->browser_drawing=NULL;
    IDXGISurface_Release(s->update);
    s->update=NULL;
}
static ULONG WINAPI browser_raster_release(browser_raster *s)
{
    ULONG refs=--s->refs;
    if (!refs)
    {
        if(s->update) close_browser_update(s);
        ExecuteDxgiDropSnapshot(s->snapshot);
        drop(s->dev);
        dispose(s);
    }
    return refs;
}
static HRESULT WINAPI browser_raster_query(browser_raster *s,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&browser_surface_iid)) return E_NOINTERFACE;
    *out=s;
    browser_raster_retain(s);
    return S_OK;
}
static HRESULT WINAPI browser_raster_begin(browser_raster *s,const RECT *rect,REFIID iid,void **out,POINT *offset)
{
    if (!out || !offset) return E_POINTER;
    *out=NULL;
    const BOOL dxgi=same_iid(iid,&IID_IDXGISurface);
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    const BOOL typed=same_iid(iid,&IID_ID3D11Texture2D);
#else
    const BOOL typed=FALSE;
#endif
    if (!dxgi && !typed) return E_NOINTERFACE;
    if (s->dev->browser_drawing) return BROWSER_IN_DRAW;
    if (rect && (rect->left<0 || rect->top<0 || rect->right<=rect->left || rect->bottom<=rect->top ||
                (UINT)rect->right>s->width || (UINT)rect->bottom>s->height)) return E_INVALIDARG;
    if (rect && (rect->left || rect->top || (UINT)rect->right!=s->width || (UINT)rect->bottom!=s->height))
        return E_NOTIMPL; // Dirty/atlas regions need a retained GPU subregion copy.
    const DXGI_SURFACE_DESC desc={s->width,s->height,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0}};
    HRESULT hr;
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    if (typed)
    {
        ID3D11Device *gpu;
        if (FAILED(hr=IDXGIDevice_QueryInterface(s->dev->renderer,&IID_ID3D11Device,(void **)&gpu)))
            return hr;
#ifdef EXECUTE_TEST_DCOMP_D3D11_RTV
        const UINT bind=D3D11_BIND_RENDER_TARGET;
#else
        const UINT bind=0;
#endif
        const D3D11_TEXTURE2D_DESC texture_desc={s->width,s->height,1,1,desc.Format,{1,0},D3D11_USAGE_DEFAULT,bind,0,0};
        ID3D11Texture2D *texture;
        hr=ID3D11Device_CreateTexture2D(gpu,&texture_desc,NULL,&texture);
        ID3D11Device_Release(gpu);
        if (FAILED(hr)) return hr;
        hr=ID3D11Texture2D_QueryInterface(texture,&IID_IDXGISurface,(void **)&s->update);
        if (FAILED(hr)) { ID3D11Texture2D_Release(texture); return hr; }
        *out=texture;
    }
    else
#endif
    {
        hr=IDXGIDevice_CreateSurface(s->dev->renderer,&desc,1,DXGI_CPU_ACCESS_DYNAMIC,NULL,&s->update);
        if (FAILED(hr)) return hr;
        IDXGISurface_AddRef(s->update);
        *out=s->update;
    }
    s->dev->browser_drawing=s;
    *offset=(POINT){0,0};
    return S_OK;
}
static HRESULT WINAPI browser_raster_end(browser_raster *s)
{
    if (!s->update) return BROWSER_NOT_IN_DRAW;
    UINT token;
    const HRESULT hr=ExecuteDxgiFreezeSurfaceWithAlpha(s->dev->renderer,s->update,s->opaque,&token);
    if (FAILED(hr)) return hr;
    close_browser_update(s);
    const UINT previous=s->snapshot;
    s->snapshot=token;
    ExecuteDxgiDropSnapshot(previous);
    return S_OK;
}
static HRESULT WINAPI browser_suspend(browser_raster *s) { return E_NOTIMPL; }
static HRESULT WINAPI browser_scroll(browser_raster *s,const RECT *rect,const RECT *clip,int x,int y)
{ return E_NOTIMPL; }
static const void *const browser_raster_vt[]={
    browser_raster_query,browser_raster_retain,browser_raster_release,browser_raster_begin,browser_raster_end,
    browser_suspend,browser_suspend,browser_scroll
};
static HRESULT WINAPI create_browser_surface(device_iface *iface,UINT width,UINT height,
                                              unsigned format,unsigned alpha,void **out)
{
    if (!iface->owner->renderer) return no_surface(iface,width,height,format,alpha,out);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!width || !height) return E_INVALIDARG;
    if (width>DCOMP_RASTER_MAX_EDGE || height>DCOMP_RASTER_MAX_EDGE || format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        (alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED && alpha!=DXGI_ALPHA_MODE_IGNORE &&
         alpha!=DXGI_ALPHA_MODE_UNSPECIFIED)) return E_NOTIMPL;
    browser_raster *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    *s=(browser_raster){.vt=browser_raster_vt,.refs=1,.dev=iface->owner,.width=width,.height=height,
        .opaque=alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED};
    retain(s->dev);
    *out=s;
    return S_OK;
}
