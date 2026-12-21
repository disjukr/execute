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
    DXGI_FORMAT format;
    BOOL opaque;
    IDXGIDevice *renderer;
    IUnknown *drawing,*context;
    IDXGISurface *update,*backing;
    RECT dirty;
    BOOL partial;
};
static ULONG WINAPI browser_raster_retain(browser_raster *s) { return ++s->refs; }
static void close_browser_update(browser_raster *s)
{
    if (s->context) { IUnknown_Release(s->context); s->context=NULL; }
    s->dev->browser_drawing=NULL;
    IDXGISurface_Release(s->update);
    s->update=NULL;
    s->partial=FALSE;
}
static ULONG WINAPI browser_raster_release(browser_raster *s)
{
    ULONG refs=--s->refs;
    if (!refs)
    {
        if(s->update) close_browser_update(s);
        if (s->drawing) IUnknown_Release(s->drawing);
        if (s->backing) IDXGISurface_Release(s->backing);
        ExecuteDxgiDropSnapshot(s->snapshot);
        IDXGIDevice_Release(s->renderer);
        drop(s->dev);
        dispose(s);
    }
    return refs;
}
static HRESULT WINAPI browser_raster_query(browser_raster *s,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    static const IID partner={0x5680c979,0x14c8,0x48b5,{0x8b,0x92,0x32,0x47,0x37,0x9f,0xd9,0x07}};
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&browser_surface_iid) &&
        !same_iid(iid,&partner)) return E_NOINTERFACE;
    *out=s;
    browser_raster_retain(s);
    return S_OK;
}
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
static HRESULT ensure_atlas(browser_raster *s)
{
    if (s->backing) return S_OK;
    HRESULT (WINAPI *create)(IDXGIDevice *,UINT,UINT,DXGI_FORMAT,IDXGISurface **)=
        (void *)GetProcAddress(GetModuleHandleW(L"dxgi.dll"),"ExecuteDxgiCreateLocalAtlas");
    return create ? create(s->renderer,s->width,s->height,s->format,&s->backing) : E_NOTIMPL;
}
static HRESULT begin_drawing_context(browser_raster *s,const RECT *rect,void **out)
{
    static const IID compositor={0x2ea67ed7,0xd42e,0x4c07,{0x9d,0xd5,0xa9,0x1e,0xa2,0x3e,1,0xd2}};
    if (!s->drawing) return E_NOINTERFACE;
    HRESULT hr=ensure_atlas(s);
    if (FAILED(hr)) return hr;
    ID2D1DeviceContext *context;
    hr=ID2D1Device_CreateDeviceContext((ID2D1Device *)s->drawing,D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context);
    if (FAILED(hr)) return hr;
    ID2D1Bitmap1 *bitmap;
    hr=ID2D1DeviceContext_CreateBitmapFromDxgiSurface(context,s->backing,NULL,&bitmap);
    if (SUCCEEDED(hr)) {
        context->lpVtbl->SetTarget(context,(struct ID2D1Image *)bitmap);
        if (rect) {
            IUnknown *clip;
            hr=IUnknown_QueryInterface((IUnknown *)context,&compositor,(void **)&clip);
            if (SUCCEEDED(hr)) {
                void (WINAPI *guard)(IUnknown *,ID2D1Bitmap *,const RECT *)=(void *)((vtbl)clip->lpVtbl)[9];
                guard(clip,(ID2D1Bitmap *)bitmap,rect);
                IUnknown_Release(clip);
            }
        }
        IUnknown_Release((IUnknown *)bitmap);
    }
    if (FAILED(hr)) { IUnknown_Release((IUnknown *)context); return hr; }
    ID2D1RenderTarget_BeginDraw((ID2D1RenderTarget *)context);
    s->context=(IUnknown *)context;
    IUnknown_AddRef(s->context);
    *out=context;
    s->update=s->backing;
    IDXGISurface_AddRef(s->update);
    return S_OK;
}
#endif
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

    if (s->dev->browser_drawing) return BROWSER_IN_DRAW;
    if (rect && (rect->left<0 || rect->top<0 || rect->right<=rect->left || rect->bottom<=rect->top ||
                (UINT)rect->right>s->width || (UINT)rect->bottom>s->height)) return E_INVALIDARG;
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    if (same_iid(iid,&IID_ID2D1DeviceContext)) {
        HRESULT hr=begin_drawing_context(s,rect,out);
        if (FAILED(hr)) return hr;
        s->dev->browser_drawing=s;
        *offset=rect ? (POINT){rect->left,rect->top} : (POINT){0,0};
        return S_OK;
    }
