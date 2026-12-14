/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Composition desktop hosting. A VisualTreeIsland owns one
 * container on the same DComp device as its creating compositor. */
static const IID tree_island_id={0x5a673d05,0x13f2,0x548f,{0xab,0x37,0x33,0xd2,0x01,0x0a,0x6f,0xaa}};
static const IID island_id={0x9d031780,0xae09,0x5272,{0x80,0xe0,0x50,0xa2,0x15,0xc0,0xba,0xf0}};
static const IID island_partner_id={0x26b79665,0x54be,0x4aec,{0xb1,0xb7,0xc1,0x84,0x03,0xce,0x36,0xae}};
static const IID island_desktop_id={0xc490519a,0xd5b5,0x5f93,{0x99,0x5f,0x55,0x72,0x32,0x5e,0xd5,0x24}};
static const IID tree_partner_id={0x9f40e6a8,0x1040,0x54e9,{0xa3,0xbc,0xcc,0xed,0xfe,0xb9,0xe8,0x51}};
struct composition_island {
    composition_value value;
    composition_member interfaces[5];
    IInspectable *container,*environment,*provider,*compositor,*properties;
    struct composition_island *next,*content,*site;
    HWND hwnd;
    IInspectable *visual;
    IInspectable *input_site; /* weak: a site retains its island */
    struct batch_listener *handlers[4];
    INT64 token;
    UINT64 id;
    composition_point size,requested,offset;
    FLOAT scale;
    BOOLEAN desktop_offset,visible,site_visible,closed;
};

