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

DEFINE_IINSPECTABLE_(writer_close,IClosable,struct data_writer,writer_from_close,
                     IClosable_iface,&impl->IDataWriter_iface)

static HRESULT WINAPI writer_close_Close(IClosable *iface)
{
    struct data_writer *writer=writer_from_close(iface);
    if (writer->closed) return S_OK;
    writer->closed=TRUE;
    IOutputStream *stream=writer->stream;
    writer->stream=NULL;
    if (!stream) return S_OK;
    IClosable *closable=NULL;
    HRESULT hr=IOutputStream_QueryInterface(stream,&IID_IClosable,(void **)&closable);
    if (SUCCEEDED(hr)) {
        hr=IClosable_Close(closable);
        IClosable_Release(closable);
    }
    IOutputStream_Release(stream);
    return hr;
}

static const struct IClosableVtbl writer_close_vtbl={
    writer_close_QueryInterface,writer_close_AddRef,writer_close_Release,
    writer_close_GetIids,writer_close_GetRuntimeClassName,writer_close_GetTrustLevel,
    writer_close_Close
};
