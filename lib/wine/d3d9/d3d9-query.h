/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Event queries use the renderer's submission serials. Issue never waits for
 * the GPU. Multiple outstanding queries can share a single backend fence. */
static const IDirect3DQuery9Vtbl query_vtbl;
struct event_query {
    IDirect3DQuery9 iface;
    LONG refs;
    struct fixture_device *device;
    UINT target,serial;
};
static struct event_query *query_impl(IDirect3DQuery9 *iface)
{ return CONTAINING_RECORD(iface,struct event_query,iface); }
static ULONG WINAPI query_AddRef(IDirect3DQuery9 *iface)
{ return InterlockedIncrement(&query_impl(iface)->refs); }
static ULONG WINAPI query_Release(IDirect3DQuery9 *iface)
{
    struct event_query *q=query_impl(iface);
    ULONG n=InterlockedDecrement(&q->refs);
    if (!n) {
        device_Release(&q->device->iface);
        HeapFree(GetProcessHeap(),0,q);
    }
    return n;
}
static HRESULT WINAPI query_QueryInterface(IDirect3DQuery9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DQuery9)) return E_NOINTERFACE;
    query_AddRef(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI query_GetDevice(IDirect3DQuery9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&query_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static D3DQUERYTYPE WINAPI query_GetType(IDirect3DQuery9 *iface)
{ return D3DQUERYTYPE_EVENT; }
static DWORD WINAPI query_GetDataSize(IDirect3DQuery9 *iface)
{ return sizeof(BOOL); }
static HRESULT WINAPI query_Issue(IDirect3DQuery9 *iface,DWORD flags)
{
    struct event_query *q=query_impl(iface);
    struct fixture_device *d=q->device;
    if (flags!=D3DISSUE_END) return D3DERR_INVALIDCALL;
    UINT serial=legacy_send(d->hwnd,(struct legacy_request){.command=LEGACY_EVENT,.resource=d->target});
    if (serial>0x7fffffff) return legacy_status(serial);
    q->target=d->target;
    q->serial=serial;
    return D3D_OK;
}
static HRESULT WINAPI query_GetData(IDirect3DQuery9 *iface,void *data,DWORD size,DWORD flags)
{
    struct event_query *q=query_impl(iface);
    if (!q->target || flags&~D3DGETDATA_FLUSH || (size && !data)) return D3DERR_INVALIDCALL;
    if (q->serial) {
        if (q->target!=q->device->target) return D3DERR_DEVICELOST;
        UINT status=legacy_send(q->device->hwnd,(struct legacy_request){.command=LEGACY_EVENT,
            .resource=q->target,.width=q->serial});
        if (status) return status==S_FALSE ? S_FALSE : legacy_status(status);
        q->serial=0;
    }
    BOOL ready=TRUE;
    if (size) __movsb(data,(const BYTE *)&ready,min(size,sizeof(ready)));
    return S_OK;
}
static HRESULT WINAPI device_CreateQuery(IDirect3DDevice9 *iface,D3DQUERYTYPE type,IDirect3DQuery9 **out)
{
    if (out) *out=NULL;
    if (!D3D9_RUNTIME || type!=D3DQUERYTYPE_EVENT) return D3DERR_NOTAVAILABLE;
    if (!out) return D3D_OK;
    struct event_query *q=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*q));
    if (!q) return E_OUTOFMEMORY;
    q->iface.lpVtbl=&query_vtbl;
    q->refs=1;
    q->device=device_impl(iface);
    device_AddRef(iface);
    *out=&q->iface;
    return D3D_OK;
}
