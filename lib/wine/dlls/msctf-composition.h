/* SPDX-License-Identifier: LGPL-2.1-or-later
 * A transitory context has at most one active browser composition. Keep
 * the same view until commit/cancel. Every update replaces that run. */
static BOOL update_composition(Context *ctx,const WCHAR *text,ULONG size,ULONG caret,BOOL preview)
{
    ITfContextOwnerCompositionSink *sink=ctx->composition_sink;
    if (!sink || !ctx->manager || ctx->busy || caret>size) return FALSE;
    if (!size && !ctx->active) return FALSE;
    BOOL applied=FALSE;
    ctx->busy=TRUE;
    if (!ctx->active) {
        ITfCompositionView *view=new_composition(ctx);
        if (!view) goto done;
        BOOL accepted=FALSE;
        HRESULT hr=ITfContextOwnerCompositionSink_OnStartComposition(sink,view,&accepted);
        if (FAILED(hr) || !accepted || !ctx->manager) {
            ITfCompositionView_Release(view);
            goto done;
        }
        ctx->active=view;
    }
    Range *run=active_range(ctx);
    applied=SUCCEEDED(replace_text(ctx,run->anchorStart,run->anchorEnd,text,size));
    if (applied) {
        ctx->sel_start=ctx->sel_end=run->anchorStart+(preview ? caret : size);
        ctx->selection_changed=TRUE;
    }
    ctx->composing=preview && size && applied;
    if (ctx->composing) {
        ITfCompositionView *view=ctx->active;
        ITfCompositionView_AddRef(view);
        ITfContextOwnerCompositionSink_OnUpdateComposition(sink,view,NULL);
        ITfCompositionView_Release(view);
    } else {
        ITfCompositionView *view=ctx->active;
        ctx->active=NULL;
        ITfContextOwnerCompositionSink_OnEndComposition(sink,view);
        ITfCompositionView_Release(view);
    }
    notify_edit(ctx);
done:
    drain_edits(ctx);
    ctx->busy=FALSE;
    return applied;
}

static Context *composition_context(ITfContextOwnerCompositionServices *iface)
{ return CONTAINING_RECORD(iface,Context,compositions); }
static HRESULT WINAPI compositions_query(ITfContextOwnerCompositionServices *iface,REFIID iid,void **out)
{ return context_query(&composition_context(iface)->ITfContext_iface,iid,out); }
static ULONG WINAPI compositions_add(ITfContextOwnerCompositionServices *iface)
{ return Context_AddRef(&composition_context(iface)->ITfContext_iface); }
static ULONG WINAPI compositions_release(ITfContextOwnerCompositionServices *iface)
{ return Context_Release(&composition_context(iface)->ITfContext_iface); }

/* Only the browser text service can start and own an IME composition.
 * The application can enumerate and terminate it on focus loss. */
static HRESULT WINAPI start_composition(ITfContextOwnerCompositionServices *iface,TfEditCookie ec,ITfRange *range,
                                       ITfCompositionSink *sink,ITfComposition **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI take_composition(ITfContextOwnerCompositionServices *iface,TfEditCookie ec,ITfCompositionView *view,
                                      ITfCompositionSink *sink,ITfComposition **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    return E_NOTIMPL;
}

static HRESULT list_compositions(Context *ctx,Range *range,IEnumITfCompositionView **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    References *items=allocate_refs(1);
    if (!items) return E_OUTOFMEMORY;
    Range *run=active_range(ctx);
    if (run && (!range || (range->anchorEnd>=run->anchorStart && range->anchorStart<=run->anchorEnd)))
        add_ref(items,ctx->active);
    return IEnumITfCompositionView_create(items,0,out);
}

static HRESULT WINAPI enum_compositions(ITfContextOwnerCompositionServices *iface,IEnumITfCompositionView **out)
{ return list_compositions(composition_context(iface),NULL,out); }

static HRESULT WINAPI find_composition(ITfContextOwnerCompositionServices *iface,TfEditCookie ec,
                                      ITfRange *range,IEnumITfCompositionView **out)
{
    Context *ctx=composition_context(iface);
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    Range *r=owned_range(ctx,range);
    if (!r) return TF_E_NOTOWNEDRANGE;
    return list_compositions(ctx,r,out);
}

static HRESULT WINAPI terminate_composition(ITfContextOwnerCompositionServices *iface,ITfCompositionView *view)
{
    Context *ctx=composition_context(iface);
    if (view && view!=ctx->active) return E_INVALIDARG;
    if (!ctx->active) return S_OK;
    if (ctx->busy) return TF_E_LOCKED;
    Context_AddRef(&ctx->ITfContext_iface);
    BOOL ended=update_composition(ctx,NULL,0,0,FALSE);
    Context_Release(&ctx->ITfContext_iface);
    return ended ? S_OK : E_FAIL;
}

static ITfContextOwnerCompositionServicesVtbl composition_methods={
    compositions_query,compositions_add,compositions_release,start_composition,
    enum_compositions,find_composition,take_composition,terminate_composition
};
