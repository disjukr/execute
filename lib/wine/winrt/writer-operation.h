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
