/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Transitory edit contexts, where TSF owns the text, and the application
 * renders the composition and consumes committed ranges. */
static const IID owner_iid={0xaa80e80c,0x2021,0x11d2,{0x93,0xe0,0x00,0x60,0xb0,0x67,0xb8,0x6e}};

/* ITfContextOwner is missing from the MinGW msctf.h. */
typedef struct Owner Owner;
struct Owner {
    const struct {
        IUnknownVtbl base;
        HRESULT (WINAPI *GetACPFromPoint)(Owner *,const POINT *,DWORD,LONG *);
        HRESULT (WINAPI *GetTextExt)(Owner *,LONG,LONG,RECT *,BOOL *);
        HRESULT (WINAPI *GetScreenExt)(Owner *,RECT *);
        HRESULT (WINAPI *GetStatus)(Owner *,TF_STATUS *);
        HRESULT (WINAPI *GetWnd)(Owner *,HWND *);
        HRESULT (WINAPI *GetAttribute)(Owner *,REFGUID,VARIANT *);
    } *lpVtbl;
};

typedef struct {
    ITfContext ITfContext_iface;
    ITfCompartmentMgr *compartments;
    ITfSource source;
    ITfContextView view;
    ITfContextOwnerCompositionServices compositions;
    ITfCompositionView *active;
    LONG refCount;
    ITfDocumentMgr *manager; /* weak while on the document stack */
    DWORD document_id;
    TfClientId client,editing;
    TfEditCookie store_cookie,edit_cookie;
    DWORD flags;
    ITfContextOwnerCompositionSink *composition_sink;
    struct list owners,edit_sinks,ranges,pending,timer_entry;
    UINT_PTR timer;
    WCHAR *text;
    DWORD length,capacity,sel_start,sel_end;
    TF_SELECTIONSTYLE selection;
    BOOL busy,changed,selection_changed,composing;
} Context;

static Context *impl_from_ITfContext(ITfContext *iface)
{ return CONTAINING_RECORD(iface,Context,ITfContext_iface); }
static Context *context_from_source(ITfSource *source)
{ return CONTAINING_RECORD(source,Context,source); }
static Context *context_from_view(ITfContextView *view)
{ return CONTAINING_RECORD(view,Context,view); }

static void Context_Destructor(Context *ctx);
#include "wine-msctf-context.inc"

static BOOL can_read(Context *ctx,TfEditCookie cookie)
{
    return ctx->manager && cookie && (cookie==ctx->store_cookie || cookie==ctx->edit_cookie);
}

static BOOL can_write(Context *ctx,TfEditCookie cookie)
{
    return can_read(ctx,cookie) && (cookie==ctx->store_cookie || (ctx->flags&TF_ES_READWRITE)==TF_ES_READWRITE);
}

#include "msctf-range.h"
#include "msctf-properties.h"

static HRESULT WINAPI context_query(ITfContext *iface,REFIID iid,void **out)
{
    Context *ctx=impl_from_ITfContext(iface);
    if (!out) return E_POINTER;
    *out=NULL;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_ITfContext)) *out=iface;
    else if (IsEqualIID(iid,&IID_ITfSource)) *out=&ctx->source;
    else if (IsEqualIID(iid,&IID_ITfCompartmentMgr)) *out=ctx->compartments;
    else if (IsEqualIID(iid,&IID_ITfContextOwnerCompositionServices) || IsEqualIID(iid,&IID_ITfContextComposition))
        *out=&ctx->compositions;
    else return E_NOINTERFACE;
    ITfContext_AddRef(iface);
    return S_OK;
}

static HRESULT WINAPI context_advise(ITfSource *iface,REFIID iid,IUnknown *obj,DWORD *cookie)
{
    Context *ctx=context_from_source(iface);
    if (!iid || !obj || !cookie) return E_INVALIDARG;
    *cookie=TF_INVALID_COOKIE;
    if (IsEqualIID(iid,&owner_iid)) {
        if (!list_empty(&ctx->owners)) return CONNECT_E_ADVISELIMIT;
        return advise_sink(&ctx->owners,iid,0,obj,cookie);
    }
    if (IsEqualIID(iid,&IID_ITfTextEditSink)) return advise_sink(&ctx->edit_sinks,iid,0,obj,cookie);
    return CONNECT_E_CANNOTCONNECT;
}

static HRESULT WINAPI context_unadvise(ITfSource *iface,DWORD cookie)
{
    Context *ctx=context_from_source(iface);
    if (remove_sink(&ctx->owners,cookie)==S_OK) return S_OK;
    return remove_sink(&ctx->edit_sinks,cookie);
}

static Owner *get_owner(Context *ctx)
{
    struct list *head=list_head(&ctx->owners);
    if (!head) return NULL;
    IUnknown *owner=LIST_ENTRY(head,Sink,entry)->interfaces.pIUnknown;
    IUnknown_AddRef(owner);
    return (Owner *)owner;
}

