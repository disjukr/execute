/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <dxgi1_6.h>

void start(void)
{
    static const IID factory_iid={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
    static const IID adapter_iid={0x29038f61,0x3839,0x4626,{0x91,0xfd,0x08,0x68,0x79,0x01,0x1a,0x05}};
    HMODULE dxgi=LoadLibraryW(L"dxgi.dll");
    HMODULE warp=load_system_library(L"d3d10warp.dll");
    if (!dxgi || !warp) ExitProcess(1);
    HRESULT (WINAPI *create)(REFIID,void **)=(void *)GetProcAddress(dxgi,"CreateDXGIFactory1");
    IDXGIFactory1 *factory=NULL;
    if (!create || FAILED(create(&factory_iid,(void **)&factory))) ExitProcess(2);
    IDXGIAdapter *adapter=NULL;
    HRESULT hr=IDXGIFactory1_CreateSoftwareAdapter(factory,warp,&adapter);
    if (FAILED(hr)) ExitProcess(hr);
    FreeLibrary(warp);
    IDXGIFactory1_Release(factory);
    IDXGIAdapter1 *extended=NULL;
    if (!adapter || FAILED(IDXGIAdapter_QueryInterface(adapter,&adapter_iid,(void **)&extended))) ExitProcess(3);
    IDXGIAdapter_Release(adapter);
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(IDXGIAdapter1_GetDesc1(extended,&desc)) || !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        || !desc.Description[0] || (!desc.AdapterLuid.LowPart && !desc.AdapterLuid.HighPart)) ExitProcess(4);
    IDXGIAdapter1_Release(extended);
    FreeLibrary(dxgi);
    ExitProcess(42);
}
