/* SPDX-License-Identifier: LGPL-2.1-or-later */
typedef struct {
    ITfDocumentMgr ITfDocumentMgr_iface;
    ITfCompartmentMgr *compartments;
    ITfSource ITfSource_iface;
    LONG refCount;
    ThreadMgr *thread;  /* weak, cleared when the creating manager goes away */
    struct list entry,TransitoryExtensionSink;
    ITfContext *contextStack[2];
    DWORD id;
    BOOL changing;
} DocumentMgr;

static void DocumentMgr_Destructor(DocumentMgr *doc);
#include "wine-msctf-document.inc"

enum document_event { DOC_INIT,DOC_UNINIT,DOC_PUSH,DOC_POP,DOC_FOCUS };

static void notify_document(ThreadMgr *thread,enum document_event event,ITfDocumentMgr *doc,
                            ITfDocumentMgr *previous,ITfContext *context)
{
    if (!thread) return;
    References *sinks=snapshot_sinks(&thread->ThreadMgrEventSink);
    if (!sinks) return;
    if (doc) ITfDocumentMgr_AddRef(doc);
    for (ULONG i=0;i<sinks->count;i++) {
        ITfThreadMgrEventSink *sink=(ITfThreadMgrEventSink *)sinks->values[i];
        switch (event) {
        case DOC_INIT: ITfThreadMgrEventSink_OnInitDocumentMgr(sink,doc); break;
        case DOC_UNINIT: ITfThreadMgrEventSink_OnUninitDocumentMgr(sink,doc); break;
        case DOC_PUSH: ITfThreadMgrEventSink_OnPushContext(sink,context); break;
        case DOC_POP: ITfThreadMgrEventSink_OnPopContext(sink,context); break;
        case DOC_FOCUS: ITfThreadMgrEventSink_OnSetFocus(sink,doc,previous); break;
        }
    }
    if (doc) ITfDocumentMgr_Release(doc);
    release_refs(sinks);
}

static void disconnect_top(DocumentMgr *doc)
{
    ITfContext *top=doc->contextStack[0];
    doc->contextStack[0]=doc->contextStack[1];
    doc->contextStack[1]=NULL;
    disconnect_context(impl_from_ITfContext(top));
    ITfContext_Release(top);
}

static void DocumentMgr_Destructor(DocumentMgr *doc)
{
    if (doc->thread) list_remove(&doc->entry);
    while (doc->contextStack[0]) disconnect_top(doc);
    free_sinks(&doc->TransitoryExtensionSink);
    CompartmentMgr_Destructor(doc->compartments);
    free(doc);
    InterlockedDecrement(&objects);
}

static HRESULT WINAPI document_query(ITfDocumentMgr *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_ITfDocumentMgr)) *out=iface;
    else if (IsEqualIID(iid,&IID_ITfSource)) *out=&impl_from_ITfDocumentMgr(iface)->ITfSource_iface;
    else if (IsEqualIID(iid,&IID_ITfCompartmentMgr)) *out=impl_from_ITfDocumentMgr(iface)->compartments;
    else return E_NOINTERFACE;
    ITfDocumentMgr_AddRef(iface);
    return S_OK;
}

static HRESULT WINAPI document_context(ITfDocumentMgr *iface,TfClientId id,DWORD flags,IUnknown *store,
                                       ITfContext **out,TfEditCookie *cookie)
{
    if (!out || !cookie || flags) return E_INVALIDARG;
    *out=NULL;
    return new_context(impl_from_ITfDocumentMgr(iface)->id,id,store,out,cookie);
}

