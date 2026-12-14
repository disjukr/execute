/* SPDX-License-Identifier: LGPL-2.1-or-later
 * DirectManipulation publishes transform and interaction objects to XAML's
 * compositor. Index live publishers by the server key, never a handle value
 * (the client closes and reuses the handle immediately after opening it). */
static const IID manipulation_id={0xfc882465,0xa93e,0x489d,{0x8d,0xec,0xe3,0xd9,0x53,0xeb,0x8a,0x69}};
static const IID transform_view_id={0xa06cd146,0x3f2c,0x4975,{0xbd,0x5c,0x7d,0xb1,0xec,0x71,0xf2,0xdd}};
static const IID interaction_id={0x6a432e05,0xee3e,0x45fb,{0x84,0x5c,0x35,0x30,0x6c,0x04,0x60,0x5d}};
struct interaction_rule {
    struct interaction_rule *next;
    IUnknown *configuration;
    BOOL descendants;
};
typedef struct manipulation {
    vtbl methods;
    LONG refs;
    struct manipulation *next;
    HANDLE retained;
    UINT key;
    struct visual_vector values[4];
    IUnknown *properties;
    struct interaction_rule *rules;
    UINT mode,kind,flags,mask;
    BOOL fallback,input;
} manipulation;
static manipulation *publishers;
static const void *const transform_methods[],*const interaction_methods[],*const config_methods[];
static ULONG WINAPI manipulation_add(manipulation *m)
{ return InterlockedIncrement(&m->refs); }
static ULONG WINAPI manipulation_drop(manipulation *m)
{
    LONG n=InterlockedDecrement(&m->refs);
    if (!n) {
        if (m->retained) {
            manipulation **slot=&publishers;
            while (*slot && *slot!=m) slot=&(*slot)->next;
            if (*slot) *slot=m->next;
            CloseHandle(m->retained);
        }
        if (m->properties) IUnknown_Release(m->properties);
        while (m->rules) {
            struct interaction_rule *r=m->rules;
            m->rules=r->next;
            IUnknown_Release(r->configuration);
            dispose(r);
        }
        dispose(m);
    }
    return n;
}
static HRESULT WINAPI manipulation_query(manipulation *m,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (!same_iid(id,&unknown_iid) &&
        !(m->methods==transform_methods && (same_iid(id,&manipulation_id) || same_iid(id,&transform_view_id))) &&
        !(m->methods==interaction_methods && same_iid(id,&interaction_id))) return E_NOINTERFACE;
    manipulation_add(m);
    *out=m;
    return S_OK;
}
static HRESULT manipulation_update(manipulation *m,UINT index,struct visual_vector value)
{
    static const WCHAR *const names[]={L"Translation",L"Scale",L"CenterPoint",L"Pan"};
    if (!finite_float(value.x) || !finite_float(value.y) || !finite_float(value.z)) return E_INVALIDARG;
    if (m->properties) {
        void *key;
        HRESULT hr=visual_string(names[index],&key);
        if (FAILED(hr)) return hr;
        HRESULT (WINAPI *insert)(IUnknown *,void *,struct visual_vector)=(void *)((vtbl)m->properties->lpVtbl)[12];
        hr=insert(m->properties,key,value);
        free_visual_comment(key);
        if (FAILED(hr)) return hr;
    }
    m->values[index]=value;
    if (!m->properties) return S_OK;
    /* Translation already includes the pan displacement. Pan is also exposed
     * separately for expressions that track the gesture. */
    const struct visual_vector t=m->values[0],s=m->values[1],c=m->values[2];
    struct visual_matrix4 matrix={{s.x,0,0,0,0,s.y,0,0,0,0,s.z,0,
        t.x+c.x*(1-s.x),t.y+c.y*(1-s.y),t.z+c.z*(1-s.z),1}};
    void *key;
    HRESULT hr=visual_string(L"Matrix",&key);
    if (FAILED(hr)) return hr;
    HRESULT (WINAPI *insert)(IUnknown *,void *,struct visual_matrix4)=(void *)((vtbl)m->properties->lpVtbl)[8];
    hr=insert(m->properties,key,matrix);
    free_visual_comment(key);
    return hr;
}
#define MANIP_SET(name,i) static HRESULT WINAPI name(manipulation *m,float x,float y,float z) \
{ return manipulation_update(m,i,(struct visual_vector){x,y,z}); }
MANIP_SET(manip_translation,0)
MANIP_SET(manip_scale,1)
MANIP_SET(manip_center,2)
MANIP_SET(manip_pan,3)
#undef MANIP_SET
static HRESULT change_rule(manipulation *m,IUnknown *config,BOOL descendants,BOOL add)
{
    if (!config || (vtbl)config->lpVtbl!=config_methods) return E_INVALIDARG;
    struct interaction_rule **slot=&m->rules;
    while (*slot && ((*slot)->configuration!=config || (*slot)->descendants!=descendants)) slot=&(*slot)->next;
    if (add && !*slot) {
        *slot=allocate(sizeof(**slot));
        if (!*slot) return E_OUTOFMEMORY;
        IUnknown_AddRef(config);
        **slot=(struct interaction_rule){NULL,config,descendants};
    } else if (!add && *slot) {
        struct interaction_rule *old=*slot;
        *slot=old->next;
        IUnknown_Release(old->configuration);
        dispose(old);
    }
    return S_OK;
}
static HRESULT WINAPI support(manipulation *m,IUnknown *c) { return change_rule(m,c,FALSE,TRUE); }
static HRESULT WINAPI unsupport(manipulation *m,IUnknown *c) { return change_rule(m,c,FALSE,FALSE); }
static HRESULT WINAPI prohibit(manipulation *m,IUnknown *c) { return change_rule(m,c,TRUE,TRUE); }
static HRESULT WINAPI allow(manipulation *m,IUnknown *c) { return change_rule(m,c,TRUE,FALSE); }
static HRESULT WINAPI interaction_mode(manipulation *m,UINT value) { m->mode=value; return S_OK; }
static HRESULT WINAPI fallback_handler(manipulation *m,BOOL value) { m->fallback=value; return S_OK; }
static HRESULT WINAPI input_source(manipulation *m,BOOL value) { m->input=value; return S_OK; }
#define MANIP_BASE manipulation_query,manipulation_add,manipulation_drop
static const void *const config_methods[]={MANIP_BASE};
static const void *const transform_methods[]={MANIP_BASE,manip_translation,manip_scale,manip_center,manip_pan};
static const void *const interaction_methods[]={MANIP_BASE,support,unsupport,[5 ... 9]=not_implemented,
    prohibit,allow,interaction_mode,fallback_handler,input_source};
