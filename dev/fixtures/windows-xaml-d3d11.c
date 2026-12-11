/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <d3d11.h>
#include <dxgi1_2.h>

static IDXGIAdapter1 *find_warp_adapter(HMODULE dxgi)
{
    static const IID factory_iid={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
    HRESULT (WINAPI *create)(REFIID,void **)=(void *)GetProcAddress(dxgi,"CreateDXGIFactory1");
    IDXGIFactory1 *factory=NULL;
    if (!create) ExitProcess(51);
    HRESULT hr=create(&factory_iid,(void **)&factory);
    if (FAILED(hr)) ExitProcess(hr);

    for (UINT index=0;;index++) {
        IDXGIAdapter1 *adapter=NULL;
        hr=IDXGIFactory1_EnumAdapters1(factory,index,&adapter);
        if (FAILED(hr)) ExitProcess(hr);

        DXGI_ADAPTER_DESC1 desc;
        hr=IDXGIAdapter1_GetDesc1(adapter,&desc);
        if (FAILED(hr)) ExitProcess(hr);
        if (desc.VendorId==0x1414 && desc.DeviceId==0x8c &&
            (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) {
            IDXGIFactory1_Release(factory);
            return adapter;
        }
        IDXGIAdapter1_Release(adapter);
    }
}

void start(void)
{
    static const D3D_FEATURE_LEVEL levels[]={
        D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,D3D_FEATURE_LEVEL_9_3,D3D_FEATURE_LEVEL_9_2,D3D_FEATURE_LEVEL_9_1,
    };
    /* The Windows host enables the guest WARP profile for an unpackaged
     * probe when it resolves the actual system driver module. */
    HMODULE warp=load_system_library(L"d3d10warp.dll");
    if (!warp) ExitProcess(49);
    HMODULE dxgi=load_system_library(L"dxgi.dll");
    if (!dxgi) ExitProcess(50);
    HMODULE d3d=load_system_library(L"d3d11.dll");
    if (!d3d) ExitProcess(52);
    PFN_D3D11_CREATE_DEVICE create=(void *)GetProcAddress(d3d,"D3D11CreateDevice");
    if (!create) ExitProcess(53);

    IDXGIAdapter1 *adapter=find_warp_adapter(dxgi);
    const UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    ID3D11Device *device=NULL;
    ID3D11DeviceContext *context=NULL;
    D3D_FEATURE_LEVEL level=0;
    HRESULT hr=create((IDXGIAdapter *)adapter,D3D_DRIVER_TYPE_UNKNOWN,
                      NULL,flags,levels,ARRAYSIZE(levels),D3D11_SDK_VERSION,
                      &device,&level,&context);
    IDXGIAdapter1_Release(adapter);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device || !context || ID3D11Device_GetFeatureLevel(device)!=level) ExitProcess(54);
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    FreeLibrary(d3d);
    FreeLibrary(dxgi);
    FreeLibrary(warp);
    for (UINT i=0;i<ARRAYSIZE(levels);i++)
        if (levels[i]==level) ExitProcess(42);
    ExitProcess(55);
}

