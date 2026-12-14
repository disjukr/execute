/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Mutable IVector storage for composition objects. */
struct composition_vector {
    composition_value value;
    IInspectable **items;
    UINT32 size,capacity;
};
static void vector_destroy(composition_value *value)
{
    struct composition_vector *obj=(void *)value;
    for (UINT i=0;i<obj->size;i++) IInspectable_Release(obj->items[i]);
    if (obj->items) string_free(obj->items);
}
static HRESULT WINAPI vector_at(composition_member *part,UINT32 index,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct composition_vector *obj=(void *)part->owner;
    if (index>=obj->size) return E_BOUNDS;
    *out=obj->items[index];
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI vector_size(composition_member *part,UINT32 *out)
{
    if (!out) return E_POINTER;
    *out=((struct composition_vector *)part->owner)->size;
    return S_OK;
}
static HRESULT WINAPI vector_index(composition_member *part,IInspectable *item,UINT32 *index,BOOLEAN *found)
{
    if (!index || !found) return E_POINTER;
    struct composition_vector *obj=(void *)part->owner;
    *index=0;
    *found=FALSE;
    for (UINT i=0;i<obj->size;++i)
        if (item==obj->items[i]) { *index=i; *found=TRUE; break; }
    return S_OK;
}
static HRESULT WINAPI vector_set(composition_member *part,UINT32 index,IInspectable *item)
{
    struct composition_vector *obj=(void *)part->owner;
    if (index>=obj->size) return E_BOUNDS;
    if (!item) return E_INVALIDARG;
    IInspectable_AddRef(item);
    IInspectable *old=obj->items[index];
    obj->items[index]=item;
    IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI vector_insert(composition_member *part,UINT32 index,IInspectable *item)
{
    struct composition_vector *obj=(void *)part->owner;
    if (index>obj->size) return E_BOUNDS;
    if (!item) return E_INVALIDARG;
    if (obj->size==obj->capacity) {
        if (obj->capacity>UINT_MAX/2) return E_OUTOFMEMORY;
        UINT32 cap=obj->capacity ? obj->capacity*2 : 4;
        IInspectable **items=string_alloc(cap*sizeof(*items));
        if (!items) return E_OUTOFMEMORY;
        for (UINT i=0;i<obj->size;i++) items[i]=obj->items[i];
        if (obj->items) string_free(obj->items);
        obj->items=items;
        obj->capacity=cap;
    }
    IInspectable_AddRef(item);
    for (UINT i=obj->size;i>index;--i) obj->items[i]=obj->items[i-1];
    obj->items[index]=item;
    ++obj->size;
    return S_OK;
}
static HRESULT WINAPI vector_remove(composition_member *part,UINT32 index)
{
    struct composition_vector *obj=(void *)part->owner;
    if (index>=obj->size) return E_BOUNDS;
    IInspectable *old=obj->items[index];
    for (UINT i=index+1;i<obj->size;i++) obj->items[i-1]=obj->items[i];
    --obj->size;
    IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI vector_append(composition_member *part,IInspectable *item)
{ return vector_insert(part,((struct composition_vector *)part->owner)->size,item); }
static HRESULT WINAPI vector_pop(composition_member *part)
{ return vector_remove(part,((struct composition_vector *)part->owner)->size-1); }
static HRESULT WINAPI vector_clear(composition_member *part)
{
    struct composition_vector *obj=(void *)part->owner;
    while (obj->size) vector_pop(part);
    return S_OK;
}
static HRESULT WINAPI vector_many(composition_member *part,UINT32 start,UINT32 capacity,IInspectable **items,UINT32 *out)
{
    if (!out || (capacity && !items)) return E_POINTER;
    struct composition_vector *obj=(void *)part->owner;
    *out=0;
    if (start>obj->size) return E_BOUNDS;
    while (start<obj->size && *out<capacity) {
        IInspectable *item=obj->items[start++];
        IInspectable_AddRef(item);
        items[(*out)++]=item;
    }
    return S_OK;
}
static HRESULT WINAPI vector_replace(composition_member *part,UINT32 size,IInspectable **items)
{
    if (size && !items) return E_POINTER;
    struct composition_vector *obj=(void *)part->owner;
    for (UINT i=0;i<size;i++) if (!items[i]) return E_INVALIDARG;
    IInspectable **copy=size ? string_alloc(size*sizeof(*copy)) : NULL;
    if (size && !copy) return E_OUTOFMEMORY;
    for (UINT i=0;i<size;i++) { copy[i]=items[i]; IInspectable_AddRef(copy[i]); }
    IInspectable **old=obj->items;
    UINT32 old_size=obj->size;
    obj->items=copy;
    obj->size=obj->capacity=size;
    for (UINT i=0;i<old_size;i++) IInspectable_Release(old[i]);
    if (old) string_free(old);
    return S_OK;
}
static const void *const composition_vector_methods[]={COMPOSITION_VALUE_METHODS,vector_at,vector_size,
    value_no_activation,vector_index,vector_set,vector_insert,vector_remove,vector_append,vector_pop,
    vector_clear,vector_many,vector_replace};
static HRESULT create_composition_vector(const IID *id,const WCHAR *name,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=composition_new(sizeof(struct composition_vector),name,id,composition_vector_methods,vector_destroy);
    return *out ? S_OK : E_OUTOFMEMORY;
}
