/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine's D3D10 entry points select a DXGI adapter and create the swapchain.
 * The browser supplies the D3D10Core device on that adapter. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d10.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#define TRACE(...)
#define WARN(...)
#define ERR(...)
#define FIXME(...)

HRESULT WINAPI ExecuteDxgiCreateBrowserDevice(IDXGIAdapter1 *, UINT, D3D_FEATURE_LEVEL, ID3D11Device **);

static HRESULT D3D10CoreCreateDevice(IDXGIFactory *factory, IDXGIAdapter *adapter,
        UINT flags, D3D_FEATURE_LEVEL level, ID3D10Device **out)
{
    IDXGIAdapter1 *selected;
    ID3D11Device *device;
    HRESULT hr;
    if (flags & ~(D3D10_CREATE_DEVICE_SINGLETHREADED | D3D10_CREATE_DEVICE_BGRA_SUPPORT))
        return DXGI_ERROR_UNSUPPORTED;
    if (FAILED(hr=IDXGIAdapter_QueryInterface(adapter,&IID_IDXGIAdapter1,(void **)&selected))) return hr;
    hr=ExecuteDxgiCreateBrowserDevice(selected,flags,level,&device);
    IDXGIAdapter1_Release(selected);
    if (FAILED(hr)) return hr;
    hr=ID3D11Device_QueryInterface(device,&IID_ID3D10Device,(void **)out);
    ID3D11Device_Release(device);
    return hr;
}

#include "wine-d3d10-entry.inc"
