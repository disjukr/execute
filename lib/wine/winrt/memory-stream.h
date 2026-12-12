/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Run Wine's in-memory callbacks synchronously. The returned operation is
 * already complete, including when the callback produced an error. */
static const IID flush_iid={0xcdb5efb3,0x5788,0x509d,{0x9b,0xe1,0x71,0xcc,0xb8,0xa3,0x36,0x2a}};
static const IID stream_read_iid={0xd26b2819,0x897f,0x5c7d,{0x84,0xd6,0x56,0xd7,0x96,0x56,0x14,0x31}};
static const IID stream_write_iid={0xeccb574a,0xc684,0x5572,{0xa6,0x79,0x6b,0x08,0x42,0xcf,0xb5,0x7f}};
static const IID IID_IBufferByteAccess={0x905a0fef,0xbc53,0x11df,{0x8c,0x49,0,0x1e,0x4f,0xc6,0x86,0xda}};
typedef struct IBufferByteAccess { const struct IBufferByteAccessVtbl *lpVtbl; } IBufferByteAccess;
struct IBufferByteAccessVtbl {
    HRESULT (WINAPI *QueryInterface)(IBufferByteAccess *,REFIID,void **);
    ULONG (WINAPI *AddRef)(IBufferByteAccess *);
    ULONG (WINAPI *Release)(IBufferByteAccess *);
    HRESULT (WINAPI *Buffer)(IBufferByteAccess *,BYTE **);
};

static HRESULT WINAPI stream_put_progress(IInspectable *self,IUnknown *progress)
{
    return completed_async_state((struct completed_operation *)self)&COMPLETED_CLOSED ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI stream_get_progress(IInspectable *self,IUnknown **progress)
{
    if (!progress) return E_POINTER;
    *progress=NULL;
    return stream_put_progress(self,NULL);
}

static HRESULT WINAPI stream_results(IInspectable *self,void *out)
{
    struct completed_operation *op=(struct completed_operation *)self;
    if (!out) return E_POINTER;
    if (op->result_type==&stream_read_iid) return completed_get_results(self,out);
    if (completed_async_state(op)&COMPLETED_CLOSED) return E_ILLEGAL_METHOD_CALL;
    if (op->result_type==&flush_iid) *(BOOLEAN *)out=SUCCEEDED(op->error);
    else *(UINT32 *)out=op->count;
    return op->error;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *put_Progress)(IInspectable *,IUnknown *);
    HRESULT (WINAPI *get_Progress)(IInspectable *,IUnknown **);
    HRESULT (WINAPI *put_Completed)(IInspectable *,struct completed_handler *);
    HRESULT (WINAPI *get_Completed)(IInspectable *,struct completed_handler **);
    HRESULT (WINAPI *GetResults)(IInspectable *,void *);
} stream_async_vtable={
    {completed_operation_query,completed_operation_add,completed_operation_release,
     completed_async_iids,completed_async_class,completed_trust},
    stream_put_progress,stream_get_progress,completed_put_completed,completed_get_completed,stream_results
};

typedef HRESULT (*stream_callback)(IUnknown *,IUnknown *,PROPVARIANT *,BOOL);
static HRESULT stream_operation(IUnknown *invoker,IUnknown *params,stream_callback callback,
                                IInspectable **out,const IID *type)
{
    HRESULT hr=completed_async_create(S_OK,NULL,out);
    if (FAILED(hr)) return hr;
    struct completed_operation *op=(struct completed_operation *)*out;
    op->operation.lpVtbl=&stream_async_vtable.base;
    op->result_type=type;
    PROPVARIANT result={0};
    op->error=callback(invoker,params,&result,FALSE);
    if (result.vt==VT_UNKNOWN) op->result=(IInspectable *)result.punkVal;
    else if (result.vt==VT_UI4) op->count=result.ulVal;
    return S_OK;
}

#define async_operation_buffer_uint32_create(a,b,c,d) stream_operation(a,b,c,d,&stream_read_iid)
#define async_operation_uint32_uint32_create(a,b,c,d) stream_operation(a,b,c,d,&stream_write_iid)
#define IRandomAccessStream_Release(p) IUnknown_Release((IUnknown *)(p))
#define IRandomAccessStream_QueryInterface(p,i,o) IUnknown_QueryInterface((IUnknown *)(p),i,o)
#define IBuffer_QueryInterface(p,i,o) IUnknown_QueryInterface((IUnknown *)(p),i,o)
#define IBufferByteAccess_Buffer(p,out) ((p)->lpVtbl->Buffer(p,out))
#define IBufferByteAccess_Release(p) ((p)->lpVtbl->Release(p))
#define IBufferFactory_Create(p,n,out) ((p)->lpVtbl->Create(p,n,out))
#define IBufferFactory_Release(p) ((p)->lpVtbl->Release(p))
#define IOutputStream_QueryInterface(p,i,o) ((p)->lpVtbl->QueryInterface(p,i,o))
#define IOutputStream_Release(p) ((p)->lpVtbl->Release(p))
#define IOutputStream_WriteAsync(p,b,o) ((p)->lpVtbl->WriteAsync(p,b,o))
#define IClosable_Close(p) ((p)->lpVtbl->Close(p))
#define IClosable_Release(p) ((p)->lpVtbl->Release(p))
#define IDataWriter_QueryInterface(p,i,o) ((p)->lpVtbl->QueryInterface(p,i,o))
#define IDataWriter_Release(p) ((p)->lpVtbl->Release(p))
#define IAsyncOperationWithProgress_UINT32_UINT32_Release IInspectable_Release
#define malloc string_alloc
#define IBuffer_put_Length(p,n) ((p)->lpVtbl->put_Length(p,n))
#define IBuffer_get_Length(p,n) ((p)->lpVtbl->get_Length(p,n))
#define IBuffer_get_Capacity(p,n) ((p)->lpVtbl->get_Capacity(p,n))
#define IBuffer_Release(p) IUnknown_Release((IUnknown *)(p))
#define IID_IInspectable property_inspectable
#define IID_IActivationFactory property_factory
#define IID_IUnknown agile_unknown
#define IID_IAgileObject agile_marker
#define IsEqualGUID agile_same_guid
#undef IsEqualIID
#define IsEqualIID agile_same_guid
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define assert(test) ((void)0)
#define calloc property_calloc
#define free string_free
#define realloc(p,n) ((p) ? HeapReAlloc(GetProcessHeap(),0,p,n) : string_alloc(n))
#define memset variant_zero
#define memcpy string_copy
/* The guest memory stream completes writes before returning. Adapt the
 * inner progress operation to the writer's IAsyncOperation<UInt32>. */
static const IID store_iid={0xef60385f,0xbe78,0x584b,{0xaa,0xef,0x78,0x29,0xad,0xa2,0xb0,0xde}};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *put_Completed)(IInspectable *,struct completed_handler *);
    HRESULT (WINAPI *get_Completed)(IInspectable *,struct completed_handler **);
    HRESULT (WINAPI *GetResults)(IInspectable *,void *);
} store_vtable={
    {completed_operation_query,completed_operation_add,completed_operation_release,
     completed_async_iids,completed_async_class,completed_trust},
    completed_put_completed,completed_get_completed,stream_results
};

/* Stream writes have already reached the in-memory backing store. */
static HRESULT stream_flush(IInspectable **out)
{
    HRESULT hr=completed_async_create(S_OK,NULL,out);
    if (FAILED(hr)) return hr;
    struct completed_operation *op=(struct completed_operation *)*out;
    op->operation.lpVtbl=&store_vtable.base;
    op->result_type=&flush_iid;
    return S_OK;
}
