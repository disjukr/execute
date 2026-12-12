/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>

static void check(HRESULT hr)
{
    if (FAILED(hr)) ExitProcess(hr);
}

extern "C" void check_surface_factory(ID3D11Device *device,ID3D11DeviceContext *context)
{
    IDCompositionDesktopDevice *desktop;
    check(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),(void **)&desktop));
    IDCompositionSurfaceFactory *factory;
    check(desktop->CreateSurfaceFactory(device,&factory));
    WNDCLASSW wc={};
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpfnWndProc=DefWindowProcW;
    wc.lpszClassName=L"FactoryProbe";
    if (!RegisterClassW(&wc)) ExitProcess(73);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Factory",WS_POPUP,0,0,321,225,
                              nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!hwnd) ExitProcess(72);
    IDCompositionTarget *target;
    check(desktop->CreateTargetForHwnd(hwnd,TRUE,&target));
    const DXGI_FORMAT formats[]={DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM};
    for (DXGI_FORMAT format : formats) {
        IDCompositionSurface *surface;
        check(factory->CreateSurface(321,225,format,
                                     DXGI_ALPHA_MODE_PREMULTIPLIED,&surface));
        IDCompositionVisual2 *visual;
        check(desktop->CreateVisual(&visual));
        check(visual->SetContent(surface));
        check(target->SetRoot(visual));
        RECT dirty={5,6,31,25};
        POINT offset;
        IDXGISurface *update;
        if (surface->BeginDraw(&dirty,__uuidof(IDXGISurface),(void **)&update,&offset)!=E_INVALIDARG)
            ExitProcess(71);
        for (int i=0;i<2;i++) {
            ID3D11Texture2D *texture;
            const RECT *rect=i ? &dirty : nullptr;
            if (format==DXGI_FORMAT_R8G8B8A8_UNORM) {
                check(surface->BeginDraw(rect,__uuidof(ID3D11Texture2D),(void **)&texture,&offset));
            } else {
                check(surface->BeginDraw(rect,__uuidof(IDXGISurface),(void **)&update,&offset));
                check(update->QueryInterface(__uuidof(ID3D11Texture2D),(void **)&texture));
                update->Release();
            }
            D3D11_TEXTURE2D_DESC desc;
            texture->GetDesc(&desc);
            if (desc.Format!=format) ExitProcess(74);
            ID3D11RenderTargetView *view;
            check(device->CreateRenderTargetView(texture,nullptr,&view));
            texture->Release();
            const FLOAT rgba[]={float(i),0,1,1};
            context->ClearRenderTargetView(view,rgba);
            view->Release();
            check(surface->EndDraw());
            check(desktop->Commit());
        }
        visual->Release();
        surface->Release();
    }
    factory->Release();
    target->Release();
    DestroyWindow(hwnd);
    desktop->Release();
}
