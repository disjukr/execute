/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Compile the pinned vkd3d DXBC writer directly. Its output is an ordinary
 * checksummed RTS0 chunk, independent of the guest address space and device. */
#include <vkd3d_shader.h>

enum vkd3d_md5_variant { VKD3D_MD5_STANDARD, VKD3D_MD5_DXBC };
#define STATIC_ASSERT(e) _Static_assert(e,#e)
#define VKD3D_ASSERT(e) do { if (!(e)) return; } while (0)
#define vkd3d_make_u16(a,b) ((UINT16)((a)|((UINT16)(b)<<8)))
#define vkd3d_make_u32(a,b) ((UINT32)((a)|((UINT32)(b)<<16)))
#define TAG_DXBC 0x43425844
#define TAG_RTS0 0x30535452
#define TRACE(...)
struct vkd3d_shader_message_context { const char *message; };
#define vkd3d_shader_message_context_init(ctx,level) ((ctx)->message=NULL)
#define vkd3d_shader_error(ctx,loc,num,msg,...) ((ctx)->message=msg)
#define vkd3d_shader_message_context_trace_messages(ctx) ((void)0)
#define vkd3d_shader_message_context_cleanup(ctx) ((void)0)
#define vkd3d_shader_string_from_message_context(out,ctx) ((void)0)
#define vkd3d_free(p) release_mem(p)

struct vkd3d_bytecode_buffer {
    BYTE *data;
    SIZE_T size,capacity;
    int status;
};
static SIZE_T bytecode_get_size(struct vkd3d_bytecode_buffer *b) { return b->size; }
static SIZE_T bytecode_align(struct vkd3d_bytecode_buffer *b) { return b->size; }
static SIZE_T put_u32(struct vkd3d_bytecode_buffer *b,UINT32 u)
{
    SIZE_T at=b->size;
    if (b->status) return at;
    if (at==b->capacity) {
        SIZE_T cap=at ? at*2 : 256;
        BYTE *next=at ? HeapReAlloc(GetProcessHeap(),0,b->data,cap) : allocate(cap);
        if (!next) { b->status=VKD3D_ERROR_OUT_OF_MEMORY; return at; }
        b->data=next;
        b->capacity=cap;
    }
    *(UINT32 *)(b->data+at)=u;
    b->size+=4;
    return at;
}
static void put_f32(struct vkd3d_bytecode_buffer *b,float f)
{ union { float f; UINT32 u; } bits={f}; put_u32(b,bits.u); }
static void set_u32(struct vkd3d_bytecode_buffer *b,SIZE_T at,UINT32 v)
{ if (!b->status && at<b->size) *(UINT32 *)(b->data+at)=v; }
#include "vkd3d-root-writer.inc"
#undef TRACE

struct blob { ID3D10Blob iface; LONG refs; void *data; SIZE_T size; };
static const ID3D10BlobVtbl blob_vtbl;
static ULONG WINAPI blob_AddRef(ID3D10Blob *i) { return InterlockedIncrement(&((struct blob *)i)->refs); }
static ULONG WINAPI blob_Release(ID3D10Blob *i)
{
    struct blob *b=(struct blob *)i;
    ULONG n=InterlockedDecrement(&b->refs);
    if (!n) { release_mem(b->data); release_mem(b); }
    return n;
}
static HRESULT WINAPI blob_QueryInterface(ID3D10Blob *i,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same(id,&IID_ID3D10Blob) && !same(id,&IID_IUnknown)) return E_NOINTERFACE;
    blob_AddRef(i);
    *out=i;
    return S_OK;
}
static void *WINAPI blob_GetBufferPointer(ID3D10Blob *i) { return ((struct blob *)i)->data; }
static SIZE_T WINAPI blob_GetBufferSize(ID3D10Blob *i) { return ((struct blob *)i)->size; }