#endif
    if (!dxgi && !typed) return E_NOINTERFACE;
    const BOOL retained=s->drawing || (typed && (s->format==DXGI_FORMAT_R8G8B8A8_UNORM ||
        s->format==DXGI_FORMAT_B8G8R8A8_UNORM));
    const BOOL partial=rect && (rect->left || rect->top || (UINT)rect->right!=s->width || (UINT)rect->bottom!=s->height);
    if (partial && !retained) return E_NOTIMPL;
    const DXGI_SURFACE_DESC desc={s->width,s->height,s->format,{1,0}};
    HRESULT hr;
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    if (s->drawing && FAILED(hr=ensure_atlas(s))) return hr;
    const BOOL copy_region=typed && !s->drawing && s->format==DXGI_FORMAT_B8G8R8A8_UNORM && partial;
    if (copy_region && (!s->backing || !s->snapshot)) return E_INVALIDARG;
    if (retained && s->backing && !copy_region) {
        hr=IDXGISurface_QueryInterface(s->backing,iid,out);
        if (FAILED(hr)) return hr;
        s->update=s->backing;
        IDXGISurface_AddRef(s->update);
    } else if (typed)
    {
        ID3D11Device *gpu;
        if (FAILED(hr=IDXGIDevice_QueryInterface(s->renderer,&IID_ID3D11Device,(void **)&gpu)))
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
        if (copy_region) {
            s->partial=TRUE;
            s->dirty=*rect;
        } else if (retained) {
            s->backing=s->update;
            IDXGISurface_AddRef(s->backing);
        }
        *out=texture;
    }
    else
#endif
    {
        hr=IDXGIDevice_CreateSurface(s->renderer,&desc,1,DXGI_CPU_ACCESS_DYNAMIC,NULL,&s->update);
        if (FAILED(hr)) return hr;
        IDXGISurface_AddRef(s->update);
        *out=s->update;
    }
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    if (typed && (s->drawing || s->format==DXGI_FORMAT_R8G8B8A8_UNORM)) {
        /* ID3D11PartnerDevice guards keep D2D clears inside the update. */
        static const IID partner={0x26c5dc23,0xe49c,0x4b0a,{0x8f,0x79,0xe7,0xb1,0xac,0x80,0x4d,0x32}};
        IUnknown *owner;
        hr=IDXGIDevice_QueryInterface(s->renderer,&partner,(void **)&owner);
        if (FAILED(hr)) {
            IUnknown_Release((IUnknown *)*out);
            *out=NULL;
            close_browser_update(s);
            return hr;
        }
        const void *const *methods=(const void *const *)owner->lpVtbl;
        void (WINAPI *set_guard)(IUnknown *,ID3D11Texture2D *,RECT)=(void *)methods[6];
        set_guard(owner,*out,rect ? *rect : (RECT){0,0,s->width,s->height});
        IUnknown_Release(owner);
    }
#endif
    s->dev->browser_drawing=s;
    *offset=rect ? (POINT){rect->left,rect->top} : (POINT){0,0};
    return S_OK;
}
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
/* A normal D3D texture permits a full clear even during a sub-rectangle
 * update. Publish just the requested pixels to the retained GPU allocation. */
static HRESULT browser_copy_dirty(browser_raster *s)
{
    ID3D11Texture2D *src,*dst;
    HRESULT hr=IDXGISurface_QueryInterface(s->update,&IID_ID3D11Texture2D,(void **)&src);
    if (FAILED(hr)) return hr;
    hr=IDXGISurface_QueryInterface(s->backing,&IID_ID3D11Texture2D,(void **)&dst);
    if (SUCCEEDED(hr)) {
        ID3D11Device *device;
        ID3D11DeviceContext *ctx;
        ID3D11Texture2D_GetDevice(src,&device);
        ID3D11Device_GetImmediateContext(device,&ctx);
        const RECT r=s->dirty;
        const D3D11_BOX box={r.left,r.top,0,r.right,r.bottom,1};
        ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)dst,0,r.left,r.top,0,
            (ID3D11Resource *)src,0,&box);
        ID3D11DeviceContext_Release(ctx);
        ID3D11Device_Release(device);
        ID3D11Texture2D_Release(dst);
    }
    ID3D11Texture2D_Release(src);
    return hr;
}
#endif
static HRESULT WINAPI browser_raster_end(browser_raster *s)
{
    if (!s->update) return BROWSER_NOT_IN_DRAW;
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
    if (s->context) {
        HRESULT end=ID2D1RenderTarget_EndDraw((ID2D1RenderTarget *)s->context,NULL,NULL);
        if (FAILED(end)) { close_browser_update(s); return end; }
    }
    if (s->partial) {
        HRESULT copied=browser_copy_dirty(s);
        if (FAILED(copied)) { close_browser_update(s); return copied; }
    }
#endif
    UINT token;
    const HRESULT hr=ExecuteDxgiFreezeSurfaceWithAlpha(s->renderer,s->partial ? s->backing : s->update,s->opaque,&token);
    close_browser_update(s);
    if (FAILED(hr)) return hr;
    const UINT previous=s->snapshot;
    s->snapshot=token;
    ExecuteDxgiDropSnapshot(previous);
    return S_OK;
}
static HRESULT WINAPI browser_suspend(browser_raster *s) { return E_NOTIMPL; }
static HRESULT WINAPI browser_scroll(browser_raster *s,const RECT *rect,const RECT *clip,int x,int y)
{ return E_NOTIMPL; }
/* Each surface has a dedicated texture, so the client need not draw
 * additional boundary pixels for a neighbouring allocation. */
