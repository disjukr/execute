/*
 * Narrow Wine-derived Texture2D, using SDK descriptor/subresource ABI but not
 * advertising ID3D11Texture2D or ID3D11Device. The actual resource remains an
 * attested browser IDXGISurface until the owning Wine device is ready.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <d3d11.h>
#include "wine-d3d11-texture-shape.inc"

static UINT texture_mip_count(const D3D11_TEXTURE2D_DESC *desc)
{
    return desc->MipLevels ? desc->MipLevels : wined3d_log2i(max(desc->Width,desc->Height))+1;
}

static HRESULT validate_texture2d_leaf(const D3D11_TEXTURE2D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *initial,UINT *span)
{
    if (!desc || !desc->Width || !desc->Height || !desc->ArraySize ||
        !desc->SampleDesc.Count || desc->Format==DXGI_FORMAT_UNKNOWN)
        return E_INVALIDARG;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_SHARED) && (desc->MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX))
        return E_INVALIDARG;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_SHARED_NTHANDLE) &&
        !(desc->MiscFlags&(D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX)))
        return E_INVALIDARG;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE) && desc->ArraySize<6)
        return E_INVALIDARG;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_GDI_COMPATIBLE) && !is_gdi_compatible_texture(desc))
        return E_INVALIDARG;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_GENERATE_MIPS) &&
        (~desc->BindFlags&(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE)))
        return E_INVALIDARG;
    switch(desc->Usage)
    {
        case D3D11_USAGE_DEFAULT:
            // Device-level bind/CPU capability combinations belong outside
            // this texture-only leaf. It has no CPU access for DEFAULT.
            if (desc->CPUAccessFlags && !desc->BindFlags) return E_INVALIDARG;
            break;
        case D3D11_USAGE_IMMUTABLE:
            if (!initial || !desc->BindFlags || desc->CPUAccessFlags ||
                !d3d11_bind_flags_are_gpu_read_only(desc->BindFlags))
                return E_INVALIDARG;
            break;
        case D3D11_USAGE_DYNAMIC:
            if (!desc->BindFlags || desc->CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE ||
                !d3d11_bind_flags_are_gpu_read_only(desc->BindFlags))
                return E_INVALIDARG;
            break;
        case D3D11_USAGE_STAGING:
            if (desc->BindFlags || !desc->CPUAccessFlags) return E_INVALIDARG;
            break;
        default: return E_INVALIDARG;
    }
    const UINT max_mips=wined3d_log2i(max(desc->Width,desc->Height))+1;
    const UINT mips=texture_mip_count(desc);
    if (mips>max_mips || (desc->SampleDesc.Count>1 && (mips!=1 || initial))) return E_INVALIDARG;
#ifdef EXECUTE_ATLAS_DRAW
    if (desc->Format==DXGI_FORMAT_D24_UNORM_S8_UINT || desc->Format==DXGI_FORMAT_D32_FLOAT ||
        desc->Format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT) {
        if (initial || desc->BindFlags!=D3D11_BIND_DEPTH_STENCIL || desc->Usage!=D3D11_USAGE_DEFAULT ||
            desc->Width>GRAPHICS_RENDER_TARGET_MAX_EDGE || desc->Height>GRAPHICS_RENDER_TARGET_MAX_EDGE ||
            mips!=1 || desc->ArraySize!=1 || (desc->SampleDesc.Count!=1 && desc->SampleDesc.Count!=4) ||
            desc->SampleDesc.Quality ||
            desc->CPUAccessFlags || desc->MiscFlags) return DXGI_ERROR_UNSUPPORTED;
        *span=0;
        return S_OK;
    }
    if (desc->SampleDesc.Count==4) {
        if ((desc->Format!=DXGI_FORMAT_R8G8B8A8_UNORM && desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM) ||
            desc->BindFlags!=D3D11_BIND_RENDER_TARGET || desc->Usage!=D3D11_USAGE_DEFAULT ||
            desc->Width>GRAPHICS_RENDER_TARGET_MAX_EDGE || desc->Height>GRAPHICS_RENDER_TARGET_MAX_EDGE ||
            desc->ArraySize!=1 || desc->SampleDesc.Quality || desc->CPUAccessFlags || desc->MiscFlags)
            return DXGI_ERROR_UNSUPPORTED;
        *span=0;
        return S_OK;
    }
#endif
    UINT max_edge=128;
    BOOL sampled=FALSE;
    BOOL valid_color=desc->Format==DXGI_FORMAT_B8G8R8A8_UNORM;
#ifdef EXECUTE_D3D11_RTV_FIXTURE
    valid_color |= desc->Format==DXGI_FORMAT_R8G8B8A8_UNORM && desc->BindFlags==D3D11_BIND_RENDER_TARGET;
    BOOL render_target=desc->BindFlags==D3D11_BIND_RENDER_TARGET;
#ifdef EXECUTE_DXGI_RUNTIME
    render_target |= desc->BindFlags==(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE);
    sampled=desc->BindFlags==D3D11_BIND_SHADER_RESOURCE;
    if (sampled) {
        max_edge=GRAPHICS_RENDER_TARGET_MAX_EDGE;
        valid_color |= (desc->Format==DXGI_FORMAT_A8_UNORM || srgb_color(desc->Format)) &&
                       desc->Usage!=D3D11_USAGE_DYNAMIC;
        if (bc_block_size(desc->Format) && desc->Usage!=D3D11_USAGE_DYNAMIC) {
            if ((desc->Width|desc->Height)&3) return E_INVALIDARG;
            valid_color=TRUE;
        }
    }
    valid_color |= (render_target || sampled) && desc->Format==DXGI_FORMAT_R8G8B8A8_UNORM;
#endif
    if (!initial && render_target) max_edge=GRAPHICS_RENDER_TARGET_MAX_EDGE;
#endif
    const BOOL sampled_chain=sampled && desc->Usage!=D3D11_USAGE_DYNAMIC;
    /* GENERATE_MIPS permits a one-level render target. GenerateMips has
     * no lower levels to write, and GetDesc must still expose the flag. */
    const BOOL single_level_mips=mips==1 && desc->MiscFlags==D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if ((desc->MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE) && (desc->Width!=desc->Height || desc->ArraySize%6))
        return E_INVALIDARG;
    if (desc->Width>max_edge || desc->Height>max_edge ||
        (!sampled_chain && (mips!=1 || desc->ArraySize!=1)) || desc->ArraySize>256 ||
        (UINT64)desc->Width*desc->Height*desc->ArraySize>16777216 ||
        !valid_color || desc->SampleDesc.Count!=1 ||
        desc->SampleDesc.Quality ||
        (desc->Usage!=D3D11_USAGE_DEFAULT && !(sampled &&
            (desc->Usage==D3D11_USAGE_IMMUTABLE || desc->Usage==D3D11_USAGE_DYNAMIC))) ||
        (desc->CPUAccessFlags && desc->Usage!=D3D11_USAGE_DYNAMIC) ||
        (desc->MiscFlags && !single_level_mips && !(sampled_chain && desc->MiscFlags==D3D11_RESOURCE_MISC_TEXTURECUBE)) ||
#ifdef EXECUTE_D3D11_RTV_FIXTURE
        (desc->BindFlags && !render_target && !sampled)
#else
        desc->BindFlags
#endif
        )
        return DXGI_ERROR_UNSUPPORTED;
    *span=0;
    if (initial)
    {
        const UINT pixel=desc->Format==DXGI_FORMAT_A8_UNORM ? 1 : 4,block=bc_block_size(desc->Format);
        for (UINT i=0;i<desc->ArraySize*mips;i++) {
            const UINT w=max(1,desc->Width>>(i%mips)),h=max(1,desc->Height>>(i%mips));
            const UINT stride=block ? ((w+3)/4)*block : w*pixel,rows=block ? (h+3)/4 : h;
            if (!initial[i].pSysMem || initial[i].SysMemPitch<stride) return E_INVALIDARG;
            const UINT64 size=(UINT64)(rows-1)*initial[i].SysMemPitch+stride;
            if (size>(sampled ? (UINT64)max_edge*max_edge*4 : 65536)) return E_INVALIDARG;
            if (!i) *span=(UINT)size;
        }
    }
    return S_OK;
}