static HRESULT WINAPI context_status(ITfContext *iface,TF_STATUS *status)
{
    if (!status) return E_INVALIDARG;
    Owner *owner=get_owner(impl_from_ITfContext(iface));
    if (!owner) {
        *status=(TF_STATUS){0,TS_SS_TRANSITORY|TS_SS_NOHIDDENTEXT};
        return S_OK;
    }
    HRESULT hr=owner->lpVtbl->GetStatus(owner,status);
    IUnknown_Release((IUnknown *)owner);
    return hr;
}

static HRESULT WINAPI view_query(ITfContextView *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_ITfContextView)) return E_NOINTERFACE;
    *out=iface;
    ITfContextView_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI view_add(ITfContextView *iface)
{ return Context_AddRef(&context_from_view(iface)->ITfContext_iface); }
static ULONG WINAPI view_release(ITfContextView *iface)
{ return Context_Release(&context_from_view(iface)->ITfContext_iface); }

static HRESULT WINAPI view_point(ITfContextView *iface,TfEditCookie ec,const POINT *pt,DWORD flags,ITfRange **out)
{
    Context *ctx=context_from_view(iface);
    if (!out || !pt) return E_INVALIDARG;
    *out=NULL;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    Owner *owner=get_owner(ctx);
    if (!owner) return TF_E_NOLAYOUT;
    LONG start;
    HRESULT hr=owner->lpVtbl->GetACPFromPoint(owner,pt,flags,&start);
    IUnknown_Release((IUnknown *)owner);
    if (FAILED(hr)) return hr;
    if (start<0 || (DWORD)start>ctx->length) return TF_E_INVALIDPOINT;
    return Range_Constructor(&ctx->ITfContext_iface,start,start,out);
}

static HRESULT WINAPI view_text(ITfContextView *iface,TfEditCookie ec,ITfRange *range,RECT *rect,BOOL *clipped)
{
    Context *ctx=context_from_view(iface);
    if (!rect || !clipped) return E_INVALIDARG;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    Range *r=owned_range(ctx,range);
    if (!r) return TF_E_NOTOWNEDRANGE;
    Owner *owner=get_owner(ctx);
    if (!owner) return TF_E_NOLAYOUT;
    HRESULT hr=owner->lpVtbl->GetTextExt(owner,r->anchorStart,r->anchorEnd,rect,clipped);
    IUnknown_Release((IUnknown *)owner);
    return hr;
}
static HRESULT WINAPI view_screen(ITfContextView *iface,RECT *rect)
{
    if (!rect) return E_INVALIDARG;
    Owner *owner=get_owner(context_from_view(iface));
    if (!owner) return TF_E_NOLAYOUT;
    HRESULT hr=owner->lpVtbl->GetScreenExt(owner,rect);
    IUnknown_Release((IUnknown *)owner);
    return hr;
}
static HRESULT WINAPI view_hwnd(ITfContextView *iface,HWND *out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    Owner *owner=get_owner(context_from_view(iface));
    if (!owner) return S_OK;
    HRESULT hr=owner->lpVtbl->GetWnd(owner,out);
    IUnknown_Release((IUnknown *)owner);
    return hr;
}

