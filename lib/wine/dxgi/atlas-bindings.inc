/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define CONSTANT_SLOTS D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT
static struct fixture_buffer *bound_buffer(struct fixture_context *c,ID3D11Buffer *i,UINT bind)
{
    for (struct fixture_buffer *b=c->device->vertex_buffers;b;b=b->next)
        if (&b->iface==i && b->refs && (b->desc.BindFlags&bind)) return b;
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
/* SOSetTargets replaces the whole set, including the slots beyond count.
 * Preserve the same pins and COM lifetimes as the IA bindings. */
static void WINAPI d3d_context_SOSetTargets(ID3D11DeviceContext *i,UINT count,
        ID3D11Buffer *const *buffers,const UINT *offsets)
{
    if (count>D3D11_SO_BUFFER_SLOT_COUNT) return;
    struct fixture_context *c=d3d_context_impl(i);
    struct fixture_buffer *next[D3D11_SO_BUFFER_SLOT_COUNT]={0},*retired[D3D11_SO_BUFFER_SLOT_COUNT];
    UINT n=0;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) if (buffers && buffers[j]) {
        next[j]=bound_buffer(c,buffers[j],D3D11_BIND_STREAM_OUTPUT);
        if (!next[j] || !offsets || (offsets[j]!=UINT_MAX &&
            ((offsets[j]&3) || offsets[j]>next[j]->desc.ByteWidth))) goto done;
    }
    for (UINT j=0;j<D3D11_SO_BUFFER_SLOT_COUNT;j++) {
        struct fixture_buffer *old=replace_buffer(&c->stream_output[j],next[j]);
        c->stream_offset[j]=next[j] ? offsets[j] : 0;
        /* Output takes precedence over an overlapping IA input. */
        if (next[j]) for (UINT k=0;k<VERTEX_SLOTS;k++) if (c->vertices[k].buffer==next[j]) {
            c->vertices[k]=(struct vertex_binding){0};
            --next[j]->pins;
        }
        if (old) retired[n++]=old;
    }
done:
    wined3d_mutex_unlock();
    for (UINT j=0;j<n;j++) buffer_destroy(retired[j]);
}
static void WINAPI d3d_context_SOGetTargets(ID3D11DeviceContext *i,UINT count,ID3D11Buffer **buffers)
{
    if (!buffers || count>D3D11_SO_BUFFER_SLOT_COUNT) return;
    struct fixture_context *c=d3d_context_impl(i);
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        struct fixture_buffer *b=c->stream_output[j];
        if (b) buffer_retain_locked(b);
        buffers[j]=b ? &b->iface : NULL;
    }
    wined3d_mutex_unlock();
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
#define STAGE_BINDINGS(prefix,kind,type,helper) \
static void WINAPI d3d_context_##prefix##Set##kind(ID3D11DeviceContext *i,UINT start,UINT n,type *const *v) \
{ set_##helper(d3d_context_impl(i),STAGE_##prefix,start,n,v); } \
static void WINAPI d3d_context_##prefix##Get##kind(ID3D11DeviceContext *i,UINT start,UINT n,type **v) \
{ get_##helper(d3d_context_impl(i),STAGE_##prefix,start,n,v); }
#define SHADER_STAGE(prefix) \
STAGE_BINDINGS(prefix,ConstantBuffers,ID3D11Buffer,constants) \
STAGE_BINDINGS(prefix,ShaderResources,ID3D11ShaderResourceView,resources) \
STAGE_BINDINGS(prefix,Samplers,ID3D11SamplerState,samplers)
SHADER_STAGE(VS)
SHADER_STAGE(PS)
SHADER_STAGE(GS)
SHADER_STAGE(HS)
SHADER_STAGE(DS)
SHADER_STAGE(CS)
#undef SHADER_STAGE
#undef STAGE_BINDINGS
