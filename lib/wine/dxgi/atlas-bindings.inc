/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define CONSTANT_SLOTS D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT
static struct fixture_buffer *bound_buffer(struct fixture_context *c,ID3D11Buffer *i,UINT bind)
{
    for (struct fixture_buffer *b=c->device->vertex_buffers;b;b=b->next)
        if (&b->iface==i && b->refs && b->desc.BindFlags==bind) return b;
    return NULL;
}
static struct fixture_buffer *replace_buffer(struct fixture_buffer **slot,struct fixture_buffer *next)
{
    struct fixture_buffer *old=*slot;
    if (next) ++next->pins;
    *slot=next;
    if (old) {
        --old->pins;
        if (buffer_can_retire_locked(old)) return old;
    }
    return NULL;
}
static void WINAPI d3d_context_IASetIndexBuffer(ID3D11DeviceContext *i,ID3D11Buffer *buffer,DXGI_FORMAT format,UINT offset)
{
    struct fixture_context *c=d3d_context_impl(i);
    UINT size=format==DXGI_FORMAT_R16_UINT?2:format==DXGI_FORMAT_R32_UINT?4:0;
    struct fixture_buffer *old=NULL;
    wined3d_mutex_lock();
    struct fixture_buffer *b=buffer?bound_buffer(c,buffer,D3D11_BIND_INDEX_BUFFER):NULL;
    if (!buffer || (b && size && !(offset%size) && offset<b->desc.ByteWidth)) {
        old=replace_buffer(&c->index,b);
        c->index_format=format;
        c->index_offset=offset;
    }
    wined3d_mutex_unlock();
    if (old) buffer_destroy(old);
}
static void WINAPI d3d_context_IAGetIndexBuffer(ID3D11DeviceContext *i,ID3D11Buffer **out,DXGI_FORMAT *format,UINT *offset)
{
    struct fixture_context *c=d3d_context_impl(i);
    wined3d_mutex_lock();
    if (out) {
        if (c->index) buffer_retain_locked(c->index);
        *out=c->index?&c->index->iface:NULL;
    }
    if (format) *format=c->index_format;
    if (offset) *offset=c->index_offset;
    wined3d_mutex_unlock();
}
static void set_constants(struct fixture_context *c,UINT stage,UINT start,UINT count,ID3D11Buffer *const *buffers)
{
    if (!buffers || start>=CONSTANT_SLOTS || count>CONSTANT_SLOTS-start) return;
    struct fixture_buffer *retired[CONSTANT_SLOTS];
    UINT n=0;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        struct fixture_buffer *b=buffers[j]?bound_buffer(c,buffers[j],D3D11_BIND_CONSTANT_BUFFER):NULL;
        if (buffers[j] && !b) continue;
        struct fixture_buffer *old=replace_buffer(&c->constants[stage][start+j],b);
        if (old) retired[n++]=old;
    }
    wined3d_mutex_unlock();
    while (n) buffer_destroy(retired[--n]);
}
static void get_constants(struct fixture_context *c,UINT stage,UINT start,UINT count,ID3D11Buffer **out)
{
    if (!out || start>=CONSTANT_SLOTS || count>CONSTANT_SLOTS-start) return;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        struct fixture_buffer *b=c->constants[stage][start+j];
        if (b) buffer_retain_locked(b);
        out[j]=b?&b->iface:NULL;
    }
    wined3d_mutex_unlock();
}
static void WINAPI d3d_context_VSSetConstantBuffers(ID3D11DeviceContext *i,UINT start,UINT n,ID3D11Buffer *const *b)
{ set_constants(d3d_context_impl(i),0,start,n,b); }
static void WINAPI d3d_context_VSGetConstantBuffers(ID3D11DeviceContext *i,UINT start,UINT n,ID3D11Buffer **b)
{ get_constants(d3d_context_impl(i),0,start,n,b); }
static void WINAPI d3d_context_PSSetConstantBuffers(ID3D11DeviceContext *i,UINT start,UINT n,ID3D11Buffer *const *b)
{ set_constants(d3d_context_impl(i),1,start,n,b); }
static void WINAPI d3d_context_PSGetConstantBuffers(ID3D11DeviceContext *i,UINT start,UINT n,ID3D11Buffer **b)
{ get_constants(d3d_context_impl(i),1,start,n,b); }