static HRESULT WINAPI active_view(ITfContext *iface,ITfContextView **out)
{
    if (!out) return E_INVALIDARG;
    *out=&impl_from_ITfContext(iface)->view;
    ITfContextView_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI enumerate_views(ITfContext *iface,IEnumTfContextViews **out)
{
    if (!out) return E_INVALIDARG;
    References *items=allocate_refs(1);
    if (!items) return E_OUTOFMEMORY;
    add_ref(items,&impl_from_ITfContext(iface)->view);
    return IEnumTfContextViews_create(items,0,out);
}

static HRESULT WINAPI get_selection(ITfContext *iface,TfEditCookie ec,ULONG index,ULONG count,TF_SELECTION *out,ULONG *fetched)
{
    Context *ctx=impl_from_ITfContext(iface);
    if (!fetched || (count && !out)) return E_INVALIDARG;
    *fetched=0;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    if (!count) return S_OK;
    if (index && index!=TF_DEFAULT_SELECTION) return S_FALSE;
    HRESULT hr=Range_Constructor(iface,ctx->sel_start,ctx->sel_end,&out->range);
    if (FAILED(hr)) return hr;
    out->style=ctx->selection;
    *fetched=1;
    return count>1 ? S_FALSE : S_OK;
}

static HRESULT WINAPI set_selection(ITfContext *iface,TfEditCookie ec,ULONG count,const TF_SELECTION *selection)
{
    Context *ctx=impl_from_ITfContext(iface);
    if (count!=1 || !selection) return E_INVALIDARG;
    if (!can_write(ctx,ec)) return TF_E_NOLOCK;
    Range *r=owned_range(ctx,selection->range);
    if (!r) return TF_E_NOTOWNEDRANGE;
    ctx->sel_start=r->anchorStart;
    ctx->sel_end=r->anchorEnd;
    ctx->selection=selection->style;
    ctx->selection_changed=TRUE;
    return S_OK;
}

static HRESULT WINAPI context_start(ITfContext *iface,TfEditCookie ec,ITfRange **out)
{
    if (!out) return E_INVALIDARG;
    if (!can_read(impl_from_ITfContext(iface),ec)) return TF_E_NOLOCK;
    return Range_Constructor(iface,0,0,out);
}

static HRESULT WINAPI context_end(ITfContext *iface,TfEditCookie ec,ITfRange **out)
{
    Context *ctx=impl_from_ITfContext(iface);
    if (!out) return E_INVALIDARG;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    return Range_Constructor(iface,ctx->length,ctx->length,out);
}

typedef struct {
    struct list entry;
    ITfEditSession *session;
    TfClientId client;
    DWORD flags;
} Edit;

static void release_edit(Edit *edit)
{
    ITfEditSession_Release(edit->session);
    free(edit);
}

static void notify_edit(Context *ctx)
{
    if (!ctx->changed && !ctx->selection_changed) return;
    BOOL changed=ctx->changed,selected=ctx->selection_changed;
    ctx->changed=ctx->selection_changed=FALSE;
    if (list_empty(&ctx->edit_sinks) || !ctx->manager) return;
    ITfEditRecord *record=new_record(ctx,changed,selected);
    if (!record) return;
    ctx->flags=TF_ES_READ;
    ctx->edit_cookie=new_cookie();
    References *sinks=snapshot_sinks(&ctx->edit_sinks);
    if (sinks) {
        for (ULONG i=0;i<sinks->count && ctx->manager;i++) {
            ITfTextEditSink *sink=(ITfTextEditSink *)sinks->values[i];
            ITfTextEditSink_OnEndEdit(sink,&ctx->ITfContext_iface,ctx->edit_cookie,record);
        }
        release_refs(sinks);
    }
    ctx->edit_cookie=ctx->flags=0;
    ITfEditRecord_Release(record);
}

static HRESULT do_edit(Context *ctx,ITfEditSession *session,TfClientId client,DWORD flags)
{
    ctx->editing=client;
    ctx->flags=flags;
    ctx->edit_cookie=new_cookie();
    HRESULT hr=ITfEditSession_DoEditSession(session,ctx->edit_cookie);
    ctx->edit_cookie=ctx->flags=ctx->editing=0;
    notify_edit(ctx);
    return hr;
}

/* A callback can request another edit, but cannot reenter the current
 * write lock. Service such requests only after all sinks have returned. */
static void drain_edits(Context *ctx)
{
    while (!list_empty(&ctx->pending) && ctx->manager) {
        Edit *edit=LIST_ENTRY(list_head(&ctx->pending),Edit,entry);
        list_remove(&edit->entry);
        do_edit(ctx,edit->session,edit->client,edit->flags);
        release_edit(edit);
    }
}

static void cancel_timer(Context *ctx)
{
    if (!ctx->timer) return;
    list_remove(&ctx->timer_entry);
    KillTimer(NULL,ctx->timer);
    ctx->timer=0;
}

static void CALLBACK edit_timer(HWND hwnd,UINT message,UINT_PTR timer,DWORD time)
{
    ThreadMgr *thread=TlsGetValue(tlsIndex);
    if (!thread) return;
    Context *ctx;
    LIST_FOR_EACH_ENTRY(ctx,&thread->timers,Context,timer_entry) {
        if (ctx->timer!=timer) continue;
        if (ctx->busy) return;
        cancel_timer(ctx);
        Context_AddRef(&ctx->ITfContext_iface);
        ctx->busy=TRUE;
        drain_edits(ctx);
        ctx->busy=FALSE;
        Context_Release(&ctx->ITfContext_iface);
        return;
    }
}

static HRESULT WINAPI request_edit(ITfContext *iface,TfClientId client,ITfEditSession *session,DWORD flags,HRESULT *result)
{
    Context *ctx=impl_from_ITfContext(iface);
    if (!result) return E_INVALIDARG;
    *result=E_FAIL;
    if (!session || !(flags&TF_ES_READ) || ((flags&TF_ES_SYNC) && (flags&TF_ES_ASYNC))) return E_INVALIDARG;
    if (!ctx->manager) return TF_E_DISCONNECTED;
    if ((flags&TF_ES_READWRITE)==TF_ES_READWRITE) {
        TF_STATUS status;
        HRESULT hr=context_status(iface,&status);
        if (FAILED(hr)) return hr;
        if (status.dwDynamicFlags&TS_SD_READONLY) { *result=TS_E_READONLY; return S_OK; }
    }
    if (ctx->busy && (flags&TF_ES_SYNC)) { *result=TF_E_SYNCHRONOUS; return S_OK; }
    if (ctx->busy || (flags&TF_ES_ASYNC)) {
        Edit *edit=malloc(sizeof(*edit));
        if (!edit) return E_OUTOFMEMORY;
        if (!ctx->busy && !ctx->timer) {
            ThreadMgr *thread=TlsGetValue(tlsIndex);
            if (!thread || !(ctx->timer=SetTimer(NULL,0,USER_TIMER_MINIMUM,edit_timer))) {
                free(edit);
                return E_FAIL;
            }
            list_add_tail(&thread->timers,&ctx->timer_entry);
        }
        edit->session=session;
        edit->client=client;
        edit->flags=flags;
        ITfEditSession_AddRef(session);
        list_add_tail(&ctx->pending,&edit->entry);
        *result=TF_S_ASYNC;
        return S_OK;
    }
    Context_AddRef(iface);
    ctx->busy=TRUE;
    *result=do_edit(ctx,session,client,flags);
    drain_edits(ctx);
    ctx->busy=FALSE;
    Context_Release(iface);
    return S_OK;
}

static HRESULT WINAPI in_write_session(ITfContext *iface,TfClientId client,BOOL *out)
{
    if (!out) return E_INVALIDARG;
    Context *ctx=impl_from_ITfContext(iface);
    *out=ctx->editing==client && (ctx->flags&TF_ES_READWRITE)==TF_ES_READWRITE;
    return S_OK;
}

#include "msctf-composition.h"

static void disconnect_context(Context *ctx)
{
    if (ctx->active) {
        ITfCompositionView *active=ctx->active;
        ctx->active=NULL;
        ITfCompositionView_Release(active);
    }
    ctx->manager=NULL;
    cancel_timer(ctx);
    while (!list_empty(&ctx->pending)) {
        Edit *edit=LIST_ENTRY(list_head(&ctx->pending),Edit,entry);
        list_remove(&edit->entry);
        release_edit(edit);
    }
    ctx->composing=FALSE;
}

static void Context_Destructor(Context *ctx)
{
    disconnect_context(ctx);
    free_sinks(&ctx->owners);
    free_sinks(&ctx->edit_sinks);
    if (ctx->composition_sink) ITfContextOwnerCompositionSink_Release(ctx->composition_sink);
    if (ctx->text) free(ctx->text);
    CompartmentMgr_Destructor(ctx->compartments);
    free(ctx);
    InterlockedDecrement(&objects);
}

static ITfContextVtbl context_methods={
    context_query,Context_AddRef,Context_Release,request_edit,in_write_session,get_selection,set_selection,
    context_start,context_end,active_view,enumerate_views,context_status,Context_GetProperty,Context_GetAppProperty,
    track_properties,Context_EnumProperties,Context_GetDocumentMgr,Context_CreateRangeBackup
};

static HRESULT new_context(DWORD document,TfClientId client,IUnknown *store,ITfContext **out,TfEditCookie *cookie)
{
    static ITfSourceVtbl source={ContextSource_QueryInterface,ContextSource_AddRef,
        ContextSource_Release,context_advise,context_unadvise};
    static ITfContextViewVtbl view={view_query,view_add,view_release,view_point,view_text,view_screen,view_hwnd};
    ITfContextOwnerCompositionSink *sink=NULL;
    if (store && FAILED(IUnknown_QueryInterface(store,&IID_ITfContextOwnerCompositionSink,(void **)&sink)))
        return E_NOTIMPL; /* A full application-owned ITextStoreACP needs a different lock protocol. */
    Context *ctx=calloc(1,sizeof(*ctx));
    if (!ctx || FAILED(attach_compartments(&ctx->ITfContext_iface,&ctx->compartments))) {
        if (ctx) free(ctx);
        if (sink) ITfContextOwnerCompositionSink_Release(sink);
        return E_OUTOFMEMORY;
    }
    ctx->ITfContext_iface.lpVtbl=&context_methods;
    ctx->source.lpVtbl=&source;
    ctx->view.lpVtbl=&view;
    ctx->compositions.lpVtbl=&composition_methods;
    ctx->refCount=1;
    ctx->document_id=document;
    ctx->client=client;
    ctx->composition_sink=sink;
    ctx->selection.ase=TF_AE_END;
    list_init(&ctx->owners);
    list_init(&ctx->edit_sinks);
    list_init(&ctx->ranges);
    list_init(&ctx->pending);
    InterlockedIncrement(&objects);
    *cookie=ctx->store_cookie=new_cookie();
    *out=&ctx->ITfContext_iface;
    return S_OK;
}
