/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct property_animator {
    composition_value value;
    IInspectable *properties,*animation;
    HSTRING name;
};
static void animator_destroy(composition_value *value)
{
    struct property_animator *a=(void *)value;
    if (a->properties) IInspectable_Release(a->properties);
    if (a->animation) IInspectable_Release(a->animation);
    WindowsDeleteString(a->name);
}
static HRESULT WINAPI animator_begin(composition_member *part)
{
    struct property_animator *a=(void *)part->owner;
    return bind_animation(a->properties,a->name,a->animation);
}
static HRESULT WINAPI animator_stop(composition_member *part)
{
    struct property_animator *a=(void *)part->owner;
    return bind_animation(a->properties,a->name,NULL);
}
static HRESULT WINAPI animation_unavailable(composition_member *part,...) { return E_NOTIMPL; }
static const void *const property_animator_methods[]={COMPOSITION_VALUE_METHODS,[6 ... 13]=animation_unavailable,animator_begin,animator_stop};
static HRESULT WINAPI property_connect(composition_member *part,const WCHAR *name,IInspectable *animation,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!name || !*name || !animation) return E_INVALIDARG;
    struct property_animator *a=composition_new(sizeof(*a),L"Windows.UI.Composition.CompositionPropertyAnimator",
        &property_inspectable,property_animator_methods,animator_destroy);
    if (!a) return E_OUTOFMEMORY;
    UINT length=0;
    while (name[length]) length++;
    HRESULT hr=WindowsCreateString(name,length,&a->name);
    if (FAILED(hr)) { value_drop(&a->value.primary); return hr; }
    a->properties=(IInspectable *)part->owner;
    IInspectable_AddRef(a->properties);
    a->animation=animation;
    IInspectable_AddRef(animation);
    *out=(IInspectable *)a;
    return S_OK;
}
static const void *const property_partner_methods[]={value_query,value_retain,value_drop,
    property_connect,animation_unavailable,animation_unavailable};

struct batch_listener {
    struct batch_listener *next;
    IUnknown *handler;
    INT64 token;
};
struct scoped_batch {
    composition_value value;
    struct batch_listener *listeners;
    INT64 next;
    BOOLEAN active,ended,delivered;
    DWORD began,delay;
    guest_compositor *owner;
    struct scoped_batch *next_batch;
};
static void batch_destroy(composition_value *value)
{
    struct scoped_batch *batch=(void *)value;
    struct scoped_batch **slot=&batch->owner->batches;
    while (*slot && *slot!=batch) slot=&(*slot)->next_batch;
    if (*slot) *slot=batch->next_batch;
    IInspectable_Release(&batch->owner->main);
    while (batch->listeners) {
        struct batch_listener *listener=batch->listeners;
        batch->listeners=listener->next;
        IUnknown_Release(listener->handler);
        string_free(listener);
    }
}
static HRESULT WINAPI batch_active(composition_member *part,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=((struct scoped_batch *)part->owner)->active;
    return S_OK;
}
static HRESULT WINAPI batch_ended(composition_member *part,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=((struct scoped_batch *)part->owner)->ended;
    return S_OK;
}
static HRESULT WINAPI batch_end(composition_member *part)
{
    struct scoped_batch *batch=(void *)part->owner;
    if (batch->ended) return (HRESULT)0x8000000e;
    batch->ended=TRUE;
    batch->active=FALSE;
    return S_OK;
}
static HRESULT WINAPI batch_resume(composition_member *part)
{
    struct scoped_batch *batch=(void *)part->owner;
    if (batch->ended || batch->active) return (HRESULT)0x8000000e;
    batch->active=TRUE;
    return S_OK;
}
static HRESULT WINAPI batch_suspend(composition_member *part)
{
    struct scoped_batch *batch=(void *)part->owner;
    if (!batch->active) return (HRESULT)0x8000000e;
    batch->active=FALSE;
    return S_OK;
}
static HRESULT WINAPI batch_listen(composition_member *part,IUnknown *handler,INT64 *token)
{
    if (!token) return E_POINTER;
    if (!handler) return E_INVALIDARG;
    struct scoped_batch *batch=(void *)part->owner;
    struct batch_listener *listener=string_alloc(sizeof(*listener));
    if (!listener) return E_OUTOFMEMORY;
    IUnknown_AddRef(handler);
    *listener=(struct batch_listener){batch->listeners,handler,++batch->next};
    batch->listeners=listener;
    *token=listener->token;
    return S_OK;
}
static HRESULT WINAPI batch_remove(composition_member *part,INT64 token)
{
    struct scoped_batch *batch=(void *)part->owner;
    struct batch_listener **slot=&batch->listeners;
    while (*slot && (*slot)->token!=token) slot=&(*slot)->next;
    if (*slot) {
        struct batch_listener *listener=*slot;
        *slot=listener->next;
        IUnknown_Release(listener->handler);
        string_free(listener);
    }
    return S_OK;
}
static const void *const batch_methods[]={COMPOSITION_VALUE_METHODS,batch_active,batch_ended,
    batch_end,batch_resume,batch_suspend,batch_listen,batch_remove};
