/* Time curves are immutable WinRT values owned by the guest compositor.
 * Interface identities and method order follow windows.ui.composition.idl. */
static const IID composition_easing_iid =
    {0x5145e356,0xbf79,0x4ea8,{0x8c,0xc2,0x6b,0x5b,0x47,0x2e,0x6c,0x9a}};
static const IID composition_bezier_iid =
    {0x32350666,0xc1e8,0x44f9,{0x96,0xb8,0xc9,0x8a,0xcf,0x0a,0xe6,0x98}};
static const IID composition_linear_iid =
    {0x9400975a,0xc7a6,0x46b3,{0xac,0xf7,0x1a,0x26,0x8a,0x0a,0x11,0x7d}};

struct composition_easing
{
    IInspectable iface;
    IInspectable *compositor;
    LONG refs;
    BOOL bezier;
    composition_point first,second;
};

static ULONG WINAPI composition_easing_addref(IInspectable *iface)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    return InterlockedIncrement(&curve->refs);
}

static ULONG WINAPI composition_easing_release(IInspectable *iface)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    ULONG refs=InterlockedDecrement(&curve->refs);
    if (!refs) {
        IInspectable_Release(curve->compositor);
        CoTaskMemFree(curve);
    }
    return refs;
}

static const IID *composition_easing_type(const struct composition_easing *curve)
{
    return curve->bezier ? &composition_bezier_iid : &composition_linear_iid;
}

static HRESULT WINAPI composition_easing_query(IInspectable *iface,REFIID iid,void **out)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&composition_easing_iid) &&
        !agile_same_guid(iid,composition_easing_type(curve)))
        return E_NOINTERFACE;
    *out=iface;
    composition_easing_addref(iface);
    return S_OK;
}

static HRESULT WINAPI composition_easing_iids(IInspectable *iface,ULONG *count,IID **out)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    if (!count || !out) return E_POINTER;
    *count=0;
    *out=CoTaskMemAlloc(2*sizeof(**out));
    if (!*out) return E_OUTOFMEMORY;
    (*out)[0]=*composition_easing_type(curve);
    (*out)[1]=composition_easing_iid;
    *count=2;
    return S_OK;
}

static HRESULT WINAPI composition_easing_class(IInspectable *iface,HSTRING *out)
{
    static const WCHAR cubic[]=L"Windows.UI.Composition.CubicBezierEasingFunction";
    static const WCHAR linear[]=L"Windows.UI.Composition.LinearEasingFunction";
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    return curve->bezier ? WindowsCreateString(cubic,ARRAYSIZE(cubic)-1,out)
                         : WindowsCreateString(linear,ARRAYSIZE(linear)-1,out);
}

static HRESULT WINAPI composition_easing_trust(IInspectable *iface,TrustLevel *out)
{
    if (!out) return E_POINTER;
    *out=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI composition_easing_first(IInspectable *iface,composition_point *out)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    if (!out) return E_POINTER;
    if (compositor_closed(curve->compositor)) return RO_E_CLOSED;
    *out=curve->first;
    return S_OK;
}

static HRESULT WINAPI composition_easing_second(IInspectable *iface,composition_point *out)
{
    struct composition_easing *curve=CONTAINING_RECORD(iface,struct composition_easing,iface);
    if (!out) return E_POINTER;
    if (compositor_closed(curve->compositor)) return RO_E_CLOSED;
    *out=curve->second;
    return S_OK;
}

static const IInspectableVtbl composition_linear_vtbl =
{
    composition_easing_query,composition_easing_addref,composition_easing_release,
    composition_easing_iids,composition_easing_class,composition_easing_trust
};

static const struct
{
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *first)(IInspectable *,composition_point *);
    HRESULT (WINAPI *second)(IInspectable *,composition_point *);
} composition_bezier_vtbl =
{
    {
        composition_easing_query,composition_easing_addref,composition_easing_release,
        composition_easing_iids,composition_easing_class,composition_easing_trust
    },
    composition_easing_first,composition_easing_second
};

static FLOAT bezier_coordinate(FLOAT t,FLOAT p,FLOAT q)
{
    FLOAT s=1-t;
    return t*(3*s*(s*p+t*q)+t*t);
}
static FLOAT eased_progress(IInspectable *easing,FLOAT progress)
{
    if (!easing || easing->lpVtbl!=&composition_bezier_vtbl.inspectable || progress<=0 || progress>=1)
        return progress;
    const struct composition_easing *curve=(void *)easing;
    /* Progress is the curve's time coordinate. Invert x(t) before sampling y. */
    FLOAT low=0,high=1,t=progress;
    for (UINT i=0;i<20;i++) {
        FLOAT x=bezier_coordinate(t,curve->first.x,curve->second.x);
        if (x==progress) break;
        if (x<progress) low=t;
        else high=t;
        t=(low+high)*0.5f;
    }
    return bezier_coordinate(t,curve->first.y,curve->second.y);
}

static HRESULT composition_easing_create(IInspectable *iface,BOOL bezier,composition_point first,
                                         composition_point second,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    if (bezier && (!__builtin_isfinite(first.x) || !__builtin_isfinite(first.y) ||
                   !__builtin_isfinite(second.x) || !__builtin_isfinite(second.y)))
        return E_INVALIDARG;
    struct composition_easing *curve=CoTaskMemAlloc(sizeof(*curve));
    if (!curve) return E_OUTOFMEMORY;
    curve->iface.lpVtbl=bezier ? &composition_bezier_vtbl.inspectable : &composition_linear_vtbl;
    curve->compositor=iface;
    curve->refs=1;
    curve->bezier=bezier;
    curve->first=first;
    curve->second=second;
    IInspectable_AddRef(iface);
    *out=&curve->iface;
    return S_OK;
}

static HRESULT WINAPI compositor_bezier(IInspectable *iface,composition_point a,composition_point b,
                                         IInspectable **out)
{
    return composition_easing_create(iface,TRUE,a,b,out);
}

static HRESULT WINAPI compositor_linear(IInspectable *iface,IInspectable **out)
{
    return composition_easing_create(iface,FALSE,(composition_point){0,0},(composition_point){1,1},out);
}
