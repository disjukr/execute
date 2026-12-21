/*
 * Scoped SDK shader and layout DeviceChildren over admitted renderer modules.
 * IUnknown and child ownership follow pinned Wine d3d11/{shader,inputlayout}.c.
 * No guest Draw/bind, feature-level profile or default exposure.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifdef EXECUTE_ATLAS_DRAW
#include "atlas-shader.inc"

/* Store the constant ranges once per shader. The compiler validates the
 * stream, including duplicate slots, and uses this same declaration order. */
struct shader_uniforms {
    UINT bytes,count;
    UINT texture_count,sampler_count;
    UINT textures[16],samplers[16];
    struct { UINT slot,bytes; } range[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
};

static struct shader_uniforms shader_uniforms(const UINT *p,UINT size)
{
    struct shader_uniforms result={0};
    if (!p || size<32 || size%4 || p[0]!=0x43425844 || size!=p[6] || p[7]>(size-32)/4) return result;
    for (UINT i=0;i<p[7];i++) {
        UINT offset=p[8+i];
        if (offset%4 || offset>size-8 || offset<32+p[7]*4) return result;
        const UINT *chunk=p+offset/4;
        if (chunk[0]!=0x52444853 && chunk[0]!=0x58454853) continue;
        if (chunk[1]>size-offset-8 || chunk[1]%4 || chunk[1]<8) return result;
        const UINT *code=chunk+2;
        const UINT words=chunk[1]/4;
        if (code[1]!=words) return result;
        for (UINT j=2;j<words;) {
            const UINT op=code[j]&2047,len=(code[j]>>24)&127;
            if (!len || len>words-j) break;
            if (op==89 && len==4 && code[j+1]==0x208e46) {
                const UINT slot=code[j+2],rows=code[j+3];
                if (!rows || rows>(65536-result.bytes)/16 ||
                    slot>=ARRAYSIZE(result.range) || result.count>=ARRAYSIZE(result.range)) break;
                result.range[result.count].slot=slot;
                result.range[result.count++].bytes=rows*16;
                result.bytes+=rows*16;
            } else if ((op==45 || op==61 || op==69 || (op>=72 && op<=74)) && len>=7) {
                /* LD, RESINFO and the four sample forms place t# after the
                 * address or mip operand. AOFFIMMI precedes the destination. */
                const BOOL sampled=op>=69;
                /* Extended opcode tokens form a chain. In SM5 the resource
                 * dimension and return type can both precede the operands.
                 * The compiler validates their contents, we need their span. */
                UINT extra=0;
                while (extra<len && (code[j+extra]>>31)) extra++;
                if (extra+3>=len) break;
                const UINT uv=code[j+3+extra];
                const UINT size=((uv>>12)&255)==4 ? ((uv&3)==1 ? 1 : 4) : (uv>>20)&3;
                const UINT at=4+extra+(uv>>31)+size;
                if (at+2>len || (code[j+at]&~0xff0u)!=0x107006) break;
                const UINT t=code[j+at+1];
                if (t>=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) break;
                UINT k=0;
                while (k<result.texture_count && result.textures[k]!=t) k++;
                if (k==result.texture_count && k<ARRAYSIZE(result.textures))
                    result.textures[result.texture_count++]=t;
                if (sampled) {
                    if (at+4>len || code[j+at+2]!=0x106000) break;
                    const UINT s=code[j+at+3];
                    if (s>=D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT) break;
                    k=0;
                    while (k<result.sampler_count && result.samplers[k]!=s) k++;
                    if (k==result.sampler_count && k<ARRAYSIZE(result.samplers))
                        result.samplers[result.sampler_count++]=s;
                }
            }
            j+=len;
        }
        break;
    }
    return result;
}
#endif
struct fixture_shader_child {
#ifdef EXECUTE_ATLAS_DRAW
    union { ID3D10VertexShader vs; ID3D10PixelShader ps; ID3D10InputLayout layout; } ten;
    struct atlas_program program;
    struct shader_uniforms uniforms;
    UINT vertex_slots,instance_slots;
    void *bytecode;
    UINT bytecode_size;
    struct vertex_layout layout;
#endif
    union { ID3D11VertexShader vs; ID3D11PixelShader ps; ID3D11InputLayout layout; } iface;
    ID3D11Device *device;
    struct wined3d_private_store private_store;
    UINT resource;
    LONG refs;
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    struct fixture_shader_child *next;
    UINT kind;
    UINT pins;
#endif
};
static const ID3D11VertexShaderVtbl d3d_vs_vtbl;
static const ID3D11PixelShaderVtbl d3d_ps_vtbl;
static const ID3D11InputLayoutVtbl d3d_layout_vtbl;

static void shader_destroy(struct fixture_shader_child *child)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (child->bytecode) heap_free(child->bytecode);
#endif
    if (child->resource) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=child->resource});
    wined3d_private_store_cleanup(&child->private_store);
    heap_free(child);
}

