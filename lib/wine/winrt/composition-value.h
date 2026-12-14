/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Small inspectable composition objects with a shared controlling unknown. */
typedef struct composition_member {
    const void *const *methods;
    struct composition_value *owner;
    const IID *id;
} composition_member;
typedef struct composition_value {
    composition_member primary,secondary;
    composition_member *extra;
    UINT extra_count;
    LONG refs;
    const WCHAR *name;
    void (*destroy)(struct composition_value *);
} composition_value;
static ULONG WINAPI value_retain(composition_member *part)
{ return InterlockedIncrement(&part->owner->refs); }
static ULONG WINAPI value_drop(composition_member *part)
{
    composition_value *obj=part->owner;
    ULONG n=InterlockedDecrement(&obj->refs);
    if (!n) {
        if (obj->destroy) obj->destroy(obj);
        string_free(obj);
    }
    return n;
}
static HRESULT WINAPI value_query(composition_member *part,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    composition_value *obj=part->owner;
    if (agile_same_guid(id,&agile_unknown) || agile_same_guid(id,&property_inspectable) ||
        agile_same_guid(id,&agile_marker) || agile_same_guid(id,obj->primary.id)) *out=&obj->primary;
    else if (obj->secondary.id && agile_same_guid(id,obj->secondary.id)) *out=&obj->secondary;
    else {
        for (UINT i=0;i<obj->extra_count;i++)
            if (agile_same_guid(id,obj->extra[i].id)) { *out=&obj->extra[i]; break; }
        if (!*out) return E_NOINTERFACE;
    }
    value_retain(part);
    return S_OK;
}
static HRESULT WINAPI value_ids(composition_member *part,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    composition_value *obj=part->owner;
    if (!(*out=CoTaskMemAlloc(((obj->secondary.id?2:1)+obj->extra_count)*sizeof(IID)))) return E_OUTOFMEMORY;
    (*out)[(*count)++]=*obj->primary.id;
    if (obj->secondary.id) (*out)[(*count)++]=*obj->secondary.id;
    for (UINT i=0;i<obj->extra_count;i++) (*out)[(*count)++]=*obj->extra[i].id;
    return S_OK;
}
static HRESULT WINAPI value_class(composition_member *part,HSTRING *out)
{
    const WCHAR *name=part->owner->name;
    UINT32 n=0;
    while (name[n]) ++n;
    return WindowsCreateString(name,n,out);
}
static HRESULT WINAPI value_trust(composition_member *part,TrustLevel *out)
{ return compositor_trust(NULL,out); }
#define COMPOSITION_VALUE_METHODS value_query,value_retain,value_drop,value_ids,value_class,value_trust
static void *composition_new(SIZE_T size,const WCHAR *name,const IID *id,const void *const *methods,
                             void (*destroy)(composition_value *))
{
    composition_value *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size);
    if (!obj) return NULL;
    obj->refs=1;
    obj->primary=(composition_member){methods,obj,id};
    obj->name=name;
    obj->destroy=destroy;
    return obj;
}
static HRESULT WINAPI value_no_activation(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static const void *const value_factory_methods[]={COMPOSITION_VALUE_METHODS,value_no_activation};
static HRESULT composition_factory_for(const WCHAR *name,const IID *factory_id,const void *const *methods,
                                       REFIID id,void **out)
{
    composition_value *obj=composition_new(sizeof(*obj),name,&property_factory,value_factory_methods,NULL);
    if (!obj) return E_OUTOFMEMORY;
    obj->secondary=(composition_member){methods,obj,factory_id};
    HRESULT hr=value_query(&obj->primary,id,out);
    value_drop(&obj->primary);
    return hr;
}
