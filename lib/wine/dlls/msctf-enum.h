/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Take strong references before the first callback. A sink is free to
 * unsubscribe or change focus from a notification. */
typedef struct {
    ULONG count;
    IUnknown *values[];
} References;

static References *allocate_refs(ULONG count)
{
    References *refs=malloc(sizeof(*refs)+count*sizeof(IUnknown *));
    if (refs) refs->count=0;
    return refs;
}

static void add_ref(References *refs,void *value)
{
    IUnknown *p=value;
    IUnknown_AddRef(p);
    refs->values[refs->count++]=p;
}

static void release_refs(References *refs)
{
    if (!refs) return;
    for (ULONG i=0;i<refs->count;i++) IUnknown_Release(refs->values[i]);
    free(refs);
}

static References *snapshot_sinks(struct list *list)
{
    Sink *item;
    References *refs=allocate_refs(list_count(list));
    if (refs) LIST_FOR_EACH_ENTRY(item,list,Sink,entry) add_ref(refs,item->interfaces.pIUnknown);
    return refs;
}

static HRESULT remove_sink(struct list *list,DWORD cookie)
{
    Sink *item;
    LIST_FOR_EACH_ENTRY(item,list,Sink,entry) if (item->cookie==cookie) {
        free_sink(item);
        return S_OK;
    }
    return CONNECT_E_NOCONNECTION;
}

/* These enumerators have the same methods with different element types. */
#define DEFINE_TF_ENUMERATOR(T,Element) \
typedef struct { T iface; LONG refs; ULONG pos; References *items; } T##Impl; \
static HRESULT T##_create(References *items,ULONG pos,T **out); \
static HRESULT WINAPI T##_query(T *iface,REFIID iid,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_##T)) return E_NOINTERFACE; \
    *out=iface; \
    iface->lpVtbl->AddRef(iface); \
    return S_OK; \
} \
static ULONG WINAPI T##_add(T *iface) { return InterlockedIncrement(&((T##Impl *)iface)->refs); } \
static ULONG WINAPI T##_release(T *iface) \
{ \
    T##Impl *e=(T##Impl *)iface; \
    ULONG n=InterlockedDecrement(&e->refs); \
    if (!n) { release_refs(e->items); free(e); InterlockedDecrement(&objects); } \
    return n; \
} \
static HRESULT WINAPI T##_clone(T *iface,T **out) \
{ \
    T##Impl *e=(T##Impl *)iface; \
    if (!out) return E_POINTER; \
    References *copy=allocate_refs(e->items->count); \
    if (!copy) return E_OUTOFMEMORY; \
    for (ULONG i=0;i<e->items->count;i++) add_ref(copy,e->items->values[i]); \
    return T##_create(copy,e->pos,out); \
} \
static HRESULT WINAPI T##_next(T *iface,ULONG count,Element **out,ULONG *fetched) \
{ \
    T##Impl *e=(T##Impl *)iface; \
    ULONG n=min(count,e->items->count-e->pos); \
    if (count && !out) return E_POINTER; \
    for (ULONG i=0;i<n;i++) { out[i]=(Element *)e->items->values[e->pos++]; out[i]->lpVtbl->AddRef(out[i]); } \
    if (fetched) *fetched=n; \
    return n==count ? S_OK : S_FALSE; \
} \
static HRESULT WINAPI T##_skip(T *iface,ULONG count) \
{ \
    T##Impl *e=(T##Impl *)iface; \
    ULONG n=min(count,e->items->count-e->pos); \
    e->pos+=n; \
    return n==count ? S_OK : S_FALSE; \
} \
static HRESULT WINAPI T##_reset(T *iface) { ((T##Impl *)iface)->pos=0; return S_OK; } \
static HRESULT T##_create(References *items,ULONG pos,T **out) \
{ \
    static T##Vtbl methods={T##_query,T##_add,T##_release,T##_clone,T##_next,T##_reset,T##_skip}; \
    T##Impl *e=malloc(sizeof(*e)); \
    if (!e) { release_refs(items); return E_OUTOFMEMORY; } \
    *e=(T##Impl){{&methods},1,pos,items}; \
    *out=&e->iface; \
    InterlockedIncrement(&objects); \
    return S_OK; \
}

DEFINE_TF_ENUMERATOR(IEnumTfDocumentMgrs,ITfDocumentMgr)
DEFINE_TF_ENUMERATOR(IEnumTfRanges,ITfRange)
DEFINE_TF_ENUMERATOR(IEnumTfContextViews,ITfContextView)
DEFINE_TF_ENUMERATOR(IEnumITfCompositionView,ITfCompositionView)
#undef DEFINE_TF_ENUMERATOR
