/*
 * Opt-in immutable D3D11 vertex buffer over a real same-owner WebGPU buffer.
 * SDK base shape and lifetimes follow Wine 11.23 dlls/d3d11/buffer.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
struct fixture_buffer {
    ID3D11Buffer iface;
    ID3D11Device *device;
    D3D11_BUFFER_DESC desc;
    struct wined3d_private_store private_store;
    UINT resource;
#ifdef EXECUTE_ATLAS_DRAW
    ID3D10Buffer ten;
    BYTE *vertices;
    BOOL mapped;
    UINT stream,submissions;
#endif
    LONG refs;
#ifdef EXECUTE_D3D11_IO_FIXTURE
    struct fixture_buffer *next;
    UINT pins;
#endif
};
static struct fixture_buffer *d3d_buffer_impl(ID3D11Buffer *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_buffer,iface);
}
static const ID3D11BufferVtbl d3d_buffer_vtbl;
#include "wine-d3d11-buffer.inc"
static void buffer_destroy(struct fixture_buffer *buffer)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (buffer->stream) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=buffer->stream});
    heap_free(buffer->vertices);
    if (buffer->resource)
#endif
        gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=buffer->resource});
    wined3d_private_store_cleanup(&buffer->private_store);
    heap_free(buffer);
}
#ifdef EXECUTE_D3D11_IO_FIXTURE
static ULONG buffer_retain_locked(struct fixture_buffer *buffer)
{
    if (++buffer->refs==1) ID3D11Device_AddRef(buffer->device);
    return buffer->refs;
}
static BOOL buffer_can_retire_locked(struct fixture_buffer *buffer)
{
    if (buffer->refs || buffer->pins) return FALSE;
    struct fixture_buffer **entry=&d3d_device_impl(buffer->device)->vertex_buffers;
    while (*entry!=buffer) entry=&(*entry)->next;
    *entry=buffer->next;
    return TRUE;
}
#endif

static ULONG WINAPI d3d_buffer_AddRef(ID3D11Buffer *iface)
{
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=buffer_retain_locked(d3d_buffer_impl(iface));
    wined3d_mutex_unlock();
    return refs;
#else
    return InterlockedIncrement(&d3d_buffer_impl(iface)->refs);
#endif
}
static ULONG WINAPI d3d_buffer_Release(ID3D11Buffer *iface)
{
    struct fixture_buffer *buffer=d3d_buffer_impl(iface);
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=--buffer->refs;
    ID3D11Device *device=refs ? NULL : buffer->device;
    BOOL destroy=buffer_can_retire_locked(buffer);
    wined3d_mutex_unlock();
    if (destroy) buffer_destroy(buffer);
    if (device) ID3D11Device_Release(device);
#else
    ULONG refs=InterlockedDecrement(&buffer->refs);
    if (!refs)
    {
        ID3D11Device *device=buffer->device;
        buffer_destroy(buffer);
        ID3D11Device_Release(device);
    }
#endif
    return refs;
}
static HRESULT WINAPI d3d_buffer_QueryInterface(ID3D11Buffer *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    D10_QUERY(d3d_buffer_impl(iface)->ten,Buffer,Resource,iid,out);
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11Buffer) &&
        !IsEqualGUID(iid,&IID_ID3D11Resource) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild))
        return E_NOINTERFACE;
    *out=iface;
    ID3D11Buffer_AddRef(iface);
    return S_OK;
}
static void WINAPI d3d_buffer_GetDevice(ID3D11Buffer *iface,ID3D11Device **device)
{
    if (!device) d3d_fixture_unsupported();
    *device=d3d_buffer_impl(iface)->device;
    ID3D11Device_AddRef(*device);
}
static HRESULT WINAPI d3d_buffer_GetPrivateData(ID3D11Buffer *iface,REFGUID key,UINT *size,void *data)
{
    return key && size ? dxgi_get_private_data(&d3d_buffer_impl(iface)->private_store,key,size,data) : E_INVALIDARG;
}
static HRESULT WINAPI d3d_buffer_SetPrivateData(ID3D11Buffer *iface,REFGUID key,UINT size,const void *data)
{
    return key ? dxgi_set_private_data(&d3d_buffer_impl(iface)->private_store,key,size,data) : E_INVALIDARG;
}
static HRESULT WINAPI d3d_buffer_SetPrivateDataInterface(ID3D11Buffer *iface,REFGUID key,const IUnknown *data)
{
    return key ? dxgi_set_private_data_interface(&d3d_buffer_impl(iface)->private_store,key,data) : E_INVALIDARG;
}
static HRESULT WINAPI d3d_device_CreateBuffer(ID3D11Device *iface,const D3D11_BUFFER_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *data,ID3D11Buffer **out)
{
    if (out) *out=NULL;
    if (!desc || !desc->ByteWidth || (desc->Usage==D3D11_USAGE_IMMUTABLE && (!data || !data->pSysMem)))
        return E_INVALIDARG;
    /* Mutable geometry and constant buffers retain contents for UpdateSubresource and Map. */
    BOOL local=FALSE,staging=FALSE;
    BOOL vertex=desc->BindFlags==D3D11_BIND_VERTEX_BUFFER;
