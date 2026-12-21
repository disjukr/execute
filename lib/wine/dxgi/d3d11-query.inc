/* D3D11 immediate-context event and timestamp queries.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct browser_query {
    ID3D11Query iface;
    LONG refs;
    ID3D11Device *device;
    struct wined3d_private_store private_store;
    D3D11_QUERY_DESC desc;
    UINT id;
    BOOL begun,issued;
    HRESULT status;
};
static LONG last_query;
static struct browser_query *d3d_query_impl(ID3D11Query *q) { return (struct browser_query *)q; }
static HRESULT WINAPI d3d_query_QueryInterface(ID3D11Query *q,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild) &&
        !IsEqualGUID(iid,&IID_ID3D11Asynchronous) && !IsEqualGUID(iid,&IID_ID3D11Query)) return E_NOINTERFACE;
    ID3D11Query_AddRef(q);
    *out=q;
    return S_OK;
}
static ULONG WINAPI d3d_query_AddRef(ID3D11Query *q)
{
    return InterlockedIncrement(&d3d_query_impl(q)->refs);
}
static UINT d3d_query_call(struct browser_query *q,UINT operation,UINT64 *data)
{
    return gfx_call((struct gfx_request){.command=GFX_QUERY,.resource=q->id,.width=q->desc.Query,
        .height=operation,.bytes=data ? sizeof(*data) : 0,.address=(UINT_PTR)data});
}
static ULONG WINAPI d3d_query_Release(ID3D11Query *iface)
{
    struct browser_query *q=d3d_query_impl(iface);
    ULONG refs=InterlockedDecrement(&q->refs);
    if (!refs) {
        if (q->issued) d3d_query_call(q,3,NULL);
        wined3d_private_store_cleanup(&q->private_store);
        ID3D11Device_Release(q->device);
        heap_free(q);
    }
    return refs;
}
static void WINAPI d3d_query_GetDevice(ID3D11Query *iface,ID3D11Device **device)
{
    *device=d3d_query_impl(iface)->device;
    ID3D11Device_AddRef(*device);
}
static UINT WINAPI d3d_query_GetDataSize(ID3D11Query *iface)
{
    switch (d3d_query_impl(iface)->desc.Query) {
        case D3D11_QUERY_EVENT: return sizeof(BOOL);
        case D3D11_QUERY_TIMESTAMP: return sizeof(UINT64);
        default: return sizeof(D3D11_QUERY_DATA_TIMESTAMP_DISJOINT);
    }
}
static void WINAPI d3d_query_GetDesc(ID3D11Query *iface,D3D11_QUERY_DESC *out)
{
    if (out) *out=d3d_query_impl(iface)->desc;
}
D3D_PRIVATE_METHODS(d3d_query,ID3D11Query)
static const ID3D11QueryVtbl d3d_query_vtbl={
    d3d_query_QueryInterface,d3d_query_AddRef,d3d_query_Release,d3d_query_GetDevice,
    d3d_query_GetPrivateData,d3d_query_SetPrivateData,d3d_query_SetPrivateDataInterface,
    d3d_query_GetDataSize,d3d_query_GetDesc,
};
static HRESULT WINAPI d3d_device_CreateQuery(ID3D11Device *device,const D3D11_QUERY_DESC *desc,ID3D11Query **out)
{
    if (out) *out=NULL;
    if (!desc || desc->MiscFlags) return E_INVALIDARG;
    if (desc->Query!=D3D11_QUERY_EVENT && desc->Query!=D3D11_QUERY_TIMESTAMP &&
        desc->Query!=D3D11_QUERY_TIMESTAMP_DISJOINT) return E_NOTIMPL;
    if (!out) return S_FALSE;
    struct browser_query *q=heap_alloc(sizeof(*q));
    if (!q) return E_OUTOFMEMORY;
    *q=(struct browser_query){.iface={&d3d_query_vtbl},.refs=1,.device=device,.desc=*desc};
    do q->id=InterlockedIncrement(&last_query); while (!q->id);
    wined3d_private_store_init(&q->private_store);
    ID3D11Device_AddRef(device);
    *out=&q->iface;
    return S_OK;
}
static struct browser_query *d3d_context_query(ID3D11DeviceContext *ctx,ID3D11Asynchronous *async)
{
    if (!async || ((ID3D11Query *)async)->lpVtbl!=&d3d_query_vtbl) return NULL;
    struct browser_query *q=d3d_query_impl((ID3D11Query *)async);
    return q->device==&d3d_context_impl(ctx)->device->d3d_iface ? q : NULL;
}
static void WINAPI d3d_context_Begin(ID3D11DeviceContext *ctx,ID3D11Asynchronous *async)
{
    struct browser_query *q=d3d_context_query(ctx,async);
    if (q && q->desc.Query==D3D11_QUERY_TIMESTAMP_DISJOINT) q->begun=TRUE;
}
static void WINAPI d3d_context_End(ID3D11DeviceContext *ctx,ID3D11Asynchronous *async)
{
    struct browser_query *q=d3d_context_query(ctx,async);
    if (!q || (q->desc.Query==D3D11_QUERY_TIMESTAMP_DISJOINT && !q->begun)) return;
    q->begun=FALSE;
    q->status=bridge_status(d3d_query_call(q,1,NULL));
    q->issued=TRUE;
}
static HRESULT WINAPI d3d_context_GetData(ID3D11DeviceContext *ctx,ID3D11Asynchronous *async,
        void *data,UINT size,UINT flags)
{
    struct browser_query *q=d3d_context_query(ctx,async);
    if (!q || flags&~D3D11_ASYNC_GETDATA_DONOTFLUSH ||
        (size && (!data || size!=d3d_query_GetDataSize(&q->iface)))) return E_INVALIDARG;
    if (q->begun || !q->issued) return S_FALSE;
    if (FAILED(q->status)) return q->status;
    UINT64 value;
    UINT status=d3d_query_call(q,2,&value);
    if (status) return status==1 ? S_FALSE : bridge_status(status);
    if (size) switch (q->desc.Query) {
        case D3D11_QUERY_EVENT: *(BOOL *)data=TRUE; break;
        case D3D11_QUERY_TIMESTAMP: *(UINT64 *)data=value; break;
        default:
            *(D3D11_QUERY_DATA_TIMESTAMP_DISJOINT *)data=(D3D11_QUERY_DATA_TIMESTAMP_DISJOINT){
                .Frequency=value,.Disjoint=!value};
    }
    return S_OK;
}
