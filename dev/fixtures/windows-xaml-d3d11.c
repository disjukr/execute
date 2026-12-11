/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <d3d11.h>
#include <d3d11_4.h>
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

#ifdef PROBE_READBACK
static void check_readback(ID3D11Device *device, ID3D11DeviceContext *context)
{
    enum { width=7, height=3 };
    static const FLOAT clear_color[]={1.0f,1.0f,0.0f,1.0f};
    static const BYTE expected[]={0,255,255,255};
    D3D11_TEXTURE2D_DESC desc={
        .Width=width, .Height=height, .MipLevels=1, .ArraySize=1,
        .Format=DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc={.Count=1},
        .Usage=D3D11_USAGE_DEFAULT, .BindFlags=D3D11_BIND_RENDER_TARGET,
    };
    ID3D11Texture2D *target=NULL, *staging=NULL;
    ID3D11RenderTargetView *view=NULL;
    HRESULT hr=ID3D11Device_CreateTexture2D(device,&desc,NULL,&target);
    if (FAILED(hr)) ExitProcess(hr);
    if (!target) ExitProcess(56);
    hr=ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)target,NULL,&view);
    if (FAILED(hr)) ExitProcess(hr);
    if (!view) ExitProcess(57);

    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    hr=ID3D11Device_CreateTexture2D(device,&desc,NULL,&staging);
    if (FAILED(hr)) ExitProcess(hr);
    if (!staging) ExitProcess(58);

    ID3D11DeviceContext_ClearRenderTargetView(context,view,clear_color);
    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource *)staging,(ID3D11Resource *)target);
    D3D11_MAPPED_SUBRESOURCE map;
    hr=ID3D11DeviceContext_Map(context,(ID3D11Resource *)staging,0,D3D11_MAP_READ,0,&map);
    if (FAILED(hr)) ExitProcess(hr);
    if (!map.pData || map.RowPitch<width*sizeof(expected)) ExitProcess(59);
    for (UINT y=0;y<height;y++) {
        const BYTE *row=(const BYTE *)map.pData+y*map.RowPitch;
        for (UINT x=0;x<width;x++)
            for (UINT channel=0;channel<sizeof(expected);channel++)
                if (row[x*sizeof(expected)+channel]!=expected[channel]) ExitProcess(60);
    }
    ID3D11DeviceContext_Unmap(context,(ID3D11Resource *)staging,0);
    ID3D11Texture2D_Release(staging);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(target);
}
#endif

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

    static const IID device4_iid={0x8992ab71,0x02e6,0x4b8d,{0xba,0x48,0xb0,0x56,0xdc,0xda,0x42,0xc4}};
    ID3D11Device4 *device4=NULL;
    hr=ID3D11Device_QueryInterface(device,&device4_iid,(void **)&device4);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device4) ExitProcess(61);
    HANDLE removed=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!removed) ExitProcess(62);
    DWORD cookie=MAXDWORD;
    hr=ID3D11Device4_RegisterDeviceRemovedEvent(device4,removed,&cookie);
    if (FAILED(hr)) ExitProcess(hr);
    if (cookie==MAXDWORD || WaitForSingleObject(removed,0)!=WAIT_TIMEOUT) ExitProcess(63);

#ifdef PROBE_READBACK
    check_readback(device,context);
#endif
    if (ID3D11Device_GetDeviceRemovedReason(device)!=S_OK ||
        WaitForSingleObject(removed,0)!=WAIT_TIMEOUT) ExitProcess(64);
    ID3D11Device4_UnregisterDeviceRemoved(device4,cookie);
    ID3D11Device4_Release(device4);
    if (!SetEvent(removed) || WaitForSingleObject(removed,0)!=WAIT_OBJECT_0 || !CloseHandle(removed))
        ExitProcess(65);
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    FreeLibrary(d3d);
    FreeLibrary(dxgi);
    FreeLibrary(warp);
    for (UINT i=0;i<ARRAYSIZE(levels);i++)
        if (levels[i]==level) ExitProcess(42);
    ExitProcess(55);
}

