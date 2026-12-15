/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Tracking multiple properties yields a VARIANT containing IEnumTfPropertyValue.
 * A composition can cover only part of a transitory document. */
const GUID GUID_PROP_COMPOSING={0xe12ac060,0xaf15,0x11d2,{0xaf,0xc5,0x00,0x10,0x5a,0x27,0x99,0xb5}};

#define TSF_OBJECT(T,Impl,release) \
static HRESULT WINAPI Impl##_query(T *iface,REFIID iid,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_##T)) return E_NOINTERFACE; \
    *out=iface; \
    iface->lpVtbl->AddRef(iface); \
    return S_OK; \
} \
static ULONG WINAPI Impl##_add(T *iface) { return InterlockedIncrement(&((Impl *)iface)->refs); } \
static ULONG WINAPI Impl##_release(T *iface) \
{ \
    Impl *item=(Impl *)iface; \
    ULONG n=InterlockedDecrement(&item->refs); \
    if (!n) { release; free(item); } \
    return n; \
}

#define CONTEXT_OBJECT(T,Impl) TSF_OBJECT(T,Impl,Context_Release(&item->ctx->ITfContext_iface))

typedef struct {
    ITfCompositionView iface;
    LONG refs;
    ITfRange *range;
} CompositionView;
TSF_OBJECT(ITfCompositionView,CompositionView,ITfRange_Release(item->range))

static Range *active_range(Context *ctx)
{
    return ctx->active ? unsafe_impl_from_ITfRange(((CompositionView *)ctx->active)->range) : NULL;
}

typedef struct {
    ITfReadOnlyProperty iface;
    LONG refs;
    Context *ctx;
    ULONG count;
    GUID ids[];
} Properties;
typedef struct {
    IEnumTfPropertyValue iface;
    LONG refs;
    Context *ctx;
    BOOL composing;
    ULONG count,pos;
    GUID ids[];
} PropertyValues;
CONTEXT_OBJECT(ITfReadOnlyProperty,Properties)
CONTEXT_OBJECT(IEnumTfPropertyValue,PropertyValues)

static HRESULT WINAPI values_clone(IEnumTfPropertyValue *iface,IEnumTfPropertyValue **out)
{
    if (!out) return E_POINTER;
    PropertyValues *p=(PropertyValues *)iface;
    SIZE_T bytes=sizeof(*p)+p->count*sizeof(GUID);
    PropertyValues *copy=malloc(bytes);
    if (!copy) return E_OUTOFMEMORY;
    memcpy(copy,p,bytes);
    copy->refs=1;
    Context_AddRef(&copy->ctx->ITfContext_iface);
    *out=&copy->iface;
    return S_OK;
}

static HRESULT WINAPI values_next(IEnumTfPropertyValue *iface,ULONG count,TF_PROPERTYVAL *out,ULONG *fetched)
{
    PropertyValues *p=(PropertyValues *)iface;
    if (!out && count) return E_POINTER;
    ULONG n=min(count,p->count-p->pos);
    for (ULONG i=0;i<n;i++) {
        out[i].guidId=p->ids[p->pos++];
        VARIANT *value=&out[i].varValue;
        *value=(VARIANT){0};
        if (IsEqualGUID(&out[i].guidId,&GUID_PROP_COMPOSING)) {
            V_VT(value)=VT_I4;
            V_I4(value)=p->composing ? 1 : 0;
        }
    }
    if (fetched) *fetched=n;
    return n==count ? S_OK : S_FALSE;
}

static HRESULT WINAPI values_skip(IEnumTfPropertyValue *iface,ULONG count)
{
    PropertyValues *p=(PropertyValues *)iface;
    ULONG n=min(count,p->count-p->pos);
    p->pos+=n;
    return n==count ? S_OK : S_FALSE;
}

static HRESULT WINAPI values_reset(IEnumTfPropertyValue *iface)
{
    ((PropertyValues *)iface)->pos=0;
    return S_OK;
}

static HRESULT WINAPI property_type(ITfReadOnlyProperty *iface,GUID *out)
{
    if (!out) return E_POINTER;
    Properties *p=(Properties *)iface;
    *out=p->count==1 ? p->ids[0] : GUID_NULL;
    return S_OK;
}

static HRESULT enumerate_ranges(Context *ctx,Range *target,BOOL include,IEnumTfRanges **out)
{
    *out=NULL;
    References *items=allocate_refs(3);
    if (!items) return E_OUTOFMEMORY;
    if (include) {
        DWORD start=target ? target->anchorStart : 0, end=target ? target->anchorEnd : ctx->length;
        Range *active=active_range(ctx);
        DWORD cuts[3];
        unsigned count=0;
        if (active && start<active->anchorStart && active->anchorStart<end)
            cuts[count++]=active->anchorStart;
        if (active && start<active->anchorEnd && active->anchorEnd<end && active->anchorEnd!=active->anchorStart)
            cuts[count++]=active->anchorEnd;
        cuts[count++]=end;
        for (unsigned i=0;i<count;i++) {
            ITfRange *range;
            HRESULT hr=Range_Constructor(&ctx->ITfContext_iface,start,cuts[i],&range);
            if (FAILED(hr)) { release_refs(items); return hr; }
            items->values[items->count++]=(IUnknown *)range;
            start=cuts[i];
        }
    }
    return IEnumTfRanges_create(items,0,out);
}

static HRESULT WINAPI property_ranges(ITfReadOnlyProperty *iface,TfEditCookie ec,IEnumTfRanges **out,ITfRange *target)
{
    Context *ctx=((Properties *)iface)->ctx;
    if (!out) return E_INVALIDARG;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    Range *r=owned_range(ctx,target);
    if (target && !r) return TF_E_NOTOWNEDRANGE;
    return enumerate_ranges(ctx,r,r ? r->anchorStart!=r->anchorEnd : !!ctx->length,out);
}

