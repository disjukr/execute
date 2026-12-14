/* SPDX-License-Identifier: LGPL-2.1-or-later
 * WinRT collection operations edit the same ordered list as AddVisual.
 * The collection has its own COM identity and shares the parent's lifetime. */
static const IID container_visual_id={0x02f6bc74,0xed20,0x4773,{0xaf,0xe6,0xd4,0x9b,0x4a,0x93,0xdb,0x32}};
static const IID sprite_visual_id={0x08e05581,0x1ad1,0x4f97,{0x97,0x57,0x40,0x2d,0x76,0xe4,0x23,0x3b}};
static const IID winrt_visual_id={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
static const IID winrt_inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static HRESULT WINAPI projected_children(visual_private *self,void **out)
{
    if (!out) return E_POINTER;
    *out=&self->owner->projection->collection;
    private_addref(self);
    return S_OK;
}
static HRESULT WINAPI children_query(visual_private *self,REFIID id,void **out)
{
    static const IID collection={0x8b745505,0xfd3e,0x4a98,{0x84,0xa8,0xe9,0x49,0x46,0x8c,0x6b,0xcb}};
    static const IID iterable={0x4eed7dce,0xe4ac,0x5891,{0x9b,0x52,0x79,0x9d,0x70,0xdf,0x47,0xfe}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_iid(id,&iterable)) *out=&self->owner->projection->iterable;
    else if (same_iid(id,&collection) || same_iid(id,&unknown_iid) || same_iid(id,&winrt_inspectable))
        *out=&self->owner->projection->collection;
    else return E_NOINTERFACE;
    private_addref(self);
    return S_OK;
}
static visual *visual_child(IUnknown *iface)
{
    if (!iface) return NULL;
    visual *v=NULL;
    if (FAILED(IUnknown_QueryInterface(iface,&visual_iid,(void **)&v))) return NULL;
    BOOL local=v && v->vt==visual_vt;
    if (v) IUnknown_Release((IUnknown *)v);
    return local ? v : NULL; /* iface holds the controlling reference */
}
static HRESULT WINAPI children_count(visual_private *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=0;
    for (visual *v=self->owner->children;v;v=v->next) ++*out;
    return S_OK;
}
static HRESULT WINAPI children_top(visual_private *self,IUnknown *child)
{ return visual_insert(self->owner,visual_child(child),TRUE,NULL); }
static HRESULT WINAPI children_bottom(visual_private *self,IUnknown *child)
{ return visual_insert(self->owner,visual_child(child),FALSE,NULL); }
static HRESULT WINAPI children_above(visual_private *self,IUnknown *child,IUnknown *sibling)
{
    visual *reference=visual_child(sibling);
    return reference ? visual_insert(self->owner,visual_child(child),TRUE,reference) : E_INVALIDARG;
}
static HRESULT WINAPI children_below(visual_private *self,IUnknown *child,IUnknown *sibling)
{
    visual *reference=visual_child(sibling);
    return reference ? visual_insert(self->owner,visual_child(child),FALSE,reference) : E_INVALIDARG;
}
static HRESULT WINAPI children_remove(visual_private *self,IUnknown *child)
{ return visual_remove(self->owner,visual_child(child)); }
static HRESULT WINAPI children_clear(visual_private *self)
{ return visual_clear(self->owner); }

struct child_iterator {
    vtbl methods;
    LONG refs;
    UINT index,count;
    visual *items[];
};
static ULONG WINAPI iterator_add(struct child_iterator *it) { return InterlockedIncrement(&it->refs); }
static ULONG WINAPI iterator_drop(struct child_iterator *it)
{
    ULONG n=InterlockedDecrement(&it->refs);
    if (!n) {
        for (UINT i=0;i<it->count;i++) visual_release(it->items[i]);
        dispose(it);
    }
    return n;
}
static HRESULT WINAPI iterator_query(struct child_iterator *it,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(id,&unknown_iid) && !same_iid(id,&winrt_inspectable)) return E_NOINTERFACE;
    *out=it;
    iterator_add(it);
    return S_OK;
}
static HRESULT WINAPI iterator_current(struct child_iterator *it,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (it->index>=it->count) return (HRESULT)0x8000000b;
    return visual_query(it->items[it->index],&winrt_visual_id,out);
}
static HRESULT WINAPI iterator_has(struct child_iterator *it,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=it->index<it->count;
    return S_OK;
}
static HRESULT WINAPI iterator_next(struct child_iterator *it,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    if (it->index<it->count) ++it->index;
    return iterator_has(it,out);
}
static const void *const child_iterator_methods[]={iterator_query,iterator_add,iterator_drop,
    not_implemented,not_implemented,not_implemented,iterator_current,iterator_has,iterator_next,not_implemented};
static HRESULT WINAPI children_first(visual_private *self,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    INT count;
    children_count(self,&count);
    struct child_iterator *it=allocate(sizeof(*it)+sizeof(visual *)*count);
    if (!it) return E_OUTOFMEMORY;
    it->methods=child_iterator_methods;
    it->refs=1;
    for (visual *v=self->owner->children;v && it->count<(UINT)count;v=v->next) {
        visual_addref(v);
        it->items[it->count++]=v;
    }
    *out=it;
    return S_OK;
}
static HRESULT WINAPI projected_brush(visual_private *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=self->owner->projection->brush;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI projected_set_brush(visual_private *self,IUnknown *brush)
{
    if (brush) IUnknown_AddRef(brush);
    IUnknown *previous=self->owner->projection->brush;
    self->owner->projection->brush=brush;
    if (previous) IUnknown_Release(previous);
    return S_OK;
}
static HRESULT WINAPI projected_shadow(visual_private *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=self->owner->projection->shadow;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI projected_set_shadow(visual_private *self,IUnknown *shadow)
{
    if (shadow) IUnknown_AddRef(shadow);
    IUnknown *previous=self->owner->projection->shadow;
    self->owner->projection->shadow=shadow;
    if (previous) IUnknown_Release(previous);
    return S_OK;
}
#define CHILD_BASE(query) query,private_addref,private_release,not_implemented,not_implemented,not_implemented
static const void *const projected_container_methods[]={CHILD_BASE(private_query),projected_children};
static const void *const projected_shadow_methods[]={CHILD_BASE(private_query),projected_shadow,projected_set_shadow};
static const void *const projected_sprite_methods[]={CHILD_BASE(private_query),projected_brush,projected_set_brush};
static const void *const projected_collection_methods[]={CHILD_BASE(children_query),children_count,
    children_above,children_bottom,children_top,children_below,children_remove,children_clear};
static const void *const projected_iterable_methods[]={CHILD_BASE(children_query),children_first};
#undef CHILD_BASE
