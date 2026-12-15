/* Exercise both interfaces on the same browser device without a host compiler. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d10.h>
#include <d3d11.h>

#define CHECK(expr) do { if (!(expr)) ExitProcess(1000+__LINE__); } while (0)

#include "d3d12-probe.h"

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