#ifdef EXECUTE_D3D11_BINDING_FIXTURE
enum shader_binding { BIND_VS,BIND_PS,BIND_LAYOUT,BIND_COUNT };
/* Caller owns the wined3d lock. Internal state holds pins, not COM refs,
 * so a binding cannot keep the otherwise unreferenced device alive. */
static ULONG shader_retain_locked(struct fixture_shader_child *child)
{
    if (++child->refs==1) ID3D11Device_AddRef(child->device);
    return child->refs;
}
static BOOL shader_can_retire_locked(struct fixture_shader_child *child)
{
    if (child->refs || child->pins) return FALSE;
    struct fixture_shader_child **entry=&d3d_device_impl(child->device)->shader_children;
    while (*entry!=child) entry=&(*entry)->next;
    *entry=child->next;
    return TRUE;
}
#endif

static ULONG shader_retain(struct fixture_shader_child *child)
{
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=shader_retain_locked(child);
    wined3d_mutex_unlock();
    return refs;
#else
    return InterlockedIncrement(&child->refs);
#endif
}
static ULONG shader_release(struct fixture_shader_child *child)
{
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=--child->refs;
    ID3D11Device *device=refs ? NULL : child->device;
    const BOOL destroy=shader_can_retire_locked(child);
    wined3d_mutex_unlock();
    if (destroy) shader_destroy(child);
    if (device) ID3D11Device_Release(device);
#else
    ULONG refs=InterlockedDecrement(&child->refs);
    if (!refs)
    {
        ID3D11Device *device=child->device;
        shader_destroy(child);
        ID3D11Device_Release(device);
    }
#endif
    return refs;
}

