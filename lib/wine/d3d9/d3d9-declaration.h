/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define ERR(...)
#include "wine-d3d9-fvf.inc"
#undef ERR

struct fixture_declaration {
    IDirect3DVertexDeclaration9 iface;
    LONG refs;
    struct fixture_device *device;
    DWORD layout;
    UINT count;
    /* One-based declaration index per shader input for non-FVF layouts. */
    BYTE attributes[8];
    D3DVERTEXELEMENT9 elements[];
};
static const IDirect3DVertexDeclaration9Vtbl declaration_vtbl;
static struct fixture_declaration *declaration_impl(IDirect3DVertexDeclaration9 *iface)
{ return CONTAINING_RECORD(iface,struct fixture_declaration,iface); }

static void bind_declaration(struct fixture_device *dev,struct fixture_declaration *next)
{
    struct fixture_declaration *old=dev->declaration;
    dev->declaration=next;
    if (old && old!=next && !old->refs) HeapFree(GetProcessHeap(),0,old);
}
static ULONG WINAPI declaration_AddRef(IDirect3DVertexDeclaration9 *iface)
{
    struct fixture_declaration *decl=declaration_impl(iface);
    LONG refs=InterlockedIncrement(&decl->refs);
    if (refs==1) device_AddRef(&decl->device->iface);
    return refs;
}
static ULONG WINAPI declaration_Release(IDirect3DVertexDeclaration9 *iface)
{
    struct fixture_declaration *decl=declaration_impl(iface);
    LONG refs=InterlockedDecrement(&decl->refs);
    if (!refs) {
        struct fixture_device *dev=decl->device;
        if (dev->declaration!=decl) HeapFree(GetProcessHeap(),0,decl);
        device_Release(&dev->iface);
    }
    return refs;
}
static HRESULT WINAPI declaration_QueryInterface(IDirect3DVertexDeclaration9 *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(id,&unknown_iid) && !equal_guid(id,&IID_IDirect3DVertexDeclaration9)) return E_NOINTERFACE;
    *out=iface;
    declaration_AddRef(iface);
    return D3D_OK;
}
static HRESULT WINAPI declaration_GetDevice(IDirect3DVertexDeclaration9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&declaration_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI declaration_GetDeclaration(IDirect3DVertexDeclaration9 *iface,D3DVERTEXELEMENT9 *elements,UINT *count)
{
    if (!count) return D3DERR_INVALIDCALL;
    const struct fixture_declaration *decl=declaration_impl(iface);
    *count=decl->count;
    if (elements) __movsb((BYTE *)elements,(const BYTE *)decl->elements,decl->count*sizeof(*elements));
    return D3D_OK;
}

/* Only a tightly packed, single-stream declaration with these semantics can
 * use the fixed-function draw path. Preserve other valid descriptions for
 * GetDeclaration and shader bindings without reinterpreting the vertex data. */
static DWORD fixed_layout(const D3DVERTEXELEMENT9 *elements,UINT count)
{
    DWORD fvf=0;
    UINT offset=0,coords=0;
    for (UINT i=0;i<count;i++) {
        const D3DVERTEXELEMENT9 *e=elements+i;
        if (e->Stream || e->Method || (e->UsageIndex && e->Usage!=D3DDECLUSAGE_COLOR &&
            e->Usage!=D3DDECLUSAGE_TEXCOORD) || e->Offset!=offset) return 0;
        if (!i && e->Usage==D3DDECLUSAGE_POSITION && e->Type==D3DDECLTYPE_FLOAT3)
            fvf=D3DFVF_XYZ;
        else if (!i && e->Usage==D3DDECLUSAGE_POSITIONT && e->Type==D3DDECLTYPE_FLOAT4)
            fvf=D3DFVF_XYZRHW;
        else if (i==1 && fvf==D3DFVF_XYZ && e->Usage==D3DDECLUSAGE_NORMAL && e->Type==D3DDECLTYPE_FLOAT3)
            fvf|=D3DFVF_NORMAL;
        else if (i && !coords && e->Usage==D3DDECLUSAGE_COLOR && e->Type==D3DDECLTYPE_D3DCOLOR) {
            if (!e->UsageIndex && !(fvf&(D3DFVF_DIFFUSE|D3DFVF_SPECULAR))) fvf|=D3DFVF_DIFFUSE;
            else if (e->UsageIndex==1 && !(fvf&D3DFVF_SPECULAR)) fvf|=D3DFVF_SPECULAR;
            else return 0;
        } else if (i && e->Usage==D3DDECLUSAGE_TEXCOORD && e->Type<=D3DDECLTYPE_FLOAT4 &&
                   e->UsageIndex==coords && coords<4) {
            fvf+=D3DFVF_TEX1;
            fvf|=((e->Type+3)&3)<<(16+2*coords);
            ++coords;
        }
        else return 0;
        offset+=d3d_dtype_lookup[e->Type].component_count*d3d_dtype_lookup[e->Type].component_size;
    }
    return fvf;
}
/* A declaration can supply colors, normals and UVs in different vertex
 * buffers or in a different order. Keep the original offsets and stream
 * numbers for WebGL. Canonicalize only the semantics to reuse FVF lighting
 * and texture stage selection, without repacking any vertex bytes. */
static DWORD declared_layout(struct fixture_declaration *decl,const D3DVERTEXELEMENT9 *elements,UINT count)
{
    D3DVERTEXELEMENT9 canonical[8];
    if (count>ARRAYSIZE(canonical)) return 0;
    for (UINT i=0;i<count;++i) {
        const D3DVERTEXELEMENT9 *e=elements+i;
        UINT slot;
        if (e->Usage==D3DDECLUSAGE_POSITION || e->Usage==D3DDECLUSAGE_POSITIONT) slot=0;
        else if (e->Usage==D3DDECLUSAGE_NORMAL) slot=1;
        else if (e->Usage==D3DDECLUSAGE_COLOR && e->UsageIndex<2) slot=2+e->UsageIndex;
        else if (e->Usage==D3DDECLUSAGE_TEXCOORD && e->UsageIndex<4) slot=4+e->UsageIndex;
        else return 0;
        if (decl->attributes[slot]) return 0;
        decl->attributes[slot]=i+1;
    }
    UINT n=0,offset=0;
    for (UINT slot=0;slot<ARRAYSIZE(canonical);++slot) {
        if (!decl->attributes[slot]) continue;
        D3DVERTEXELEMENT9 e=elements[decl->attributes[slot]-1];
        e.Stream=0;
        e.Offset=offset;
        canonical[n++]=e;
        offset+=d3d_dtype_lookup[e.Type].component_count*d3d_dtype_lookup[e.Type].component_size;
    }
    return fixed_layout(canonical,n);
}
static BOOL separate_streams(const struct fixture_device *dev)
{
    return D3D9_RUNTIME && dev->declaration && dev->declaration->attributes[0];
}
static HRESULT WINAPI device_CreateVertexDeclaration(IDirect3DDevice9 *iface,const D3DVERTEXELEMENT9 *elements,
        IDirect3DVertexDeclaration9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!elements) return D3DERR_INVALIDCALL;
    UINT n=0;
    for (;n<=MAXD3DDECLLENGTH && elements[n].Stream!=0xff;n++) {
        const D3DVERTEXELEMENT9 *e=elements+n;
        if (e->Stream>=16 || e->Type>=D3DDECLTYPE_UNUSED || e->Method>D3DDECLMETHOD_LOOKUPPRESAMPLED ||
            e->Usage>D3DDECLUSAGE_SAMPLE || e->UsageIndex>=16 || (e->Offset&3)) return D3DERR_INVALIDCALL;
    }
    if (!n || n>MAXD3DDECLLENGTH) return D3DERR_INVALIDCALL;
    struct fixture_declaration *decl=HeapAlloc(GetProcessHeap(),0,sizeof(*decl)+(n+1)*sizeof(*elements));
    if (!decl) return E_OUTOFMEMORY;
    decl->iface.lpVtbl=&declaration_vtbl;
    decl->device=device_impl(iface);
    decl->refs=0;
    __stosb(decl->attributes,0,sizeof(decl->attributes));
    decl->layout=fixed_layout(elements,n);
    if (D3D9_RUNTIME && !decl->layout) decl->layout=declared_layout(decl,elements,n);
    decl->count=n+1;
    __movsb((BYTE *)decl->elements,(const BYTE *)elements,(n+1)*sizeof(*elements));
    declaration_AddRef(&decl->iface);
    *out=&decl->iface;
    return D3D_OK;
}
static HRESULT WINAPI device_SetVertexDeclaration(IDirect3DDevice9 *iface,IDirect3DVertexDeclaration9 *input)
{
    struct fixture_device *dev=device_impl(iface);
    struct fixture_declaration *decl=NULL;
    if (input) {
        if (input->lpVtbl!=&declaration_vtbl) return D3DERR_INVALIDCALL;
        decl=declaration_impl(input);
        if (decl->device!=dev) return D3DERR_INVALIDCALL;
    }
    if (dev->recording) {
        dev->recording->decl=TRUE;
        dev->recording->fvf=0;
        block_hold(&dev->recording->vertex_decl,input);
        return D3D_OK;
    }
    bind_declaration(dev,decl);
    dev->fvf=0;
    return D3D_OK;
}
static HRESULT WINAPI device_GetVertexDeclaration(IDirect3DDevice9 *iface,IDirect3DVertexDeclaration9 **out)
{
    struct fixture_device *dev=device_impl(iface);
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!dev->declaration && dev->fvf) {
        D3DVERTEXELEMENT9 *elements;
        HRESULT hr=vdecl_convert_fvf(dev->fvf,&elements);
        if (FAILED(hr)) return hr;
        hr=device_CreateVertexDeclaration(iface,elements,out);
        HeapFree(GetProcessHeap(),0,elements);
        if (SUCCEEDED(hr)) bind_declaration(dev,declaration_impl(*out));
        return hr;
    }
    if (dev->declaration) {
        *out=&dev->declaration->iface;
        declaration_AddRef(*out);
    }
    return D3D_OK;
}
static DWORD draw_layout(const struct fixture_device *dev)
{
    return dev->declaration ? dev->declaration->layout : dev->fvf;
}