static HRESULT WINAPI new_batch(IInspectable *iface,UINT32 type,IInspectable **out)
{
    static const IID id={0x0d00dad0,0xfb07,0x46fd,{0x8c,0x72,0x62,0x80,0xd1,0xa3,0xd1,0xdd}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    if (!type || (type&~7u)) return E_INVALIDARG;
    struct scoped_batch *batch=composition_new(sizeof(*batch),L"Windows.UI.Composition.CompositionScopedBatch",
                                                &id,batch_methods,batch_destroy);
    if (!batch) return E_OUTOFMEMORY;
    batch->active=TRUE;
    batch->began=GetTickCount();
    batch->owner=compositor_object(iface);
    IInspectable_AddRef(&batch->owner->main);
    batch->next_batch=batch->owner->batches;
    batch->owner->batches=batch;
    *out=(IInspectable *)batch;
    return S_OK;
}
static void batch_track(IInspectable *iface,struct retained_animation *animation)
{
    guest_compositor *owner=compositor_object(iface);
    for (struct scoped_batch *b=owner->batches;b;b=b->next_batch) {
        if (!b->active) continue;
        double ms=(GetTickCount()-b->began)+(animation->delay+
            (double)animation->duration*animation->iteration_count)/10000.0;
        if (ms>b->delay) b->delay=ms>0xffffffffu ? 0xffffffffu : (DWORD)ms;
    }
}
/* Deliver once, on the compositor's committing thread. A callback may
 * unsubscribe itself or release any of the other pending batches. */
static void WINAPI complete_batches(IUnknown *inner)
{
    static const IID args_id={0x0d00dad0,0x9464,0x450a,{0xa5,0x62,0x2e,0x26,0x98,0xb0,0xa8,0x12}};
    static const void *const args_methods[]={COMPOSITION_VALUE_METHODS};
    guest_compositor *owner=CONTAINING_RECORD(inner,guest_compositor,inner);
    if (!owner->batches) return;
    IInspectable_AddRef(&owner->main);
    DWORD now=GetTickCount();
    for (;;) {
        struct scoped_batch *b=owner->batches;
        while (b && (!b->ended || b->delivered || now-b->began<b->delay)) b=b->next_batch;
        if (!b) break;
        composition_value *args=composition_new(sizeof(*args),L"Windows.UI.Composition.CompositionBatchCompletedEventArgs",
                                                &args_id,args_methods,NULL);
        if (!args) break;
        value_retain(&b->value.primary);
        b->delivered=TRUE;
        while (b->listeners) {
            struct batch_listener *listener=b->listeners;
            b->listeners=listener->next;
            IUnknown *handler=listener->handler;
            HRESULT (WINAPI *invoke)(IUnknown *,IInspectable *,IInspectable *)=
                (void *)((const void *const *)handler->lpVtbl)[3];
            invoke(handler,(IInspectable *)b,(IInspectable *)args);
            IUnknown_Release(handler);
            string_free(listener);
        }
        value_drop(&args->primary);
        value_drop(&b->value.primary);
    }
    IInspectable_Release(&owner->main);
}
