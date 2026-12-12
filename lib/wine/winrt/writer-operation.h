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

static HRESULT async_operation_UINT32_create(struct data_writer *writer,IInspectable *inner,IInspectable **out)
{
    UINT32 written=0;
    typedef HRESULT (WINAPI *get_results)(IInspectable *,UINT32 *);
    HRESULT status=((get_results *)inner->lpVtbl)[10](inner,&written);
    data_writer_async_complete(writer);
    HRESULT hr=completed_async_create(status,NULL,out);
    if (FAILED(hr)) return hr;
    struct completed_operation *op=(struct completed_operation *)*out;
    op->operation.lpVtbl=&store_vtable.base;
    op->result_type=&store_iid;
    op->count=written;
    return S_OK;
}