/* GFX_UPLOAD keeps the original pitched source for RGBA/BGRA. D3D A8
 * samples as (0,0,0,a), so expand only that format before submission. */
static HRESULT upload_texture_level(struct browser_surface *surface,UINT index,UINT w,UINT h,
                                    const void *data,UINT pitch)
{
    const UINT block=bc_block_size(surface->desc.Format);
    if (block) {
        /* Width carries the subresource. The high half of height carries
         * the DXGI format so the worker can validate the exact guest span. */
        UINT bytes=((h-1)/4)*pitch+((w+3)/4)*block;
        return bridge_status(gfx_call((struct gfx_request){GFX_UPLOAD,surface->resource,
            w|(index<<16),h|(surface->desc.Format<<16),pitch,bytes,(UINT_PTR)data}));
    }
    UINT *rgba=NULL;
    if (surface->desc.Format==DXGI_FORMAT_A8_UNORM) {
        if (!(rgba=heap_alloc(w*h*4))) return E_OUTOFMEMORY;
        for (UINT y=0;y<h;y++) {
            const BYTE *row=(const BYTE *)data+(SIZE_T)y*pitch;
            for (UINT x=0;x<w;x++) rgba[y*w+x]=(UINT)row[x]<<24;
        }
        data=rgba;
        pitch=w*4;
    }
    UINT status=gfx_call((struct gfx_request){GFX_UPLOAD,surface->resource,w|(index<<16),h,
        pitch,(h-1)*pitch+w*4,(UINT_PTR)data});
    heap_free(rgba);
    return bridge_status(status);
}