#undef MANIP_BASE
static HRESULT new_manipulation(vtbl methods,manipulation **out)
{
    if (!out) return E_POINTER;
    manipulation *m=*out=allocate(sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    m->methods=methods;
    m->refs=1;
    m->values[1]=(struct visual_vector){1,1,1};
    return S_OK;
}
static HRESULT make_config(UINT kind,UINT flags,UINT mask,UINT mode,manipulation **out)
{
    HRESULT hr=new_manipulation(config_methods,out);
    if (FAILED(hr)) return hr;
    (*out)->kind=kind;
    (*out)->flags=flags;
    (*out)->mask=mask;
    (*out)->mode=mode;
    return S_OK;
}
#define CONFIG(name,kind) static HRESULT WINAPI name(device_iface *iface,UINT flags,UINT mask,UINT mode,manipulation **out) \
{ return make_config(kind,flags,mask,mode,out); }
CONFIG(touch_config,0)
CONFIG(touchpad_config,1)
CONFIG(pen_config,2)
#undef CONFIG
static HRESULT WINAPI create_shared_resource(device_iface *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (same_iid(id,&manipulation_id)) return new_manipulation(transform_methods,(manipulation **)out);
    if (same_iid(id,&interaction_id)) return new_manipulation(interaction_methods,(manipulation **)out);
    return E_NOINTERFACE;
}
HRESULT WINAPI DCompositionCreateSharedVisualHandle(HANDLE *);
static HRESULT WINAPI resource_handle(device_iface *iface,manipulation *m,HANDLE *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!m || (m->methods!=transform_methods && m->methods!=interaction_methods)) return E_INVALIDARG;
    unsigned reply[4];
    if (!m->retained) {
        HRESULT status=DCompositionCreateSharedVisualHandle(&m->retained);
        if (FAILED(status)) return HRESULT_FROM_NT(status);
        if (!GuiRequest((HWND)m->retained,GUI_DCOMP_GET_SHARE_KEY,0,reply) || reply[0]) {
            CloseHandle(m->retained);
            m->retained=NULL;
            return E_FAIL;
        }
        m->key=reply[1];
        m->next=publishers;
        publishers=m;
    }
    if (!GuiRequest((HWND)m->retained,GUI_DCOMP_OPEN_SHARE_GRAPH,0,reply)) return E_NOTIMPL;
    if (reply[0]) return HRESULT_FROM_NT(reply[0]);
    *out=(HANDLE)(UINT_PTR)reply[1];
    return S_OK;
}
static HRESULT WINAPI open_manipulation(device_iface *iface,HANDLE h,BOOL readonly,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    unsigned reply[4];
    if (!h || (UINT_PTR)h>UINT_MAX) return E_INVALIDARG;
    if (!GuiRequest((HWND)h,GUI_DCOMP_GET_SHARE_KEY,0,reply)) return E_NOTIMPL;
    if (reply[0]) return HRESULT_FROM_NT(reply[0]);
    for (manipulation *m=publishers;m;m=m->next)
        if (m->key==reply[1]) return manipulation_query(m,id,out);
    return E_NOINTERFACE;
}