static void island_clear(struct composition_island *obj)
{
    if (obj->closed) return;
    obj->closed=TRUE;
    if (obj->value.primary.id!=&tree_island_id && obj->compositor) {
        struct composition_island **slot=&compositor_object(obj->compositor)->sites;
        while (*slot && *slot!=obj) slot=&(*slot)->next;
        if (*slot) *slot=obj->next;
    }
    if (obj->content) {
        obj->content->site=NULL;
        value_drop(&obj->content->value.primary);
        obj->content=NULL;
    }
    if (obj->visual) IInspectable_Release(obj->visual);
    for (UINT i=0;i<ARRAYSIZE(obj->handlers);++i) {
        struct batch_listener *item;
        while ((item=obj->handlers[i])) {
            obj->handlers[i]=item->next;
            IUnknown_Release(item->handler);
            string_free(item);
        }
    }
    if (obj->provider) IInspectable_Release(obj->provider);
    if (obj->environment) IInspectable_Release(obj->environment);
    if (obj->container) IInspectable_Release(obj->container);
    if (obj->properties) IInspectable_Release(obj->properties);
    if (obj->compositor) IInspectable_Release(obj->compositor);
}
static void island_destroy(composition_value *value)
{ island_clear((struct composition_island *)value); }
static HRESULT WINAPI island_close(composition_member *part)
{
    island_clear((struct composition_island *)part->owner);
    return S_OK;
}
static HRESULT WINAPI island_children(composition_member *part,IInspectable **out)
{
    struct composition_island *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    *out=NULL;
    if (obj->closed) return RO_E_CLOSED;
    HRESULT (WINAPI *get)(IInspectable *,IInspectable **)=(void *)((const void *const *)obj->container->lpVtbl)[6];
    return get(obj->container,out);
}
static HRESULT WINAPI island_content(composition_member *part,IInspectable **out)
{
    static const IID visual={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
    struct composition_island *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    *out=NULL;
    if (obj->closed) return RO_E_CLOSED;
    if (!obj->visual) {
        HRESULT hr=IInspectable_QueryInterface(obj->container,&visual,(void **)&obj->visual);
        if (FAILED(hr)) return hr;
    }
    *out=obj->visual;
    IInspectable_AddRef(*out);
    return S_OK;
}
#define ISLAND_GET(name,type,field) \
static HRESULT WINAPI island_get_##name(composition_member *part,type *out) \
{ \
    struct composition_island *obj=(void *)part->owner; \
    if (!out) return E_POINTER; \
    if (obj->closed) return RO_E_CLOSED; \
    *out=obj->field; \
    return S_OK; \
}
ISLAND_GET(size,composition_point,size)
ISLAND_GET(requested,composition_point,requested)
ISLAND_GET(scale,FLOAT,scale)
ISLAND_GET(visible,BOOLEAN,visible)
ISLAND_GET(site_visible,BOOLEAN,site_visible)
ISLAND_GET(id,UINT64,id)
#undef ISLAND_GET
static HRESULT WINAPI island_visibility(composition_member *part,BOOLEAN visible)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    obj->visible=!!visible;
    return S_OK;
}
static HRESULT WINAPI island_request(composition_member *part,composition_point size)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    if (!(size.x>=0 && size.y>=0 && size.x<=FLT_MAX && size.y<=FLT_MAX)) return E_INVALIDARG;
    obj->requested=size;
    return S_OK;
}
static HRESULT WINAPI island_offset(composition_member *part,composition_point *out)
{
    struct composition_island *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    *out=obj->desktop_offset ? obj->offset : (composition_point){0};
    return S_OK;
}
static HRESULT WINAPI island_enable(composition_member *part)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    obj->desktop_offset=TRUE;
    return S_OK;
}
static HRESULT WINAPI island_disable(composition_member *part)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    obj->desktop_offset=FALSE;
    return S_OK;
}
#define ISLAND_OBJECT(field) \
static HRESULT WINAPI island_get_##field(composition_member *part,IInspectable **out) \
{ \
    struct composition_island *obj=(void *)part->owner; \
    if (!out) return E_POINTER; \
    if (obj->closed) return RO_E_CLOSED; \
    if ((*out=obj->field)) IInspectable_AddRef(*out); \
    return S_OK; \
} \
static HRESULT WINAPI island_put_##field(composition_member *part,IInspectable *value) \
{ \
    struct composition_island *obj=(void *)part->owner; \
    if (obj->closed) return RO_E_CLOSED; \
    if (value) IInspectable_AddRef(value); \
    IInspectable *old=obj->field; \
    obj->field=value; \
    if (old) IInspectable_Release(old); \
    return S_OK; \
}
ISLAND_OBJECT(environment)
ISLAND_OBJECT(provider)
#undef ISLAND_OBJECT
static HRESULT island_listen(composition_member *part,IUnknown *handler,INT64 *token,UINT event)
{
    struct composition_island *obj=(void *)part->owner;
    if (!token) return E_POINTER;
    if (!handler) return E_INVALIDARG;
    if (obj->closed) return RO_E_CLOSED;
    struct batch_listener *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    IUnknown_AddRef(handler);
    *item=(struct batch_listener){obj->handlers[event],handler,++obj->token};
    obj->handlers[event]=item;
    *token=item->token;
    return S_OK;
}
static HRESULT island_forget(composition_member *part,INT64 token,UINT event)
{
    struct composition_island *obj=(void *)part->owner;
    struct batch_listener **place=&obj->handlers[event];
    while (*place && (*place)->token!=token) place=&(*place)->next;
    if (*place) {
        struct batch_listener *item=*place;
        *place=item->next;
        IUnknown_Release(item->handler);
        string_free(item);
    }
    return S_OK;
}
#define ISLAND_EVENT(name,idx) \
static HRESULT WINAPI island_add_##name(composition_member *p,IUnknown *h,INT64 *t) \
{ return island_listen(p,h,t,idx); } \
static HRESULT WINAPI island_remove_##name(composition_member *p,INT64 t) \
{ return island_forget(p,t,idx); }
ISLAND_EVENT(automation,0)
ISLAND_EVENT(closed,1)
ISLAND_EVENT(connected,2)
ISLAND_EVENT(changed,3)
#undef ISLAND_EVENT
static HRESULT WINAPI island_orientation(composition_member *part,FLOAT *v)
{
    if (!v) return E_POINTER;
    if (((struct composition_island *)part->owner)->closed) return RO_E_CLOSED;
    v[0]=v[1]=v[2]=0;
    return S_OK;
}
static HRESULT WINAPI island_guid(composition_member *part,GUID *id)
{
    if (!id) return E_POINTER;
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    *id=island_id;
    for (unsigned i=0;i<8;++i) id->Data4[i]=(BYTE)(obj->id>>(8*i));
    return S_OK;
}
static HRESULT WINAPI island_compositor(composition_member *part,IInspectable **out)
{
    struct composition_island *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    *out=NULL;
    if (obj->closed) return RO_E_CLOSED;
    IInspectable_AddRef(obj->compositor);
    *out=obj->compositor;
    return S_OK;
}
static HRESULT WINAPI island_properties(composition_member *part,IInspectable **out)
{
    struct composition_island *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    *out=NULL;
    if (obj->closed) return RO_E_CLOSED;
    if (!obj->properties) {
        HRESULT hr=new_composition_properties(obj->compositor,&obj->properties);
        if (FAILED(hr)) return hr;
    }
    IInspectable_AddRef(obj->properties);
    *out=obj->properties;
    return S_OK;
}
static HRESULT WINAPI island_unavailable(composition_member *part,...) { return E_NOTIMPL; }
static const void *const island_object_methods[]={COMPOSITION_VALUE_METHODS,island_compositor,value_no_activation,
    island_properties,island_unavailable,island_unavailable};