static HRESULT WINAPI begin_with_gutters(browser_raster *s,const RECT *rect,REFIID iid,void **out,
                                         POINT *offset,UINT *gutters)
{
    if (!gutters) return E_POINTER;
    *gutters=0;
    return browser_raster_begin(s,rect,iid,out,offset);
}
static HRESULT WINAPI has_valid_pixels(browser_raster *s,BOOL *valid)
{
    if (!valid) return E_POINTER;
    *valid=s->snapshot!=0;
    return S_OK;
}
static HRESULT WINAPI browser_raster_resize(browser_raster *s,UINT width,UINT height)
{
    if (s->update) return BROWSER_IN_DRAW;
    if (width>GRAPHICS_RENDER_TARGET_MAX_EDGE || height>GRAPHICS_RENDER_TARGET_MAX_EDGE)
        return E_INVALIDARG;
    if (width==s->width && height==s->height) return S_OK;
    /* The next draw must allocate an atlas with the new extent. */
    if (s->backing) IDXGISurface_Release(s->backing);
    s->backing=NULL;
    ExecuteDxgiDropSnapshot(s->snapshot);
    s->snapshot=0;
    s->width=width;
    s->height=height;
    return S_OK;
}
static HRESULT WINAPI browser_raster_copy(browser_raster *s,IUnknown *target,int x,int y,const RECT *rect)
{ return E_NOTIMPL; }
static const void *const browser_raster_vt[]={
    browser_raster_query,browser_raster_retain,browser_raster_release,browser_raster_begin,browser_raster_end,
    browser_suspend,browser_suspend,browser_scroll,begin_with_gutters,browser_suspend,has_valid_pixels,
    browser_raster_resize,browser_raster_copy
};
static HRESULT create_surface_on(device_iface *iface,IDXGIDevice *renderer,UINT width,UINT height,
                                              unsigned format,unsigned alpha,void **out)
{
    if (!renderer) return no_surface(iface,width,height,format,alpha,out);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!width || !height) return E_INVALIDARG;
    if (width>GRAPHICS_RENDER_TARGET_MAX_EDGE || height>GRAPHICS_RENDER_TARGET_MAX_EDGE ||
        (format!=DXGI_FORMAT_B8G8R8A8_UNORM && format!=DXGI_FORMAT_R8G8B8A8_UNORM && format!=DXGI_FORMAT_A8_UNORM) ||
        (alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED && alpha!=DXGI_ALPHA_MODE_IGNORE &&
         alpha!=DXGI_ALPHA_MODE_UNSPECIFIED)) return E_NOTIMPL;
    browser_raster *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    *s=(browser_raster){.vt=browser_raster_vt,.refs=1,.dev=iface->owner,.width=width,.height=height,.format=format,
        .opaque=alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED};
    s->renderer=renderer;
    IDXGIDevice_AddRef(renderer);
    retain(s->dev);
    *out=s;
    return S_OK;
}

static HRESULT WINAPI create_browser_surface(device_iface *iface,UINT width,UINT height,
                                              unsigned format,unsigned alpha,void **out)
{
    return create_surface_on(iface,iface->owner->renderer,width,height,format,alpha,out);
}

/* The factory's renderer can differ from the composition device's default.
 * Each surface retains the selected renderer for its whole draw lifetime. */