HRESULT WINAPI ExecuteDxgiUploadD3D11Texture2D(IDXGIDevice *device,IDXGISurface *texture,
        const D3D11_TEXTURE2D_DESC *desc,const D3D11_SUBRESOURCE_DATA *source)
{
    struct browser_surface *surface=retain_issued_surface(device,texture);
    if (!surface) return E_INVALIDARG;
    UINT span=0;
    HRESULT hr=validate_texture2d_leaf(desc,source,&span);
    if (SUCCEEDED(hr) && (!span || surface->desc.Width!=desc->Width || surface->desc.Height!=desc->Height ||
        surface->desc.Format!=desc->Format))
        hr=E_INVALIDARG;
    if (SUCCEEDED(hr))
    {
        if (InterlockedCompareExchange(&surface->busy,2,0)) hr=DXGI_ERROR_INVALID_CALL;
        else
        {
            const UINT mips=texture_mip_count(desc);
            for (UINT i=0;i<desc->ArraySize*mips;i++) {
                UINT w=max(1,desc->Width>>(i%mips)),h=max(1,desc->Height>>(i%mips));
                hr=upload_texture_level(surface,i,w,h,source[i].pSysMem,source[i].SysMemPitch);
                if (FAILED(hr)) break;
            }
            if (SUCCEEDED(hr)) surface->uploaded=TRUE;
            InterlockedExchange(&surface->busy,0);
        }
    }
    IDXGISurface_Release(texture);
    return hr;
}

HRESULT WINAPI ExecuteDxgiCreateD3D11Texture2D(IDXGIDevice *device,const D3D11_TEXTURE2D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *initial,IDXGISurface **out)
{
    if (out) *out=NULL;
    wined3d_mutex_lock();
    BOOL live=!!find_browser_device(device);
    wined3d_mutex_unlock();
    if (!live) return E_INVALIDARG;
    UINT span=0;
    HRESULT hr=validate_texture2d_leaf(desc,initial,&span);
    if (FAILED(hr)) return hr;
    if (!out) return S_FALSE; // Validate only, no allocation or GPU submission.
    const DXGI_SURFACE_DESC native_desc={desc->Width,desc->Height,desc->Format,desc->SampleDesc};
    IDXGISurface *surface=NULL;
    if (FAILED(hr=create_surface_texture(device,&native_desc,desc->Usage==D3D11_USAGE_DYNAMIC,
            !!(desc->BindFlags&D3D11_BIND_RENDER_TARGET),FALSE,texture_mip_count(desc),desc->ArraySize,&surface))) return hr;
    if (initial && FAILED(hr=ExecuteDxgiUploadD3D11Texture2D(device,surface,desc,initial)))
    {
        IDXGISurface_Release(surface);
        return hr;
    }
    *out=surface;
    return S_OK;
}