static const void *const tree_island_methods[]={COMPOSITION_VALUE_METHODS,island_children};
static const void *const island_methods[]={COMPOSITION_VALUE_METHODS,
    island_get_size,island_get_provider,island_get_scale,island_get_environment,island_put_environment,
    island_get_id,island_get_visible,island_visibility,island_get_site_visible,island_orientation,
    island_get_scale,island_get_requested,island_request,value_no_activation,
    island_add_automation,island_remove_automation,island_add_closed,island_remove_closed,
    island_add_connected,island_remove_connected,island_add_changed,island_remove_changed};
static const void *const island_partner_methods[]={COMPOSITION_VALUE_METHODS,island_get_provider,island_guid,island_put_provider};
static const void *const island_desktop_methods[]={COMPOSITION_VALUE_METHODS,island_offset,island_disable,island_enable};
static const void *const tree_partner_methods[]={COMPOSITION_VALUE_METHODS,island_content};
static const void *const island_close_methods[]={COMPOSITION_VALUE_METHODS,island_close};
static HRESULT WINAPI new_tree_island(compositor_part *part,IInspectable **out)
{
    static LONG next_id;
    if (!out) return E_POINTER;
    *out=NULL;
    IInspectable *container;
    HRESULT hr=new_container(&part->owner->main,&container);
    if (FAILED(hr)) return hr;
    struct composition_island *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.VisualTreeIsland",
                                                  &tree_island_id,tree_island_methods,island_destroy);
    if (!obj) { IInspectable_Release(container); return E_OUTOFMEMORY; }
    obj->container=container;
    obj->compositor=&part->owner->main;
    IInspectable_AddRef(obj->compositor);
    obj->scale=1;
    obj->id=((UINT64)GetCurrentProcessId()<<32)|(UINT32)InterlockedIncrement(&next_id);
    obj->value.secondary=(composition_member){island_methods,&obj->value,&island_id};
    obj->value.extra=obj->interfaces;
    obj->value.extra_count=ARRAYSIZE(obj->interfaces);
    obj->interfaces[0]=(composition_member){island_partner_methods,&obj->value,&island_partner_id};
    obj->interfaces[1]=(composition_member){island_desktop_methods,&obj->value,&island_desktop_id};
    obj->interfaces[2]=(composition_member){tree_partner_methods,&obj->value,&tree_partner_id};
    obj->interfaces[3]=(composition_member){island_close_methods,&obj->value,&compositor_close_iid};
    obj->interfaces[4]=(composition_member){island_object_methods,&obj->value,&composition_object_id};
    *out=(IInspectable *)obj;
    return S_OK;
}
#include "composition-island-site.h"
static const void *const compositor_islands_methods[]={PART_BASE,new_island_site,new_tree_island};
