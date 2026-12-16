/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The browser desktop exposes one logical display. It has no physical PCI
 * identity, exclusive modes, software rasterizer or driver installation. */
static UINT WINAPI factory_GetAdapterCount(IDirect3D9 *iface)
{ return 1; }

static HMONITOR WINAPI factory_GetAdapterMonitor(IDirect3D9 *iface,UINT adapter)
{
    if (adapter) return NULL;
    return MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
}

static HRESULT WINAPI factory_GetAdapterIdentifier(IDirect3D9 *iface,UINT adapter,DWORD flags,
        D3DADAPTER_IDENTIFIER9 *id)
{
    if (adapter || !id) return D3DERR_INVALIDCALL;
    __stosb((BYTE *)id,0,sizeof(*id));
    static const char driver[]="WebGL 2", description[]="Execute WebGL 2", name[]="\\\\.\\DISPLAY1";
    __movsb((BYTE *)id->Driver,(const BYTE *)driver,sizeof(driver));
    __movsb((BYTE *)id->Description,(const BYTE *)description,sizeof(description));
    __movsb((BYTE *)id->DeviceName,(const BYTE *)name,sizeof(name));
    id->DriverVersion.HighPart=2;
    id->DeviceIdentifier=(GUID){0xc8409a41,0x9dc8,0x4015,{0x99,0x63,0xcb,0x6b,0x20,0x6e,0x66,0xc0}};
    return D3D_OK;
}

static HRESULT WINAPI factory_GetAdapterDisplayMode(IDirect3D9 *iface,UINT adapter,D3DDISPLAYMODE *out)
{
    if (adapter || !out) return D3DERR_INVALIDCALL;
    DEVMODEW dm;
    __stosb((BYTE *)&dm,0,sizeof(dm));
    dm.dmSize=sizeof(dm);
    if (EnumDisplaySettingsW(NULL,ENUM_CURRENT_SETTINGS,&dm) && dm.dmPelsWidth && dm.dmPelsHeight)
        *out=(D3DDISPLAYMODE){dm.dmPelsWidth,dm.dmPelsHeight,dm.dmDisplayFrequency,D3DFMT_X8R8G8B8};
    else
        *out=(D3DDISPLAYMODE){GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN),0,D3DFMT_X8R8G8B8};
    return out->Width && out->Height ? D3D_OK : D3DERR_NOTAVAILABLE;
}
static UINT WINAPI factory_GetAdapterModeCount(IDirect3D9 *iface,UINT adapter,D3DFORMAT format)
{ return !adapter && format==D3DFMT_X8R8G8B8; }
static HRESULT WINAPI factory_EnumAdapterModes(IDirect3D9 *iface,UINT adapter,D3DFORMAT format,
        UINT mode,D3DDISPLAYMODE *out)
{
    if (mode>=factory_GetAdapterModeCount(iface,adapter,format)) return D3DERR_INVALIDCALL;
    return factory_GetAdapterDisplayMode(iface,adapter,out);
}

static HRESULT WINAPI factory_CheckDeviceType(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,
        D3DFORMAT display,D3DFORMAT back,BOOL windowed)
{
    if (adapter) return D3DERR_INVALIDCALL;
    if (type!=D3DDEVTYPE_HAL || (!windowed && !D3D9_RUNTIME) || display!=D3DFMT_X8R8G8B8) return D3DERR_NOTAVAILABLE;
    return (windowed && (back==D3DFMT_UNKNOWN || (D3D9_RUNTIME && back==D3DFMT_A8R8G8B8))) ||
        back==display ? D3D_OK : D3DERR_NOTAVAILABLE;
}