static HRESULT WINAPI property_value(ITfReadOnlyProperty *iface,TfEditCookie ec,ITfRange *range,VARIANT *out)
{
    static IEnumTfPropertyValueVtbl methods={PropertyValues_query,PropertyValues_add,PropertyValues_release,
        values_clone,values_next,values_reset,values_skip};
    Properties *p=(Properties *)iface;
    if (!out) return E_INVALIDARG;
    if (!can_read(p->ctx,ec)) return TF_E_NOLOCK;
    Range *r=owned_range(p->ctx,range);
    if (!r) return TF_E_NOTOWNEDRANGE;
    PropertyValues *values=malloc(sizeof(*values)+p->count*sizeof(GUID));
    if (!values) return E_OUTOFMEMORY;
    values->iface.lpVtbl=&methods;
    values->refs=1;
    values->ctx=p->ctx;
    Context_AddRef(&p->ctx->ITfContext_iface);
    values->pos=0;
    values->count=p->count;
    Range *active=active_range(p->ctx);
    values->composing=p->ctx->composing && active && r->anchorStart>=active->anchorStart && r->anchorEnd<=active->anchorEnd;
    memcpy(values->ids,p->ids,p->count*sizeof(GUID));
    *out=(VARIANT){0};
    V_VT(out)=VT_UNKNOWN;
    V_UNKNOWN(out)=(IUnknown *)&values->iface;
    return S_OK;
}

static HRESULT WINAPI property_context(ITfReadOnlyProperty *iface,ITfContext **out)
{
    if (!out) return E_POINTER;
    *out=&((Properties *)iface)->ctx->ITfContext_iface;
    Context_AddRef(*out);
    return S_OK;
}

static HRESULT WINAPI track_properties(ITfContext *iface,const GUID **ids,ULONG count,
                                       const GUID **app,ULONG app_count,ITfReadOnlyProperty **out)
{
    static ITfReadOnlyPropertyVtbl methods={Properties_query,Properties_add,Properties_release,
        property_type,property_ranges,property_value,property_context};
    if (!out || (!count && !app_count) || (!ids && count) || (!app && app_count) ||
        count>ULONG_MAX-app_count) return E_INVALIDARG;
    *out=NULL;
    Properties *p=malloc(sizeof(*p)+(count+app_count)*sizeof(GUID));
    if (!p) return E_OUTOFMEMORY;
    p->iface.lpVtbl=&methods;
    p->refs=1;
    p->ctx=impl_from_ITfContext(iface);
    p->count=count+app_count;
    for (ULONG i=0;i<p->count;i++) {
        const GUID *id=i<count ? ids[i] : app[i-count];
        if (!id) { free(p); return E_INVALIDARG; }
        p->ids[i]=*id;
    }
    Context_AddRef(iface);
    *out=&p->iface;
    return S_OK;
}

typedef struct {
    ITfEditRecord iface;
    LONG refs;
    Context *ctx;
    BOOL changed,selected;
} EditRecord;
CONTEXT_OBJECT(ITfEditRecord,EditRecord)

static HRESULT WINAPI record_selection(ITfEditRecord *iface,BOOL *changed)
{
    if (!changed) return E_POINTER;
    *changed=((EditRecord *)iface)->selected;
    return S_OK;
}

static HRESULT WINAPI record_updates(ITfEditRecord *iface,DWORD flags,const GUID **ids,ULONG count,IEnumTfRanges **out)
{
    if (!out || (!ids && count)) return E_INVALIDARG;
    EditRecord *record=(EditRecord *)iface;
    BOOL include=!!(flags&TF_GTP_INCL_TEXT);
    for (ULONG i=0;i<count;i++) {
        if (!ids[i]) return E_INVALIDARG;
        if (IsEqualGUID(ids[i],&GUID_PROP_COMPOSING)) include=TRUE;
    }
    return enumerate_ranges(record->ctx,NULL,record->changed && include,out);
}

static ITfEditRecord *new_record(Context *ctx,BOOL changed,BOOL selected)
{
    static ITfEditRecordVtbl methods={EditRecord_query,EditRecord_add,EditRecord_release,
        record_selection,record_updates};
    EditRecord *record=malloc(sizeof(*record));
    if (!record) return NULL;
    *record=(EditRecord){{&methods},1,ctx,changed,selected};
    Context_AddRef(&ctx->ITfContext_iface);
    return &record->iface;
}

#undef CONTEXT_OBJECT
#undef TSF_OBJECT

static HRESULT WINAPI composition_owner(ITfCompositionView *iface,CLSID *clsid)
{
    if (!clsid) return E_POINTER;
    *clsid=GUID_NULL; /* Text from the browser IME has no registered guest TIP. */
    return S_OK;
}

static HRESULT WINAPI composition_range(ITfCompositionView *iface,ITfRange **out)
{
    if (!out) return E_POINTER;
    return ITfRange_Clone(((CompositionView *)iface)->range,out);
}

static ITfCompositionView *new_composition(Context *ctx)
{
    static ITfCompositionViewVtbl methods={CompositionView_query,CompositionView_add,CompositionView_release,
        composition_owner,composition_range};
    CompositionView *view=malloc(sizeof(*view));
    if (!view) return NULL;
    *view=(CompositionView){{&methods},1,NULL};
    if (FAILED(Range_Constructor(&ctx->ITfContext_iface,ctx->sel_start,ctx->sel_end,&view->range))) {
        free(view);
        return NULL;
    }
    return &view->iface;
}