#ifdef EXECUTE_ATLAS_DRAW
    staging=desc->Usage==D3D11_USAGE_STAGING;
    if (staging && (desc->BindFlags || !desc->CPUAccessFlags ||
        (desc->CPUAccessFlags&~(D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE)))) return E_INVALIDARG;
    local=staging || (desc->Usage==D3D11_USAGE_DYNAMIC && desc->CPUAccessFlags==D3D11_CPU_ACCESS_WRITE);
    BOOL constant=desc->BindFlags==D3D11_BIND_CONSTANT_BUFFER;
    if (constant && ((desc->ByteWidth&15) || desc->ByteWidth>65536)) return E_INVALIDARG;
    BOOL index=desc->BindFlags==D3D11_BIND_INDEX_BUFFER;
    if (!desc->CPUAccessFlags && (desc->Usage==D3D11_USAGE_DEFAULT ||
        (desc->Usage==D3D11_USAGE_IMMUTABLE && (constant || index || desc->ByteWidth>65536))))
        local=TRUE;
    BOOL output=desc->Usage==D3D11_USAGE_DEFAULT &&
        (desc->BindFlags & ~D3D11_BIND_VERTEX_BUFFER)==D3D11_BIND_STREAM_OUTPUT;
    if (local && !staging && !vertex && !constant && !index && !output)
        return DXGI_ERROR_UNSUPPORTED;
    if (local && data && !data->pSysMem) return E_INVALIDARG;
#endif
    if ((!local && (desc->Usage!=D3D11_USAGE_IMMUTABLE || desc->CPUAccessFlags)) ||
            (!vertex && !local) || desc->MiscFlags || desc->StructureByteStride ||
            (!staging && (desc->ByteWidth&(local && desc->BindFlags==D3D11_BIND_INDEX_BUFFER ? 1 : 3))) ||
            (!local && desc->ByteWidth>65536u))
        return DXGI_ERROR_UNSUPPORTED;
    if (!out) return S_FALSE; /* shape validation, no submission or data read */
    struct fixture_buffer *buffer=heap_alloc(sizeof(*buffer));
    if (!buffer) return E_OUTOFMEMORY;
    /* A buffer's SysMemPitch/SysMemSlicePitch are unused. ByteWidth alone
     * determines the guest span that the process/Worker bridge validates. */
#ifdef EXECUTE_ATLAS_DRAW
    buffer->mapped=FALSE;
    buffer->stream=buffer->submissions=0;
    /* CopyResource can also read from an immutable GPU vertex buffer. */
    buffer->vertices=heap_alloc(desc->ByteWidth);
    if (!buffer->vertices) { heap_free(buffer);return E_OUTOFMEMORY; }
#endif
    const UINT resource=local ? 0 : gfx_call((struct gfx_request){.command=GFX_ALLOCATE_VERTEX_BUFFER,
        .bytes=desc->ByteWidth,.address=(UINT64)(UINT_PTR)data->pSysMem});
    if (!local && (!resource || resource>0x7fffffffu))
    {
#ifdef EXECUTE_ATLAS_DRAW
        heap_free(buffer->vertices);
#endif
        heap_free(buffer);
        return resource==0xc0000005 ? E_INVALIDARG : resource ? bridge_status(resource) : E_FAIL;
    }
#ifdef EXECUTE_ATLAS_DRAW
    if (data) memcpy(buffer->vertices,data->pSysMem,desc->ByteWidth);
    else memset(buffer->vertices,0,desc->ByteWidth);
#endif
    buffer->iface.lpVtbl=&d3d_buffer_vtbl;
    D10_INIT(buffer->ten,Buffer);
    buffer->device=iface;
    buffer->desc=*desc;
    buffer->resource=resource;
    buffer->refs=1;
    wined3d_private_store_init(&buffer->private_store);
    ID3D11Device_AddRef(iface);
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    buffer->pins=0;
    buffer->next=d3d_device_impl(iface)->vertex_buffers;
    d3d_device_impl(iface)->vertex_buffers=buffer;
    wined3d_mutex_unlock();
