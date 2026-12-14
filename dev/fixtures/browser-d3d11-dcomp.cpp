// SPDX-License-Identifier: MIT
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>

static void check(HRESULT hr) { if (FAILED(hr)) ExitProcess(hr); }

extern "C" void start()
{
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context));
    WNDCLASSW wc={};
    wc.lpfnWndProc=DefWindowProcW;
    wc.lpszClassName=L"ExecuteGpuSurface";
    if (!RegisterClassW(&wc)) ExitProcess(71);
    HWND window=CreateWindowExW(0,wc.lpszClassName,L"D3D11 composition",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
            0,0,200,160,nullptr,nullptr,nullptr,nullptr);
    if (!window) ExitProcess(72);
    IDCompositionDesktopDevice *scene;
    check(DCompositionCreateDevice3(device,__uuidof(IDCompositionDesktopDevice),(void **)&scene));
    // WinAppSDK draws wide RGBA rows using a separate surface factory.
    IDCompositionSurfaceFactory *factory;
    check(scene->CreateSurfaceFactory(device,&factory));
    IDCompositionSurface *row;
    check(factory->CreateSurface(750,33,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,&row));
    factory->Release();
    ID3D11Texture2D *tile;
    POINT origin;
    check(row->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&tile,&origin));
    ID3D11RenderTargetView *rowView;
    check(device->CreateRenderTargetView(tile,nullptr,&rowView));
    const float transparent[4]={};
    context->ClearRenderTargetView(rowView,transparent);
    rowView->Release();
    tile->Release();
    check(row->EndDraw());
    RECT dirty={22,11,169,24};
    check(row->BeginDraw(&dirty,__uuidof(ID3D11Texture2D),(void **)&tile,&origin));
    if (origin.x!=dirty.left || origin.y!=dirty.top) ExitProcess(74);
    tile->Release();
    check(row->EndDraw());
    row->Release();
    IDCompositionTarget *target;
    check(scene->CreateTargetForHwnd(window,TRUE,&target));
    IDCompositionVisual2 *visual;
    check(scene->CreateVisual(&visual));
    IDCompositionSurface *surface;
    check(scene->CreateSurface(64,48,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,&surface));
    POINT offset;
    ID3D11Texture2D *texture;
    check(surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&texture,&offset));
    if (offset.x || offset.y) ExitProcess(73);
    ID3D11RenderTargetView *view;
    check(device->CreateRenderTargetView(texture,nullptr,&view));
    const float magenta[]={1,0,1,1},green[]={0,1,0,1};
    context->ClearRenderTargetView(view,magenta);
    check(surface->EndDraw());
    // Later writes cannot change the pixels frozen by EndDraw.
    context->ClearRenderTargetView(view,green);
    view->Release();
    texture->Release();
    check(visual->SetOffsetX(16.0f));
    check(visual->SetOffsetY(8.0f));
    check(visual->SetContent(surface));
    check(target->SetRoot(visual));
    check(scene->Commit());
    Sleep(3500);
    target->Release();
    visual->Release();
    surface->Release();
    scene->Release();
    context->Release();
    device->Release();
    DestroyWindow(window);
    ExitProcess(42);
}
