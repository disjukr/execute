/* SPDX-License-Identifier: LGPL-2.1-or-later
 * IMap<String,ICompositionAnimationBase> for implicit visual animations. */
struct implicit_collection {
    composition_value value;
    struct implicit_entry {
        struct implicit_entry *next;
        HSTRING name;
        IInspectable *animation;
    } *head;
    UINT32 count;
};
static struct implicit_entry **implicit_slot(struct implicit_collection *obj,HSTRING key)
{
    struct implicit_entry **slot=&obj->head;
    while (*slot) {
        INT32 order;
        if (SUCCEEDED(WindowsCompareStringOrdinal(key,(*slot)->name,&order)) && !order) break;
        slot=&(*slot)->next;
    }
    return slot;
}
static void release_implicit_entry(struct implicit_entry *entry)
{
    IInspectable_Release(entry->animation);
    WindowsDeleteString(entry->name);
    string_free(entry);
}
static void clear_implicit(composition_value *value)
{
    struct implicit_collection *obj=(void *)value;
    struct implicit_entry *entry=obj->head;
    obj->head=NULL;
    obj->count=0;
    while (entry) {
        struct implicit_entry *next=entry->next;
        release_implicit_entry(entry);
        entry=next;
    }
}
static HRESULT WINAPI implicit_lookup(composition_member *part,HSTRING key,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct implicit_entry *entry=*implicit_slot((void *)part->owner,key);
    if (!entry) return E_BOUNDS;
    *out=entry->animation;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI implicit_size(composition_member *part,UINT32 *out)
{
    if (!out) return E_POINTER;
    *out=((struct implicit_collection *)part->owner)->count;
    return S_OK;
}
static HRESULT WINAPI implicit_has(composition_member *part,HSTRING key,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=!!*implicit_slot((void *)part->owner,key);
    return S_OK;
}
static HRESULT WINAPI implicit_insert(composition_member *part,HSTRING key,IInspectable *animation,BOOLEAN *replaced)
{
    if (!replaced) return E_POINTER;
    if (!animation || !WindowsGetStringLen(key)) return E_INVALIDARG;
    struct implicit_collection *obj=(void *)part->owner;
    struct implicit_entry **slot=implicit_slot(obj,key),*entry=*slot;
    *replaced=!!entry;
    if (!entry) {
        entry=string_alloc(sizeof(*entry));
        if (!entry) return E_OUTOFMEMORY;
        HRESULT hr=WindowsDuplicateString(key,&entry->name);
        if (FAILED(hr)) { string_free(entry); return hr; }
        entry->next=NULL;
        entry->animation=NULL;
        *slot=entry;
        ++obj->count;
    }
    IInspectable_AddRef(animation);
    IInspectable *old=entry->animation;
    entry->animation=animation;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI implicit_remove(composition_member *part,HSTRING key)
{
    struct implicit_collection *obj=(void *)part->owner;
    struct implicit_entry **slot=implicit_slot(obj,key),*entry=*slot;
    if (!entry) return E_BOUNDS;
    *slot=entry->next;
    --obj->count;
    release_implicit_entry(entry);
    return S_OK;
}
static HRESULT WINAPI implicit_clear(composition_member *part)
{ clear_implicit(part->owner); return S_OK; }
static const void *const implicit_map_methods[]={COMPOSITION_VALUE_METHODS,implicit_lookup,implicit_size,implicit_has,
    value_no_activation,implicit_insert,implicit_remove,implicit_clear};
static HRESULT WINAPI new_implicit(compositor_part *part,IInspectable **out)
{
    static const IID collection={0x0598a3ff,0x0a92,0x4c9d,{0xa4,0x27,0xb2,0x55,0x19,0x25,0x0d,0xbf}};
    static const IID map={0x4ba9aa1d,0x57ac,0x54de,{0xa8,0x07,0xb5,0x2e,0x68,0x9b,0xfc,0x04}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    composition_value *obj=composition_new(sizeof(struct implicit_collection),
        L"Windows.UI.Composition.ImplicitAnimationCollection",&collection,animation_marker,clear_implicit);
    if (!obj) return E_OUTOFMEMORY;
    obj->secondary=(composition_member){implicit_map_methods,obj,&map};
    *out=(IInspectable *)obj;
    return S_OK;
}