#endif
    *out=&buffer->iface;
    return S_OK;
}
#ifdef EXECUTE_ATLAS_DRAW
static struct fixture_buffer *dynamic_buffer(ID3D11DeviceContext *ctx,ID3D11Resource *resource)
{
    for (struct fixture_buffer *b=d3d_context_impl(ctx)->device->vertex_buffers;b;b=b->next)
        if ((ID3D11Resource *)&b->iface==resource && b->vertices && b->refs) return b;
    return NULL;
}
static BOOL update_buffer(ID3D11DeviceContext *ctx,ID3D11Resource *resource,
        const D3D11_BOX *box,const void *data)
{
    UINT old=0;
    wined3d_mutex_lock();
    struct fixture_buffer *b=dynamic_buffer(ctx,resource);
    if (b && data && !b->mapped && b->desc.Usage==D3D11_USAGE_DEFAULT) {
        UINT start=box?box->left:0,end=box?box->right:b->desc.ByteWidth;
        if (start<end && end<=b->desc.ByteWidth &&
            (!box || (b->desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER && !box->top &&
                box->bottom==1 && !box->front && box->back==1))) {
            memcpy((BYTE *)b->vertices+start,data,end-start);
            old=b->stream;
            b->stream=0;
        }
    }
    wined3d_mutex_unlock();
    if (old) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=old});
    return !!b;
}
/* Buffer regions use byte offsets. A partial copy also invalidates the
 * cached GPU stream so the next draw sees updated bytes. */
static BOOL copy_buffer(ID3D11DeviceContext *ctx,ID3D11Resource *destination,UINT offset,
        ID3D11Resource *source,const D3D11_BOX *box,BOOL entire)
{
    UINT old=0;
    wined3d_mutex_lock();
    struct fixture_buffer *dst=dynamic_buffer(ctx,destination),*src=dynamic_buffer(ctx,source);
    if (dst && src && dst!=src && !dst->mapped && !src->mapped && dst->desc.Usage!=D3D11_USAGE_IMMUTABLE) {
        UINT start=box ? box->left : 0,end=box ? box->right : src->desc.ByteWidth;
        if (start<end && end<=src->desc.ByteWidth && offset<=dst->desc.ByteWidth &&
            end-start<=dst->desc.ByteWidth-offset && (!entire || src->desc.ByteWidth==dst->desc.ByteWidth) &&
            (!box || (!box->top && !box->front && box->bottom==1 && box->back==1))) {
            memcpy(dst->vertices+offset,src->vertices+start,end-start);
            old=dst->stream;
            dst->stream=0;
        }
    }
    wined3d_mutex_unlock();
    if (old) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=old});
    return !!dst || !!src;
}
static HRESULT map_vertices(ID3D11DeviceContext *ctx,ID3D11Resource *resource,D3D11_MAP mode,
        D3D11_MAPPED_SUBRESOURCE *out)
{
    HRESULT hr=E_INVALIDARG;
    wined3d_mutex_lock();
    struct fixture_buffer *b=dynamic_buffer(ctx,resource);
    const UINT access=mode==D3D11_MAP_READ ? D3D11_CPU_ACCESS_READ :
        mode==D3D11_MAP_WRITE ? D3D11_CPU_ACCESS_WRITE :
        mode==D3D11_MAP_READ_WRITE ? D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE : 0;
    if (b && !b->mapped && !b->submissions && (
        (b->desc.Usage==D3D11_USAGE_STAGING && access && (b->desc.CPUAccessFlags&access)==access) ||
        (b->desc.Usage==D3D11_USAGE_DYNAMIC && (mode==D3D11_MAP_WRITE_DISCARD ||
         (mode==D3D11_MAP_WRITE_NO_OVERWRITE && b->desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER))))) {
        b->mapped=TRUE;
        if (mode==D3D11_MAP_WRITE_DISCARD) memset(b->vertices,0,b->desc.ByteWidth);
        *out=(D3D11_MAPPED_SUBRESOURCE){b->vertices,b->desc.ByteWidth,b->desc.ByteWidth};
        hr=S_OK;
    }
    wined3d_mutex_unlock();
    return hr;
}
static BOOL unmap_vertices(ID3D11DeviceContext *ctx,ID3D11Resource *resource)
{
    wined3d_mutex_lock();
    struct fixture_buffer *b=dynamic_buffer(ctx,resource);
    UINT stream=0;
    if (b && b->mapped) {
        b->mapped=FALSE;
        stream=b->stream;
        b->stream=0;
    }
    wined3d_mutex_unlock();
    if (stream) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=stream});
    return !!b;
}

/* Snapshot the entire bound stream once after Unmap. A frame may reference
 * it in many clipped draws. An in-flight draw also holds a submission pin. */
static UINT stream_snapshot_locked(struct fixture_buffer *b)
{
    if (b->resource) return b->resource;
    if (b->mapped || !b->vertices) return 0;
    if (!b->stream) {
        UINT token=gfx_call((struct gfx_request){.command=GFX_ALLOCATE_VERTEX_BUFFER,
            .width=b->desc.BindFlags==D3D11_BIND_INDEX_BUFFER ? 2 : 1,
            .bytes=b->desc.ByteWidth,.address=(UINT_PTR)b->vertices});
        if (token>0x7fffffff) return 0;
        b->stream=token;
    }
    return b->stream;
}
#endif
