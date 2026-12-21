/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Explicit browser preview. Keep this DLL out of native WARP resolution. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>

HRESULT WINAPI ExecuteDxgiCreateBrowserDevice(IDXGIAdapter1 *, UINT, D3D_FEATURE_LEVEL, ID3D11Device **);

HRESULT WINAPI D3D11CreateDeviceAndSwapChain(IDXGIAdapter *adapter, D3D_DRIVER_TYPE driver,
        HMODULE software, UINT flags, const D3D_FEATURE_LEVEL *levels, UINT count, UINT sdk,
        const DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **chain, ID3D11Device **out,
        D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **context)
{
    if (out) *out=NULL;
    if (context) *context=NULL;
    if (chain) *chain=NULL;
    if (level) *level=0;
    if (sdk!=D3D11_SDK_VERSION || (count && !levels) || (chain && !desc) ||
        (adapter && driver!=D3D_DRIVER_TYPE_UNKNOWN)) return E_INVALIDARG;
    if ((!adapter && driver!=D3D_DRIVER_TYPE_HARDWARE) || software ||
        (flags & ~(D3D11_CREATE_DEVICE_SINGLETHREADED | D3D11_CREATE_DEVICE_PREVENT_ALTERING_LAYER_SETTINGS_FROM_REGISTRY |
                D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT |
                D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS))) return DXGI_ERROR_UNSUPPORTED;
    D3D_FEATURE_LEVEL chosen=D3D_FEATURE_LEVEL_11_0;
    if (count) {
        UINT i=0;
        while (i<count && levels[i]!=D3D_FEATURE_LEVEL_11_0 && levels[i]!=D3D_FEATURE_LEVEL_10_1 &&
                levels[i]!=D3D_FEATURE_LEVEL_10_0 && levels[i]!=D3D_FEATURE_LEVEL_9_3) ++i;
        if (i==count) return DXGI_ERROR_UNSUPPORTED;
        chosen=levels[i];
    }
    IDXGIFactory1 *factory=NULL;
    IDXGIAdapter1 *selected=NULL;
    ID3D11Device *device=NULL;
    HRESULT hr;
    if (adapter) {
        hr=IDXGIAdapter_QueryInterface(adapter,&IID_IDXGIAdapter1,(void **)&selected);
        if (SUCCEEDED(hr)) hr=IDXGIAdapter1_GetParent(selected,&IID_IDXGIFactory1,(void **)&factory);
    } else {
        hr=CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory);
        if (SUCCEEDED(hr)) hr=IDXGIFactory1_EnumAdapters1(factory,0,&selected);
    }
    if (SUCCEEDED(hr)) hr=ExecuteDxgiCreateBrowserDevice(selected,flags,chosen,&device);
    if (SUCCEEDED(hr) && chain)
        hr=IDXGIFactory1_CreateSwapChain(factory,(IUnknown *)device,(DXGI_SWAP_CHAIN_DESC *)desc,chain);
    if (SUCCEEDED(hr)) {
        if (context) ID3D11Device_GetImmediateContext(device,context);
        if (level) *level=chosen;
        if (out) { *out=device; device=NULL; }
        if (!out && !context && !chain) hr=S_FALSE;
    }
    if (device) ID3D11Device_Release(device);
    if (selected) IDXGIAdapter1_Release(selected);
    if (factory) IDXGIFactory1_Release(factory);
    return hr;
}

HRESULT WINAPI D3D11CreateDevice(IDXGIAdapter *adapter, D3D_DRIVER_TYPE driver,
        HMODULE software, UINT flags, const D3D_FEATURE_LEVEL *levels, UINT count, UINT sdk,
        ID3D11Device **device, D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **context)
{
    return D3D11CreateDeviceAndSwapChain(adapter,driver,software,flags,levels,count,sdk,
            NULL,NULL,device,level,context);
}