#include "surface-formats.h"
static UINT texture_block_bytes(D3DFORMAT format)
{ return D3D9_RUNTIME ? surface_block_bytes(format) : 0; }
static HRESULT WINAPI factory_CheckDeviceFormat(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,
        D3DFORMAT fmt,DWORD usage,D3DRESOURCETYPE resource,D3DFORMAT check)
{
    if (adapter) return D3DERR_INVALIDCALL;
    if (type!=D3DDEVTYPE_HAL || fmt!=D3DFMT_X8R8G8B8) return D3DERR_NOTAVAILABLE;
    if (D3D9_RUNTIME && resource==D3DRTYPE_TEXTURE && usage==D3DUSAGE_RENDERTARGET &&
        (check==D3DFMT_A8R8G8B8 || check==D3DFMT_X8R8G8B8)) return D3D_OK;
    /* All sampleable formats have filterable WebGL2 storage. */
    DWORD sample_usage=D3DUSAGE_DYNAMIC | (D3D9_RUNTIME ? D3DUSAGE_QUERY_FILTER : 0);
    if (resource==D3DRTYPE_TEXTURE && !(usage&~sample_usage) &&
        (texture_pixel_bytes(check) || texture_block_bytes(check))) return D3D_OK;
    if (usage==D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING &&
        (resource==D3DRTYPE_TEXTURE || resource==D3DRTYPE_SURFACE) && check==fmt) return D3D_OK;
    if (resource==D3DRTYPE_SURFACE) {
        if (D3D9_RUNTIME && !usage && (texture_pixel_bytes(check) || texture_block_bytes(check))) return D3D_OK;
        if ((check==D3DFMT_X8R8G8B8 || (D3D9_RUNTIME && check==D3DFMT_A8R8G8B8)) &&
            !(usage&~D3DUSAGE_RENDERTARGET)) return D3D_OK;
        if (check==D3DFMT_D24S8 && usage==D3DUSAGE_DEPTHSTENCIL) return D3D_OK;
    }
    if (!(usage&~D3DUSAGE_WRITEONLY)) {
        if (resource==D3DRTYPE_INDEXBUFFER && (check==D3DFMT_INDEX16 || check==D3DFMT_INDEX32)) return D3D_OK;
        if (resource==D3DRTYPE_VERTEXBUFFER && check==D3DFMT_VERTEXDATA) return D3D_OK;
    }
    return D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI factory_CheckDepthStencilMatch(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,
        D3DFORMAT fmt,D3DFORMAT render,D3DFORMAT depth)
{
    HRESULT hr=factory_CheckDeviceType(iface,adapter,type,fmt,render,TRUE);
    if (FAILED(hr)) return hr;
    return factory_CheckDeviceFormat(iface,adapter,type,fmt,D3DUSAGE_DEPTHSTENCIL,D3DRTYPE_SURFACE,depth);
}

static HRESULT WINAPI factory_CheckDeviceMultiSampleType(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,
        D3DFORMAT fmt,BOOL windowed,D3DMULTISAMPLE_TYPE samples,DWORD *quality)
{
    if (adapter || (UINT)samples>D3DMULTISAMPLE_16_SAMPLES) return D3DERR_INVALIDCALL;
    if ((!windowed && !D3D9_RUNTIME) || type!=D3DDEVTYPE_HAL || samples ||
        (fmt!=D3DFMT_X8R8G8B8 && fmt!=D3DFMT_D24S8 && !(D3D9_RUNTIME && fmt==D3DFMT_A8R8G8B8))) return D3DERR_NOTAVAILABLE;
    if (quality) *quality=1;
    return D3D_OK;
}

static HRESULT WINAPI factory_CheckDeviceFormatConversion(IDirect3D9 *iface,UINT adapter,
        D3DDEVTYPE type,D3DFORMAT source,D3DFORMAT target)
{
    if (adapter) return D3DERR_INVALIDCALL;
    return type==D3DDEVTYPE_HAL && source==target && target==D3DFMT_X8R8G8B8 ?
        D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI factory_GetDeviceCaps(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,D3DCAPS9 *caps)
{
    if (adapter || !caps) return D3DERR_INVALIDCALL;
    if (type!=D3DDEVTYPE_HAL) return D3DERR_NOTAVAILABLE;
    __stosb((BYTE *)caps,0,sizeof(*caps));
    caps->DeviceType=type;
    caps->NumberOfAdaptersInGroup=1;
    caps->PresentationIntervals=D3DPRESENT_INTERVAL_IMMEDIATE;
    caps->DevCaps=D3DDEVCAPS_HWRASTERIZATION|D3DDEVCAPS_HWTRANSFORMANDLIGHT|
                  D3DDEVCAPS_DRAWPRIMITIVES2|D3DDEVCAPS_EXECUTESYSTEMMEMORY;
    caps->PrimitiveMiscCaps=D3DPMISCCAPS_CULLNONE|D3DPMISCCAPS_COLORWRITEENABLE;
    caps->RasterCaps=D3DPRASTERCAPS_SCISSORTEST|D3DPRASTERCAPS_ZTEST;
    caps->PrimitiveMiscCaps|=D3DPMISCCAPS_BLENDOP;
    caps->DestBlendCaps=D3DPBLENDCAPS_ZERO|D3DPBLENDCAPS_ONE|D3DPBLENDCAPS_SRCCOLOR|
        D3DPBLENDCAPS_INVSRCCOLOR|D3DPBLENDCAPS_SRCALPHA|D3DPBLENDCAPS_INVSRCALPHA|
        D3DPBLENDCAPS_DESTCOLOR|D3DPBLENDCAPS_INVDESTCOLOR|D3DPBLENDCAPS_DESTALPHA|D3DPBLENDCAPS_INVDESTALPHA;
    caps->SrcBlendCaps=caps->DestBlendCaps|D3DPBLENDCAPS_SRCALPHASAT;
    caps->ZCmpCaps=D3DPCMPCAPS_LESSEQUAL;
    caps->Caps2=D3DCAPS2_DYNAMICTEXTURES;
    caps->DevCaps|=D3DDEVCAPS_TEXTUREVIDEOMEMORY;
    caps->MaxTextureWidth=caps->MaxTextureHeight=caps->MaxTextureAspectRatio=4096;
    caps->TextureCaps=D3DPTEXTURECAPS_ALPHA|D3DPTEXTURECAPS_MIPMAP;
    caps->MaxTextureBlendStages=caps->MaxSimultaneousTextures=D3D9_RUNTIME ? 4 : 1;
    if (D3D9_RUNTIME) {
        caps->MaxActiveLights=8;
        caps->ZCmpCaps=caps->AlphaCmpCaps=0xff;
        caps->TextureOpCaps=D3DTEXOPCAPS_DISABLE|D3DTEXOPCAPS_SELECTARG1|D3DTEXOPCAPS_SELECTARG2|
            D3DTEXOPCAPS_MODULATE|D3DTEXOPCAPS_MODULATE2X|D3DTEXOPCAPS_MODULATE4X|
            D3DTEXOPCAPS_ADD|D3DTEXOPCAPS_SUBTRACT;
        caps->TextureFilterCaps=D3DPTFILTERCAPS_MINFPOINT|D3DPTFILTERCAPS_MAGFPOINT|
            D3DPTFILTERCAPS_MINFLINEAR|D3DPTFILTERCAPS_MAGFLINEAR|D3DPTFILTERCAPS_MIPFPOINT|
            D3DPTFILTERCAPS_MIPFLINEAR;
        UINT limit=GuiRequest(NULL,0xffff0101u,6,NULL);
        caps->MaxAnisotropy=limit>=2 && limit<=16 ? limit : 1;
        if (caps->MaxAnisotropy>1) {
            caps->RasterCaps|=D3DPRASTERCAPS_ANISOTROPY;
            caps->TextureFilterCaps|=D3DPTFILTERCAPS_MINFANISOTROPIC|D3DPTFILTERCAPS_MAGFANISOTROPIC;
        }
        caps->TextureAddressCaps=D3DPTADDRESSCAPS_WRAP|D3DPTADDRESSCAPS_MIRROR|D3DPTADDRESSCAPS_CLAMP;
    }
    caps->MaxPrimitiveCount=D3D9_RUNTIME ? 1048576 : 65536/48;
    caps->MaxVertexIndex=D3D9_RUNTIME ? 0xffffff : 65536/20-1;
    caps->MaxStreams=MAX_STREAMS;
    caps->MaxStreamStride=256;
    caps->NumSimultaneousRTs=1;
    caps->MaxVertexW=1e10f;
    return D3D_OK;
}

static HRESULT WINAPI device_GetDeviceCaps(IDirect3DDevice9 *iface,D3DCAPS9 *caps)
{ return factory_GetDeviceCaps(device_impl(iface)->parent,0,D3DDEVTYPE_HAL,caps); }
static HRESULT WINAPI device_GetDisplayMode(IDirect3DDevice9 *iface,UINT chain,D3DDISPLAYMODE *mode)
{ return factory_GetAdapterDisplayMode(device_impl(iface)->parent,chain,mode); }
static HRESULT WINAPI device_GetCreationParameters(IDirect3DDevice9 *iface,D3DDEVICE_CREATION_PARAMETERS *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    *out=(D3DDEVICE_CREATION_PARAMETERS){0,D3DDEVTYPE_HAL,device->hwnd,device->behavior};
    return D3D_OK;
}