HRESULT WINAPI D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC *desc,
        D3D_ROOT_SIGNATURE_VERSION version,ID3DBlob **out,ID3DBlob **error)
{
    if (error) *error=NULL;
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!desc || version!=D3D_ROOT_SIGNATURE_VERSION_1 || desc->NumParameters>64 ||
        desc->NumStaticSamplers>2048 || (desc->NumParameters && !desc->pParameters) ||
        (desc->NumStaticSamplers && !desc->pStaticSamplers)) return E_INVALIDARG;
    UINT cost=0;
    for (UINT i=0;i<desc->NumParameters;i++) {
        const D3D12_ROOT_PARAMETER *p=desc->pParameters+i;
        if (p->ParameterType==D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) {
            if (!p->DescriptorTable.pDescriptorRanges || !p->DescriptorTable.NumDescriptorRanges ||
                p->DescriptorTable.NumDescriptorRanges>4096) return E_INVALIDARG;
            cost++;
        } else if (p->ParameterType==D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
            if (!p->Constants.Num32BitValues || p->Constants.Num32BitValues>64) return E_INVALIDARG;
            cost+=p->Constants.Num32BitValues;
        } else cost+=2;
        if (cost>64) return E_INVALIDARG;
    }
    STATIC_ASSERT(sizeof(*desc)==sizeof(struct vkd3d_shader_root_signature_desc));
    STATIC_ASSERT(sizeof(*desc->pParameters)==sizeof(struct vkd3d_shader_root_parameter));
    STATIC_ASSERT(sizeof(*desc->pStaticSamplers)==sizeof(struct vkd3d_shader_static_sampler_desc));
    struct vkd3d_shader_versioned_root_signature_desc rs={.version=VKD3D_SHADER_ROOT_SIGNATURE_VERSION_1_0};
    memcpy(&rs.u.v_1_0,desc,sizeof(*desc));
    struct vkd3d_shader_code code;
    int result=vkd3d_shader_serialize_root_signature(&rs,&code,NULL);
    if (result<0) return result==VKD3D_ERROR_OUT_OF_MEMORY ? E_OUTOFMEMORY : E_INVALIDARG;
    struct blob *b=allocate(sizeof(*b));
    if (!b) { release_mem((void *)code.code); return E_OUTOFMEMORY; }
    *b=(struct blob){{&blob_vtbl},1,(void *)code.code,code.size};
    *out=&b->iface;
    return S_OK;
}

/* Root CBV binding is the first supported layout. Check offsets inside
 * the chunk, never retain a pointer into the caller's serialized blob. */
static HRESULT parse_root(const void *bytes,SIZE_T length,UINT *cbv)
{
    const UINT *p=bytes;
    if (!p || length<44 || length>1048576 || length%4 || p[0]!=TAG_DXBC || p[5]!=1 ||
        p[6]!=length || !p[7] || p[7]>(length-32)/4) return E_INVALIDARG;
    UINT digest[4];
    compute_dxbc_checksum(bytes,length,digest);
    for (UINT i=0;i<4;i++) if (digest[i]!=p[i+1]) return E_INVALIDARG;
    for (UINT i=0;i<p[7];i++) {
        UINT at=p[8+i];
        if (at%4 || at<32+4*p[7] || at>length-8) return E_INVALIDARG;
        const UINT *q=p+at/4;
        if (q[1]>length-at-8) return E_INVALIDARG;
        if (q[0]!=TAG_RTS0) continue;
        UINT n=q[1];
        const UINT *r=q+2;
        if (n<24 || n%4 || r[0]!=1) return E_INVALIDARG;
        if (r[1]>1 || r[3]) return E_NOTIMPL;
        *cbv=UINT_MAX;
        if (!r[1]) return S_OK;
        if (r[2]%4 || r[2]<24 || r[2]>n-12) return E_INVALIDARG;
        const UINT *param=r+r[2]/4;
        if (param[0]!=D3D12_ROOT_PARAMETER_TYPE_CBV) return E_NOTIMPL;
        if (param[2]%4 || param[2]<r[2]+12 || param[2]>n-8) return E_INVALIDARG;
        const UINT *d=r+param[2]/4;
        if (d[0] || d[1]) return E_NOTIMPL;
        *cbv=0;
        return S_OK;
    }
    return E_INVALIDARG;
}