static HRESULT WINAPI document_push(ITfDocumentMgr *iface,ITfContext *context)
{
    DocumentMgr *doc=impl_from_ITfDocumentMgr(iface);
    if (doc->changing) return TF_E_LOCKED;
    if (doc->contextStack[1]) return TF_E_STACKFULL;
    if (!context || context->lpVtbl!=&context_methods) return E_INVALIDARG;
    Context *ctx=impl_from_ITfContext(context);
    if (ctx->manager || ctx->document_id!=doc->id) return E_INVALIDARG;
    doc->changing=TRUE;
    ITfDocumentMgr_AddRef(iface);
    ITfContext_AddRef(context);
    if (!doc->contextStack[0]) notify_document(doc->thread,DOC_INIT,iface,NULL,NULL);
    doc->contextStack[1]=doc->contextStack[0];
    doc->contextStack[0]=context;
    ctx->manager=iface;
    notify_document(doc->thread,DOC_PUSH,iface,NULL,context);
    doc->changing=FALSE;
    ITfDocumentMgr_Release(iface);
    return S_OK;
}

static HRESULT WINAPI document_pop(ITfDocumentMgr *iface,DWORD flags)
{
    DocumentMgr *doc=impl_from_ITfDocumentMgr(iface);
    if (doc->changing) return TF_E_LOCKED;
    if (flags && flags!=TF_POPF_ALL) return E_INVALIDARG;
    if (!flags && !doc->contextStack[1]) return E_FAIL;
    if (!doc->contextStack[0]) return S_OK;
    doc->changing=TRUE;
    ITfDocumentMgr_AddRef(iface);
    do {
        notify_document(doc->thread,DOC_POP,iface,NULL,doc->contextStack[0]);
        disconnect_top(doc);
    } while (flags && doc->contextStack[0]);
    if (!doc->contextStack[0]) notify_document(doc->thread,DOC_UNINIT,iface,NULL,NULL);
    doc->changing=FALSE;
    ITfDocumentMgr_Release(iface);
    return S_OK;
}

static HRESULT WINAPI document_unadvise(ITfSource *iface,DWORD cookie)
{
    return remove_sink(&document_from_source(iface)->TransitoryExtensionSink,cookie);
}

static HRESULT WINAPI create_document(ITfThreadMgrEx *iface,ITfDocumentMgr **out)
{
    static ITfDocumentMgrVtbl methods={document_query,DocumentMgr_AddRef,DocumentMgr_Release,
        document_context,document_push,document_pop,DocumentMgr_GetTop,DocumentMgr_GetBase,DocumentMgr_EnumContexts};
    static ITfSourceVtbl source={DocumentMgrSource_QueryInterface,DocumentMgrSource_AddRef,
        DocumentMgrSource_Release,DocumentMgrSource_AdviseSink,document_unadvise};
    if (!out) return E_INVALIDARG;
    *out=NULL;
    DocumentMgr *doc=calloc(1,sizeof(*doc));
    if (!doc) return E_OUTOFMEMORY;
    doc->ITfDocumentMgr_iface.lpVtbl=&methods;
    doc->ITfSource_iface.lpVtbl=&source;
    if (FAILED(attach_compartments(&doc->ITfDocumentMgr_iface,&doc->compartments))) {
        free(doc);
        return E_OUTOFMEMORY;
    }
    doc->thread=impl_from_ITfThreadMgrEx(iface);
    doc->refCount=1;
    doc->id=new_cookie();
    list_init(&doc->TransitoryExtensionSink);
    list_add_head(&doc->thread->documents,&doc->entry);
    InterlockedIncrement(&objects);
    *out=&doc->ITfDocumentMgr_iface;
    return S_OK;
}

static HRESULT WINAPI enum_documents(ITfThreadMgrEx *iface,IEnumTfDocumentMgrs **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    struct list *docs=&impl_from_ITfThreadMgrEx(iface)->documents;
    References *refs=allocate_refs(list_count(docs));
    if (!refs) return E_OUTOFMEMORY;
    DocumentMgr *doc;
    LIST_FOR_EACH_ENTRY(doc,docs,DocumentMgr,entry) add_ref(refs,&doc->ITfDocumentMgr_iface);
    return IEnumTfDocumentMgrs_create(refs,0,out);
}