#define SHADER_CHILD(prefix,iface_type,iid_exact,member,T) \
static struct fixture_shader_child *prefix##_impl(iface_type *iface) \
{ return CONTAINING_RECORD(iface,struct fixture_shader_child,iface.member); } \
static ULONG WINAPI prefix##_AddRef(iface_type *iface) \
{ return shader_retain(prefix##_impl(iface)); } \
static ULONG WINAPI prefix##_Release(iface_type *iface) \
{ return shader_release(prefix##_impl(iface)); } \
static HRESULT WINAPI prefix##_QueryInterface(iface_type *iface,REFIID iid,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    D10_QUERY(prefix##_impl(iface)->ten.member,T,DeviceChild,iid,out); \
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild) && \
        !IsEqualGUID(iid,&iid_exact)) return E_NOINTERFACE; \
    *out=iface; \
    prefix##_AddRef(iface); \
    return S_OK; \
} \
static void WINAPI prefix##_GetDevice(iface_type *iface,ID3D11Device **out) \
{ \
    if (!out) d3d_fixture_unsupported(); \
    *out=prefix##_impl(iface)->device; \
    ID3D11Device_AddRef(*out); \
} \
static HRESULT WINAPI prefix##_GetPrivateData(iface_type *iface,REFGUID key,UINT *size,void *data) \
{ return key && size ? dxgi_get_private_data(&prefix##_impl(iface)->private_store,key,size,data) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_SetPrivateData(iface_type *iface,REFGUID key,UINT size,const void *data) \
{ return key ? dxgi_set_private_data(&prefix##_impl(iface)->private_store,key,size,data) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_SetPrivateDataInterface(iface_type *iface,REFGUID key,const IUnknown *data) \
{ return key ? dxgi_set_private_data_interface(&prefix##_impl(iface)->private_store,key,data) : E_INVALIDARG; }

SHADER_CHILD(d3d_vs,ID3D11VertexShader,IID_ID3D11VertexShader,vs,VertexShader)
SHADER_CHILD(d3d_ps,ID3D11PixelShader,IID_ID3D11PixelShader,ps,PixelShader)
SHADER_CHILD(d3d_layout,ID3D11InputLayout,IID_ID3D11InputLayout,layout,InputLayout)
#undef SHADER_CHILD

static HRESULT shader_child_create(ID3D11Device *device,UINT command,UINT stage,
        const void *bytes,SIZE_T size,struct fixture_shader_child **out)
{
    if (!bytes || !size) return E_INVALIDARG;
    /* Both the DXBC header and the graphics transfer use a DWORD length. */
    if (size>UINT32_MAX) return E_INVALIDARG;
    struct fixture_shader_child *child=out ? heap_alloc(sizeof(*child)) : NULL;
    if (out && !child) return E_OUTOFMEMORY;
    BOOL local=FALSE;
#ifdef EXECUTE_ATLAS_DRAW
    struct atlas_program program={0};
    const UINT64 *pair=bytes;
    const void *code=command==GFX_CREATE_LAYOUT?(const void *)(UINT_PTR)pair[0]:bytes;
    struct vertex_layout layout={0};
    BOOL multi=command==GFX_CREATE_LAYOUT && pair[2]>1;
    if (multi && d3d_device_impl(device)->feature_level!=D3D_FEATURE_LEVEL_9_3) {
        stage=(UINT)pair[2]; /* Number of AMD64 element descriptors for the browser. */
        multi=FALSE;
    }
    if (multi && !downlevel_layout(code,size,(void *)(UINT_PTR)pair[1],pair[2],&layout)) {
        if (child) heap_free(child);
        return E_INVALIDARG;
    }
    local=multi || (atlas_shader(code,size,stage!=2,&program) &&
        (command!=GFX_CREATE_LAYOUT || atlas_layout((const D3D11_INPUT_ELEMENT_DESC *)(UINT_PTR)pair[1])));
    BOOL deferred=!local && command==GFX_CREATE_SHADER &&
        d3d_device_impl(device)->feature_level==D3D_FEATURE_LEVEL_9_3 && downlevel_shader(code,size,stage==1);
    if (child) {
        child->program=program;
        child->uniforms=command==GFX_CREATE_SHADER ? shader_uniforms(code,(UINT)size) : (struct shader_uniforms){0};
        child->vertex_slots=0;
        child->instance_slots=0;
        if (command==GFX_CREATE_LAYOUT) {
            const D3D11_INPUT_ELEMENT_DESC *elements=(void *)(UINT_PTR)pair[1];
            for (UINT i=0;i<pair[2];i++) {
                if (elements[i].InputSlot>=VERTEX_SLOTS) continue;
                const UINT bit=1u<<elements[i].InputSlot;
                child->vertex_slots|=bit;
                if (elements[i].InputSlotClass==D3D11_INPUT_PER_INSTANCE_DATA) child->instance_slots|=bit;
            }
        }
        child->layout=layout;
        child->bytecode=NULL;
        if (deferred) {
            if (!(child->bytecode=heap_alloc(size))) {heap_free(child);return E_OUTOFMEMORY;}
            memcpy(child->bytecode,code,size);
            child->bytecode_size=size;
        }
    }
    local|=deferred;
#endif
    const UINT result=local ? 0 : gfx_call((struct gfx_request){.command=command,.width=stage,.height=!!out,
        .bytes=(UINT)size,.address=(UINT64)(UINT_PTR)bytes});
    if (!out && !result) return S_FALSE;
    if (!local && (!result || result>0x7fffffffu || !out))
    {
        if (child) heap_free(child);
        if (result==0xc000000d || result==0xc0000005) return E_INVALIDARG;
        return result>0x7fffffffu ? bridge_status(result) : E_FAIL;
    }

    child->device=device;
    child->refs=1;
    child->resource=result;
    wined3d_private_store_init(&child->private_store);
    ID3D11Device_AddRef(device);
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    struct browser_device *owner=d3d_device_impl(device);
    child->pins=0;
    child->kind=command==GFX_CREATE_LAYOUT ? BIND_LAYOUT : stage==1 ? BIND_VS : BIND_PS;
    wined3d_mutex_lock();
    child->next=owner->shader_children;
    owner->shader_children=child;
    wined3d_mutex_unlock();
#endif
    *out=child;
    return S_OK;
}
static HRESULT WINAPI d3d_device_CreateVertexShader(ID3D11Device *device,const void *code,
        SIZE_T size,ID3D11ClassLinkage *linkage,ID3D11VertexShader **out)
{
    if (out) *out=NULL;
    if (linkage) return DXGI_ERROR_UNSUPPORTED;
    struct fixture_shader_child *child;
    HRESULT hr=shader_child_create(device,GFX_CREATE_SHADER,1,code,size,out ? &child : NULL);
    if (hr==S_OK)
    {
        child->iface.vs.lpVtbl=&d3d_vs_vtbl;
        D10_INIT(child->ten.vs,VertexShader);
        *out=&child->iface.vs;
    }
    return hr;
}
static HRESULT WINAPI d3d_device_CreatePixelShader(ID3D11Device *device,const void *code,
        SIZE_T size,ID3D11ClassLinkage *linkage,ID3D11PixelShader **out)
{
    if (out) *out=NULL;
    if (linkage) return DXGI_ERROR_UNSUPPORTED;
    struct fixture_shader_child *child;
    HRESULT hr=shader_child_create(device,GFX_CREATE_SHADER,2,code,size,out ? &child : NULL);
    if (hr==S_OK)
    {
        child->iface.ps.lpVtbl=&d3d_ps_vtbl;
        D10_INIT(child->ten.ps,PixelShader);
        *out=&child->iface.ps;
    }
    return hr;
}
static HRESULT WINAPI d3d_device_CreateInputLayout(ID3D11Device *device,
        const D3D11_INPUT_ELEMENT_DESC *elements,UINT count,const void *code,size_t size,
        ID3D11InputLayout **out)
{
    if (out) *out=NULL;
    if (!elements || !code || !size) return E_INVALIDARG;
#ifdef EXECUTE_ATLAS_DRAW
    if (!count || count>D3D11_IA_VERTEX_INPUT_STRUCTURE_ELEMENT_COUNT)
#else
    if (count!=1)
#endif
        return DXGI_ERROR_UNSUPPORTED;
    _Static_assert(sizeof(D3D11_INPUT_ELEMENT_DESC)==32 && offsetof(D3D11_INPUT_ELEMENT_DESC, SemanticIndex)==8,
        "shader fixture AMD64 SDK layout ABI");
    const struct { UINT64 shader, element, count; } pair={(UINT64)(UINT_PTR)code,(UINT64)(UINT_PTR)elements,count};
    struct fixture_shader_child *child;
    HRESULT hr=shader_child_create(device,GFX_CREATE_LAYOUT,0,&pair,size,out ? &child : NULL);
    if (hr==S_OK)
    {
        child->iface.layout.lpVtbl=&d3d_layout_vtbl;
        D10_INIT(child->ten.layout,InputLayout);
        *out=&child->iface.layout;
    }
    return hr;
}
