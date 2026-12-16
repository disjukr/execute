/* Exercise both interfaces on the same browser device without a host compiler. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d10.h>
#include <d3d11.h>

#define CHECK(expr) do { if (!(expr)) ExitProcess(1000+__LINE__); } while (0)

#include "d3d12-probe.h"

static void check_window(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"ExecuteDxgiResize"};
    CHECK(RegisterClassW(&wc));
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Resize",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        10,10,280,210,NULL,NULL,NULL,NULL);
    RECT client;
    CHECK(hwnd && GetClientRect(hwnd,&client));
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    IDXGIFactory *factory;
    CHECK(ID3D11Device_QueryInterface(device,&IID_IDXGIDevice,(void **)&dxgi)==S_OK);
    CHECK(IDXGIDevice_GetAdapter(dxgi,&adapter)==S_OK);
    CHECK(IDXGIAdapter_GetParent(adapter,&IID_IDXGIFactory,(void **)&factory)==S_OK);
    DXGI_SWAP_CHAIN_DESC desc={.BufferDesc={.Format=DXGI_FORMAT_R8G8B8A8_UNORM},.SampleDesc={1,0},
        .BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT,.BufferCount=2,.OutputWindow=hwnd,
        .Windowed=TRUE,.SwapEffect=DXGI_SWAP_EFFECT_DISCARD};
    IDXGISwapChain *chain;
    CHECK(IDXGIFactory_CreateSwapChain(factory,(IUnknown *)device,&desc,&chain)==S_OK);
    IDXGIFactory_Release(factory);
    IDXGIAdapter_Release(adapter);
    IDXGIDevice_Release(dxgi);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==2 &&
        desc.BufferDesc.Width==client.right && desc.BufferDesc.Height==client.bottom);
    ID3D11Texture2D *buffer=(void *)1;
    CHECK(FAILED(IDXGISwapChain_GetBuffer(chain,1,&IID_ID3D11Texture2D,(void **)&buffer)) && !buffer);
    CHECK(IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void **)&buffer)==S_OK);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_UNKNOWN,0)==DXGI_ERROR_INVALID_CALL);
    ID3D11RenderTargetView *view;
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    ID3D11Texture2D_Release(buffer);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&view,NULL);
    const FLOAT color[4]={0,1,0,1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,color);
    ID3D11RenderTargetView_Release(view);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_UNKNOWN,0)==DXGI_ERROR_INVALID_CALL);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,0,NULL,NULL);
    CHECK(FAILED(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_R32_FLOAT,0)));
    CHECK(FAILED(IDXGISwapChain_Present(chain,5,0)));
    CHECK(IDXGISwapChain_Present(chain,1,0)==S_OK);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_UNKNOWN,0)==S_OK);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==2 &&
        desc.BufferDesc.Width==96 && desc.BufferDesc.Height==64 && desc.BufferDesc.Format==DXGI_FORMAT_R8G8B8A8_UNORM);
    CHECK(IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void **)&buffer)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    ID3D11Texture2D_Release(buffer);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,color);
    CHECK(IDXGISwapChain_Present(chain,0,0)==S_OK);
    UINT presents;
    CHECK(IDXGISwapChain_GetLastPresentCount(chain,&presents)==S_OK && presents==2);
    ID3D11RenderTargetView_Release(view);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,1,0,0,DXGI_FORMAT_B8G8R8A8_UNORM,0)==S_OK);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==1 &&
        desc.BufferDesc.Width==client.right && desc.BufferDesc.Height==client.bottom);
    CHECK(IDXGISwapChain_Release(chain)==0);
    DestroyWindow(hwnd);
}

void start(void)
{
    HMODULE dll=LoadLibraryA("d3d10.dll");
    CHECK(dll);
    __typeof__(&D3D10CreateDevice) create=(void *)GetProcAddress(dll,"D3D10CreateDevice");
    ID3D10Device *ten=(void *)1;
    CHECK(create && create(NULL,D3D10_DRIVER_TYPE_HARDWARE,NULL,0,0,&ten)==E_INVALIDARG && !ten);
    CHECK(create(NULL,D3D10_DRIVER_TYPE_HARDWARE,NULL,0,D3D10_SDK_VERSION,&ten)==S_OK && ten);
    ID3D11Device *eleven;
    CHECK(ID3D10Device_QueryInterface(ten,&IID_ID3D11Device,(void **)&eleven)==S_OK);
    CHECK(ID3D11Device_GetFeatureLevel(eleven)==D3D_FEATURE_LEVEL_10_0);
    IUnknown *a,*b;
    CHECK(ID3D10Device_QueryInterface(ten,&IID_IUnknown,(void **)&a)==S_OK);
    CHECK(ID3D11Device_QueryInterface(eleven,&IID_IUnknown,(void **)&b)==S_OK && a==b);
    IUnknown_Release(a);
    IUnknown_Release(b);

    D3D10_BUFFER_DESC bd={64,D3D10_USAGE_DYNAMIC,D3D10_BIND_CONSTANT_BUFFER,D3D10_CPU_ACCESS_WRITE};
    ID3D10Buffer *buffer;
    CHECK(ID3D10Device_CreateBuffer(ten,&bd,NULL,&buffer)==S_OK);
    UINT marker=0xb00c,check=0,bytes=sizeof(check);
    CHECK(ID3D10Buffer_SetPrivateData(buffer,&IID_ID3D10Device,sizeof(marker),&marker)==S_OK);
    void *data,*second;
    CHECK(ID3D10Buffer_Map(buffer,D3D10_MAP_WRITE_DISCARD,0,&data)==S_OK && data);
    CHECK(FAILED(ID3D10Buffer_Map(buffer,D3D10_MAP_WRITE_DISCARD,0,&second)) && !second);
    *(UINT *)data=marker;
    ID3D10Buffer_Unmap(buffer);
    ID3D10Device_VSSetConstantBuffers(ten,0,1,&buffer);
    ID3D11Buffer *other;
    CHECK(ID3D10Buffer_QueryInterface(buffer,&IID_ID3D11Buffer,(void **)&other)==S_OK);
    CHECK(ID3D11Buffer_GetPrivateData(other,&IID_ID3D10Device,&bytes,&check)==S_OK && check==marker);
    ID3D10Buffer_Release(buffer);
    ID3D11DeviceContext *ctx;
    ID3D11Device_GetImmediateContext(eleven,&ctx);
    ID3D11Buffer *bound=NULL;
    ID3D11DeviceContext_VSGetConstantBuffers(ctx,0,1,&bound);
    CHECK(bound==other);
    ID3D11Buffer_Release(bound);
    ID3D11Buffer_Release(other);
    ID3D10Device_ClearState(ten);
    ID3D11DeviceContext_VSGetConstantBuffers(ctx,0,1,&bound);
    CHECK(!bound);
    check_window(eleven,ctx);
    ID3D11DeviceContext_Release(ctx);

    D3D11_TEXTURE2D_DESC td={8,5,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET};
    ID3D11Texture2D *color;
    CHECK(ID3D11Device_CreateTexture2D(eleven,&td,NULL,&color)==S_OK);
    ID3D10Resource *source;
    CHECK(ID3D11Texture2D_QueryInterface(color,&IID_ID3D10Resource,(void **)&source)==S_OK);
    ID3D11Texture2D_Release(color);
    ID3D11Device_Release(eleven);
    ID3D10RenderTargetView *view;
    CHECK(ID3D10Device_CreateRenderTargetView(ten,source,NULL,&view)==S_OK);
    ID3D10Resource_Release(source);
    ID3D10RenderTargetView_GetResource(view,&source);
    const FLOAT red[4]={1,0,0,1};
    ID3D10Device_ClearRenderTargetView(ten,view,red);
    ID3D10RenderTargetView_Release(view);
    D3D10_TEXTURE2D_DESC sd={8,5,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D10_USAGE_STAGING,0,D3D10_CPU_ACCESS_READ};
    ID3D10Texture2D *stage;
    CHECK(ID3D10Device_CreateTexture2D(ten,&sd,NULL,&stage)==S_OK);
    ID3D10Device_CopyResource(ten,(ID3D10Resource *)stage,source);
    ID3D10Resource_Release(source);
    ID3D10Device_Release(ten);
    ID3D10Device *retained;
    ID3D10Texture2D_GetDevice(stage,&retained);
    CHECK(retained==ten);
    ID3D10Device_Release(retained);
    D3D10_MAPPED_TEXTURE2D pixels;
    CHECK(ID3D10Texture2D_Map(stage,0,D3D10_MAP_READ,0,&pixels)==S_OK && pixels.RowPitch>=32);
    for (UINT y=0;y<5;y++) for (UINT x=0;x<8;x++)
        CHECK(((UINT *)((BYTE *)pixels.pData+y*pixels.RowPitch))[x]==0xffff0000);
    ID3D10Texture2D_Unmap(stage,0);
    CHECK(ID3D10Texture2D_Release(stage)==0);
    check_d3d12();
    ExitProcess(42);
}
