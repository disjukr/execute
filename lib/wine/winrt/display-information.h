/* Windows.Graphics handles display events, scaling and color profiles. On an
 * immersive CoreWindow without a shell layout provider, CurrentOrientation
 * can succeed with DisplayOrientations_None. Supply the unrotated browser
 * monitor in that case. Keep the original COM identity for other interfaces. */
static const IID display_statics_id={0xc6a02a6c,0xd452,0x44dc,{0xba,7,0x96,0xf3,0xc6,0xad,0xf9,0xd1}};
static const IID display_info_id={0xbed112ae,0xadc3,0x4dc9,{0xae,0x65,0x85,0x1f,0x4d,0x7d,0x47,0x99}};
struct display_adapter {
    IInspectable iface;
    IInspectable *inner;
    const IID *iid;
    LONG refs;
};

static ULONG WINAPI display_addref(IInspectable *self)
{
    return InterlockedIncrement(&((struct display_adapter *)self)->refs);
}
static ULONG WINAPI display_release(IInspectable *self)
{
    struct display_adapter *a=(struct display_adapter *)self;
    ULONG refs=InterlockedDecrement(&a->refs);
    if (!refs) {
        IInspectable_Release(a->inner);
        HeapFree(GetProcessHeap(),0,a);
    }
    return refs;
}
static HRESULT WINAPI display_query(IInspectable *self,REFIID iid,void **out)
{
    struct display_adapter *a=(struct display_adapter *)self;
    if (!out) return E_POINTER;
    if (!agile_same_guid(iid,a->iid)) return IInspectable_QueryInterface(a->inner,iid,out);
    display_addref(self);
    *out=self;
    return S_OK;
}
static HRESULT adapt_display(IInspectable **out,const IID *iid,const IInspectableVtbl *methods)
{
    struct display_adapter *a=HeapAlloc(GetProcessHeap(),0,sizeof(*a));
    if (!a) {
        IInspectable_Release(*out);
        *out=NULL;
        return E_OUTOFMEMORY;
    }
    a->iface.lpVtbl=methods;
    a->inner=*out;
    a->iid=iid;
    a->refs=1;
    *out=&a->iface;
    return S_OK;
}

typedef HRESULT (WINAPI *display_read_fn)(IInspectable *,void *);
typedef HRESULT (WINAPI *display_add_fn)(IInspectable *,IUnknown *,struct lifetime_token *);
typedef HRESULT (WINAPI *display_remove_fn)(IInspectable *,struct lifetime_token);
struct display_event_methods { display_add_fn add; display_remove_fn remove; };
struct display_info_methods {
    IInspectableVtbl base;
    display_read_fn current,native;
    struct display_event_methods orientation;
    display_read_fn scale,logical,x,y;
    struct display_event_methods dpi;
    display_read_fn stereo;
    struct display_event_methods stereo_changed;
    display_read_fn profile;
    struct display_event_methods color;
};
struct display_static_methods {
    IInspectableVtbl base;
    HRESULT (WINAPI *view)(IInspectable *,IInspectable **);
    display_read_fn preferences;
    HRESULT (WINAPI *set_preferences)(IInspectable *,INT);
    struct display_event_methods invalidated;
};

#define DISPLAY_FORWARD(type,name,method,args,...) \
static HRESULT WINAPI display_##name args \
{ \
    IInspectable *inner=((struct display_adapter *)self)->inner; \
    return ((const type *)inner->lpVtbl)->method(inner,__VA_ARGS__); \
}
DISPLAY_FORWARD(IInspectableVtbl,iids,GetIids,(IInspectable *self,ULONG *count,IID **ids),count,ids)
DISPLAY_FORWARD(IInspectableVtbl,name,GetRuntimeClassName,(IInspectable *self,HSTRING *name),name)
DISPLAY_FORWARD(IInspectableVtbl,trust,GetTrustLevel,(IInspectable *self,TrustLevel *level),level)
#define DISPLAY_BASE {display_query,display_addref,display_release,display_iids,display_name,display_trust}
#define DISPLAY_EVENT(type,name) \
    DISPLAY_FORWARD(type,name##_add,name.add,(IInspectable *self,IUnknown *handler,struct lifetime_token *token),handler,token) \
    DISPLAY_FORWARD(type,name##_remove,name.remove,(IInspectable *self,struct lifetime_token token),token)
#define DISPLAY_READ(name) DISPLAY_FORWARD(struct display_info_methods,name,name,(IInspectable *self,void *out),out)
DISPLAY_READ(current)
DISPLAY_READ(native)
DISPLAY_READ(scale)
DISPLAY_READ(logical)
DISPLAY_READ(x)
DISPLAY_READ(y)
DISPLAY_READ(stereo)
DISPLAY_READ(profile)
DISPLAY_EVENT(struct display_info_methods,orientation)
DISPLAY_EVENT(struct display_info_methods,dpi)
DISPLAY_EVENT(struct display_info_methods,stereo_changed)
DISPLAY_EVENT(struct display_info_methods,color)
DISPLAY_EVENT(struct display_static_methods,invalidated)
DISPLAY_FORWARD(struct display_static_methods,preferences,preferences,(IInspectable *self,void *out),out)
DISPLAY_FORWARD(struct display_static_methods,set_preferences,set_preferences,(IInspectable *self,INT value),value)
#undef DISPLAY_READ
#undef DISPLAY_EVENT
#undef DISPLAY_FORWARD

static HRESULT WINAPI display_current_orientation(IInspectable *self,void *out)
{
    if (!out) return E_POINTER;
    HRESULT hr=display_current(self,out);
    if (hr==S_OK && !*(INT *)out) {
        unsigned screen[2];
        if (GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_SNAPSHOT,screen) && screen[0] && screen[1])
            *(INT *)out=screen[0]>=screen[1] ? 1 : 2;
    }
    return hr;
}
static const struct display_info_methods display_info={
    DISPLAY_BASE,display_current_orientation,display_native,{display_orientation_add,display_orientation_remove},
    display_scale,display_logical,display_x,display_y,{display_dpi_add,display_dpi_remove},display_stereo,
    {display_stereo_changed_add,display_stereo_changed_remove},display_profile,{display_color_add,display_color_remove}
};
static HRESULT WINAPI display_view(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    IInspectable *inner=((struct display_adapter *)self)->inner;
    HRESULT hr=((const struct display_static_methods *)inner->lpVtbl)->view(inner,out);
    if (hr!=S_OK || !*out) return hr;
    return adapt_display(out,&display_info_id,&display_info.base);
}
static const struct display_static_methods display_statics={
    DISPLAY_BASE,display_view,display_preferences,display_set_preferences,{display_invalidated_add,display_invalidated_remove}
};
#undef DISPLAY_BASE