typedef struct {
    vtbl vt;
    ULONG refs;
    device_iface *owner;
    IDXGIDevice *renderer;
    IUnknown *drawing;
} surface_factory;
static ULONG WINAPI factory_add(surface_factory *factory) { return ++factory->refs; }
static ULONG WINAPI factory_drop(surface_factory *factory)
{
    ULONG refs=--factory->refs;
    if (!refs) {
        if (factory->drawing) IUnknown_Release(factory->drawing);
        IDXGIDevice_Release(factory->renderer);
        device_release(factory->owner);
        dispose(factory);
    }
    return refs;
}
static HRESULT WINAPI factory_query(surface_factory *factory,REFIID iid,void **out)
{
    static const IID factory_iid={0xe334bc12,0x3937,0x4e02,{0x85,0xeb,0xfc,0xf4,0xeb,0x30,0xd2,0xc8}};
    if (!out) return E_POINTER;
    *out=NULL;
    /* XAML queries successive revisions of the surface factory partner.
     * All share the original CreateSurface slot. */
    static const IID partners[]={
        {0x6c530579,0xf7b7,0x4884,{0xaa,0xae,0xb1,0xd4,0x16,0x68,0x52,0x5d}},
        {0x380a04f1,0xbb59,0x4c8d,{0xae,0x04,0xaf,0xdb,0x72,0x7a,0x42,0xe7}},
        {0x9c87de30,0x0ec3,0x4db5,{0x89,0x74,0x83,0x6d,0x33,0x2e,0x53,0x79}}
    };
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&factory_iid) &&
        !same_iid(iid,&partners[0]) && !same_iid(iid,&partners[1]) && !same_iid(iid,&partners[2]))
        return E_NOINTERFACE;
    *out=factory;
    factory_add(factory);
    return S_OK;
}
static HRESULT WINAPI factory_create_surface(surface_factory *factory,UINT width,UINT height,
                                             unsigned format,unsigned alpha,void **out)
{
    HRESULT hr=create_surface_on(factory->owner,factory->renderer,width,height,format,alpha,out);
    if (SUCCEEDED(hr) && factory->drawing) {
        ((browser_raster *)*out)->drawing=factory->drawing;
        IUnknown_AddRef(factory->drawing);
    }
    return hr;
}
static HRESULT WINAPI factory_virtual(surface_factory *factory,UINT w,UINT h,unsigned format,unsigned alpha,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI factory_create_partner(surface_factory *factory,UINT width,UINT height,
                                              unsigned format,unsigned alpha,BOOLEAN option,void **out)
{
    return factory_create_surface(factory,width,height,format,alpha,out);
}
static HRESULT WINAPI factory_unsupported(surface_factory *factory,...) { return E_NOTIMPL; }
static const void *const factory_vt[]={factory_query,factory_add,factory_drop,factory_create_surface,
    factory_virtual,factory_unsupported,factory_unsupported,factory_create_partner};
static HRESULT WINAPI create_factory(device_iface *iface,IUnknown *renderer,void **out)
{
    IDXGIDevice *dxgi=NULL;
    if (!out) return E_POINTER;
    *out=NULL;
    if (!renderer) return E_INVALIDARG;
    IUnknown *wrapped=NULL;
    HRESULT hr=IUnknown_QueryInterface(renderer,&IID_IDXGIDevice,(void **)&dxgi);
    if (hr==E_NOINTERFACE) {
        /* A D2D device wraps DXGI with a separate controlling unknown.
         * ID2D1Device2::GetDxgiDevice returns the actual rendering device. */
        static const IID d2d2={0xa44472e1,0x8dfb,0x4e60,{0x84,0x92,0x6e,0x28,0x61,0xc9,0xca,0x8b}};
        IUnknown *drawing;
        hr=IUnknown_QueryInterface(renderer,&d2d2,(void **)&drawing);
        if (FAILED(hr)) return hr;
        const void *const *methods=(const void *const *)drawing->lpVtbl;
        HRESULT (WINAPI *get_dxgi)(IUnknown *,IDXGIDevice **)=(void *)methods[14];
        hr=get_dxgi(drawing,&dxgi);
        IUnknown_Release(drawing);
        wrapped=renderer;
        renderer=(IUnknown *)dxgi;
    }
    if (FAILED(hr)) return hr;
    if (!dxgi) return E_NOINTERFACE;
    if (!ExecuteDxgiAttestDevice(renderer,dxgi)) {
        IDXGIDevice_Release(dxgi);
        return E_NOINTERFACE;
    }
    surface_factory *factory=allocate(sizeof(*factory));
    if (!factory) { IDXGIDevice_Release(dxgi); return E_OUTOFMEMORY; }
    *factory=(surface_factory){factory_vt,1,iface,dxgi,wrapped};
    if (wrapped) IUnknown_AddRef(wrapped);
    device_addref(iface);
    *out=factory;
    return S_OK;
}
