/* Exercise both interfaces on the same browser device without a host compiler. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d10.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>

#define CHECK(expr) do { if (!(expr)) ExitProcess(1000+__LINE__); } while (0)

#include "d3d12-probe.h"

/* During a swapchain resize the previous frame may still be rendered
 * into a typeless texture, then read through a typed shader view. */
static void check_color_views(ID3D11Device *device,ID3D11DeviceContext *ctx,DXGI_FORMAT format,DXGI_FORMAT typed)
{
    D3D11_TEXTURE2D_DESC desc={96,64,1,1,format,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE},actual;
    ID3D11Texture2D *texture,*stage;
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;
    D3D11_RENDER_TARGET_VIEW_DESC target={.Format=format,.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D};
    D3D11_SHADER_RESOURCE_VIEW_DESC sampled={.Format=format,.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D,
        .Texture2D={0,1}};
    UINT support;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,NULL)==S_FALSE);
    CHECK(ID3D11Device_CheckFormatSupport(device,format,&support)==S_OK && (support&D3D11_FORMAT_SUPPORT_TEXTURE2D));
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)==S_OK);
    ID3D11Texture2D_GetDesc(texture,&actual);
    CHECK(actual.Format==format && actual.BindFlags==desc.BindFlags);
    IDXGISurface *surface;
    DXGI_SURFACE_DESC surface_desc;
    CHECK(ID3D11Texture2D_QueryInterface(texture,&IID_IDXGISurface,(void **)&surface)==S_OK);
    CHECK(IDXGISurface_GetDesc(surface,&surface_desc)==S_OK && surface_desc.Format==format);
    IDXGISurface_Release(surface);
    ID3D11Resource *res=(ID3D11Resource *)texture;
    CHECK(FAILED(ID3D11Device_CreateRenderTargetView(device,res,NULL,&rtv)) && !rtv);
    CHECK(FAILED(ID3D11Device_CreateShaderResourceView(device,res,NULL,&srv)) && !srv);
    const DXGI_FORMAT invalid[]={DXGI_FORMAT_UNKNOWN,format,
        typed==DXGI_FORMAT_R8G8B8A8_UNORM ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM};
    for (UINT j=0;j<3;j++) {
        target.Format=sampled.Format=invalid[j];
        CHECK(FAILED(ID3D11Device_CreateRenderTargetView(device,res,&target,&rtv)) && !rtv);
        CHECK(FAILED(ID3D11Device_CreateShaderResourceView(device,res,&sampled,&srv)) && !srv);
    }
    target.Format=sampled.Format=typed;
    CHECK(ID3D11Device_CreateRenderTargetView(device,res,&target,&rtv)==S_OK);
    CHECK(ID3D11Device_CreateShaderResourceView(device,res,&sampled,&srv)==S_OK);
    target.Format=sampled.Format=DXGI_FORMAT_UNKNOWN;
    ID3D11RenderTargetView_GetDesc(rtv,&target);
    ID3D11ShaderResourceView_GetDesc(srv,&sampled);
    CHECK(target.Format==typed && sampled.Format==typed);
    const FLOAT red[]={1,0,0,1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx,rtv,red);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.Format=typed;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,&stage)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,res);
    D3D11_MAPPED_SUBRESOURCE data;
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&data)==S_OK);
    CHECK(*(UINT *)data.pData==(typed==DXGI_FORMAT_R8G8B8A8_UNORM ? 0xff0000ff : 0xffff0000));
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    ID3D11Texture2D_Release(stage);
    ID3D11ShaderResourceView_Release(srv);
    ID3D11RenderTargetView_Release(rtv);
    CHECK(!ID3D11Texture2D_Release(texture));
}

static void check_dynamic_texture(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE2D_DESC desc={257,133,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DYNAMIC,
        D3D11_BIND_SHADER_RESOURCE,D3D11_CPU_ACCESS_WRITE};
    ID3D11Texture2D *texture;
    ID3D11ShaderResourceView *view;
    ID3D11Resource *res;
    D3D11_MAPPED_SUBRESOURCE mapped,bad;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,NULL)==S_FALSE);
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)==S_OK);
    res=(ID3D11Resource *)texture;
    CHECK(ID3D11Device_CreateShaderResourceView(device,res,NULL,&view)==S_OK);
    CHECK(FAILED(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_READ,0,&bad)) && !bad.pData);
    CHECK(FAILED(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_WRITE_NO_OVERWRITE,0,&bad)) && !bad.pData);
    CHECK(FAILED(ID3D11DeviceContext_Map(ctx,res,1,D3D11_MAP_WRITE_DISCARD,0,&bad)) && !bad.pData);
    for (UINT i=0;i<2;i++) {
        CHECK(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_WRITE_DISCARD,0,&mapped)==S_OK);
        CHECK(mapped.pData && mapped.RowPitch>=desc.Width*4 && mapped.DepthPitch>=desc.Height*mapped.RowPitch);
        CHECK(FAILED(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_WRITE_DISCARD,0,&bad)) && !bad.pData);
        for (UINT y=0;y<desc.Height;y++) {
            UINT *row=(UINT *)((BYTE *)mapped.pData+y*mapped.RowPitch);
            for (UINT x=0;x<desc.Width;x++) row[x]=0xff123456u+x+2*y+i;
        }
        ID3D11DeviceContext_Unmap(ctx,res,0);
    }
    /* Exercise a non-aligned row pitch and more than 64 KiB in both directions. */
    D3D11_TEXTURE2D_DESC sd=desc;
    sd.Usage=D3D11_USAGE_STAGING;
    sd.BindFlags=0;
    sd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *stage;
    CHECK(ID3D11Device_CreateTexture2D(device,&sd,NULL,&stage)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,res);
    CHECK(!ID3D11ShaderResourceView_Release(view));
    CHECK(!ID3D11Texture2D_Release(texture));
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&mapped)==S_OK);
    CHECK(mapped.pData && mapped.RowPitch>=sd.Width*4);
    for (UINT y=0;y<sd.Height;y++) {
        const UINT *row=(const UINT *)((BYTE *)mapped.pData+y*mapped.RowPitch);
        for (UINT x=0;x<sd.Width;x++) CHECK(row[x]==0xff123457u+x+2*y);
    }
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    CHECK(!ID3D11Texture2D_Release(stage));
    desc.CPUAccessFlags=0;
    CHECK(FAILED(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)) && !texture);
}

/* A glyph atlas can be sampled without being a render target. Make sure
 * boxed updates respect both the destination origin and padded input rows. */
static void check_sampled_update(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE2D_DESC desc={8,4,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_SHADER_RESOURCE};
    static const UINT empty[32]={0};
    D3D11_SUBRESOURCE_DATA data={empty,32,0};
    ID3D11Texture2D *texture,*stage;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,&data,&texture)==S_OK);
    const D3D11_BOX box={3,1,0,5,3,1};
    const UINT pixels[]={0xff010203,0xff040506,0xdeadbeef,0xff070809,0xff0a0b0c};
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)texture,0,&box,pixels,12,0);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,&stage)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,(ID3D11Resource *)texture);
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&map)==S_OK);
    for (UINT y=0;y<desc.Height;y++) {
        const UINT *row=(const UINT *)((BYTE *)map.pData+y*map.RowPitch);
        for (UINT x=0;x<desc.Width;x++) {
            UINT expected=x>=3 && x<5 && y>=1 && y<3 ? pixels[(y-1)*3+x-3] : 0;
            CHECK(row[x]==expected);
        }
    }
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    CHECK(!ID3D11Texture2D_Release(stage));
    CHECK(!ID3D11Texture2D_Release(texture));
}

/* D3D uses texel extents for BC textures and a pitch between block rows.
 * Exercise padding, a non-power-of-two mip and the last slice in an array. */
static void check_block_texture(ID3D11Device *device,ID3D11DeviceContext *ctx,DXGI_FORMAT format,
                                DXGI_FORMAT resourceFormat,UINT block)
{
    D3D11_TEXTURE2D_DESC desc={12,8,4,2,format,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture2D *texture;
    ID3D11ShaderResourceView *srv;
    D3D11_SUBRESOURCE_DATA data[8];
    BYTE bytes[128]={0};
    UINT support,required=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|D3D11_FORMAT_SUPPORT_MIP;
    CHECK(ID3D11Device_CheckFormatSupport(device,format,&support)==S_OK && (support&required)==required);
    CHECK(!(support&(D3D11_FORMAT_SUPPORT_RENDER_TARGET|D3D11_FORMAT_SUPPORT_BLENDABLE)));
    for (UINT i=0;i<8;i++)
        data[i]=(D3D11_SUBRESOURCE_DATA){bytes,((desc.Width>>(i%4))+3)/4*block+(i%4==0),0};
    data[7].SysMemPitch--;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,data,&texture)==E_INVALIDARG && !texture);
    data[7].SysMemPitch++;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,data,&texture)==S_OK);
    CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,NULL,&srv)==S_OK);
    ID3D11ShaderResourceView_Release(srv);
    ID3D11Texture2D_Release(texture);

    desc.Format=resourceFormat;
    desc.Usage=D3D11_USAGE_DEFAULT;
    desc.ArraySize=1;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)==S_OK);
    if (resourceFormat!=format)
        CHECK(FAILED(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,NULL,&srv)) && !srv);
    else {
        CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,NULL,&srv)==S_OK);
        ID3D11ShaderResourceView_Release(srv);
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC view={.Format=format,.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D,.Texture2D={0,4}};
    CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,&view,&srv)==S_OK);
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)texture,0,NULL,bytes,3*block+1,0);
    const D3D11_BOX edge={4,0,0,6,4,1};
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)texture,1,&edge,bytes,block,0);
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)texture,3,NULL,bytes,block,0);
    ID3D11ShaderResourceView_Release(srv);
    ID3D11Texture2D_Release(texture);
}

static void check_srgb_texture(ID3D11Device *device,DXGI_FORMAT format)
{
    D3D11_TEXTURE2D_DESC desc={2,2,1,1,format,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE};
    const BYTE data[17]={128,64,0,128};
    const D3D11_SUBRESOURCE_DATA initial={data,9,0};
    ID3D11Texture2D *texture;
    ID3D11ShaderResourceView *srv;
    D3D11_SHADER_RESOURCE_VIEW_DESC view;
    CHECK(ID3D11Device_CreateTexture2D(device,&desc,&initial,&texture)==S_OK);
    CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,NULL,&srv)==S_OK);
    ID3D11ShaderResourceView_GetDesc(srv,&view);
    CHECK(view.Format==format && view.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D);
    ID3D11ShaderResourceView_Release(srv);
    ID3D11Texture2D_Release(texture);
}

#include "d3d11-volume.h"

static void check_context(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_BUFFER_DESC bd={6,D3D11_USAGE_DYNAMIC,D3D11_BIND_INDEX_BUFFER,D3D11_CPU_ACCESS_WRITE};
    ID3D11Buffer *ib;
    CHECK(ID3D11Device_CreateBuffer(device,&bd,NULL,&ib)==S_OK);
    ID3D11DeviceContext_IASetIndexBuffer(ctx,ib,DXGI_FORMAT_R16_UINT,0);
    ID3D11Buffer_Release(ib);

    D3D11_RASTERIZER_DESC rd={.FillMode=D3D11_FILL_SOLID,.DepthClipEnable=TRUE,.MultisampleEnable=TRUE};
    ID3D11RasterizerState *rs;
    CHECK(FAILED(ID3D11Device_CreateRasterizerState(device,&rd,&rs)) && !rs);
    for (UINT cull=D3D11_CULL_NONE;cull<=D3D11_CULL_BACK;cull++) {
        rd.CullMode=cull;
        rd.FrontCounterClockwise=cull&1;
        CHECK(ID3D11Device_CreateRasterizerState(device,&rd,&rs)==S_OK);
        ID3D11DeviceContext_RSSetState(ctx,rs);
        ID3D11RasterizerState_Release(rs);
        ID3D11DeviceContext_RSGetState(ctx,&rs);
        D3D11_RASTERIZER_DESC actual;
        CHECK(rs);
        ID3D11RasterizerState_GetDesc(rs,&actual);
        CHECK(actual.CullMode==cull && actual.FrontCounterClockwise==rd.FrontCounterClockwise &&
            actual.MultisampleEnable);
        ID3D11RasterizerState_Release(rs);
    }
    ID3D11DeviceContext_RSSetState(ctx,NULL);
    D3D11_RECT clip={3,1,9,19};
    D3D11_VIEWPORT vp={0,0,320,180,0,1};
    ID3D11DeviceContext_RSSetScissorRects(ctx,1,&clip);
    ID3D11DeviceContext_RSSetViewports(ctx,1,&vp);
    UINT n=0;
    ID3D11DeviceContext_RSGetScissorRects(ctx,&n,NULL);
    CHECK(n==1);
    D3D11_RECT r;
    ID3D11DeviceContext_RSGetScissorRects(ctx,&n,&r);
    CHECK(n==1 && r.left==3 && r.bottom==19);
    ID3D11DeviceContext_RSGetViewports(ctx,&n,&vp);
    CHECK(n==1 && vp.Width==320 && vp.Height==180 && vp.MaxDepth==1);
    ID3D11DeviceContext_RSSetViewports(ctx,0,NULL);
    ID3D11DeviceContext_RSGetViewports(ctx,&n,NULL);
    CHECK(!n);
    const D3D11_VIEWPORT shifted={-0.5f,1.25f,319.5f,129.75f,0.25f,0.75f};
    ID3D11DeviceContext_RSSetViewports(ctx,1,&shifted);
    ID3D11DeviceContext_RSGetViewports(ctx,&n,NULL);
    CHECK(n==1);
    ID3D11DeviceContext_RSGetViewports(ctx,&n,&vp);
    CHECK(n==1 && vp.TopLeftX==-0.5f && vp.TopLeftY==1.25f && vp.Width==319.5f &&
        vp.Height==129.75f && vp.MinDepth==0.25f && vp.MaxDepth==0.75f);
    static const D3D11_BLEND_DESC blend={.RenderTarget={{.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL}}};
    ID3D11BlendState *state,*got;
    CHECK(ID3D11Device_CreateBlendState(device,&blend,&state)==S_OK);
    const FLOAT factor[4]={1,0.25f,1,0};
    ID3D11DeviceContext_OMSetBlendState(ctx,state,factor,0x5555);
    ID3D11BlendState_Release(state);
    FLOAT saved[4];
    UINT mask;
    ID3D11DeviceContext_OMGetBlendState(ctx,&got,saved,&mask);
    CHECK(got==state && mask==0x5555 && saved[1]==0.25f && !saved[3]);
    ID3D11BlendState_Release(got);
    D3D11_SAMPLER_DESC sd={D3D11_FILTER_MIN_MAG_MIP_LINEAR,D3D11_TEXTURE_ADDRESS_CLAMP,
        D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_CLAMP};
    ID3D11SamplerState *sampler,*slots[2];
    CHECK(ID3D11Device_CreateSamplerState(device,&sd,&sampler)==S_OK);
    ID3D11DeviceContext_PSSetSamplers(ctx,0,1,&sampler);
    ID3D11SamplerState_Release(sampler);
    ID3D11DeviceContext_PSGetSamplers(ctx,0,2,slots);
    CHECK(slots[0]==sampler && !slots[1]);

    D3D11_TEXTURE2D_DESC td={4,4,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture2D *texture;
    ID3D11ShaderResourceView *srv,*held;
    CHECK(ID3D11Device_CreateTexture2D(device,&td,NULL,&texture)==S_OK);
    CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,NULL,&srv)==S_OK);
    ID3D11Texture2D_Release(texture);
    ID3D11DeviceContext_PSSetShaderResources(ctx,0,1,&srv);
    ID3D11ShaderResourceView_Release(srv);
    ID3D11DeviceContext_PSGetShaderResources(ctx,0,1,&held);
    CHECK(held==srv);
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_RSGetViewports(ctx,&n,NULL);
    CHECK(!n);
    ID3D11Resource *resource;
    ID3D11ShaderResourceView_GetResource(held,&resource);
    CHECK(resource==(ID3D11Resource *)texture);
    ID3D11Resource_Release(resource);
    ID3D11ShaderResourceView_Release(held);
    ID3D11SamplerState_Release(slots[0]);
    ID3D11DeviceContext_PSGetShaderResources(ctx,0,1,&held);
    ID3D11DeviceContext_PSGetSamplers(ctx,0,1,slots);
    ID3D11DeviceContext_OMGetBlendState(ctx,&got,saved,&mask);
    ID3D11DeviceContext_RSGetScissorRects(ctx,&n,NULL);
    CHECK(!held && !slots[0] && !got && mask==0xffffffff && saved[1]==1 && !n);
}

static DWORD WINAPI present_on_thread(void *arg)
{
    return IDXGISwapChain_Present((IDXGISwapChain *)arg,0,0);
}

static void check_child(HWND hwnd);

/* The browser owns the HWND, the GPU process owns the D3D11 device. */
static void check_remote_swapchain(HWND hwnd)
{
    HMODULE dll=LoadLibraryW(L"d3d11.dll");
    __typeof__(&D3D11CreateDevice) create=(void *)GetProcAddress(dll,"D3D11CreateDevice");
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    IDXGIFactory2 *factory;
    CHECK(create && create(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        NULL,0,D3D11_SDK_VERSION,&dev,NULL,&ctx)==S_OK);
    CHECK(ID3D11Device_QueryInterface(dev,&IID_IDXGIDevice,(void **)&dxgi)==S_OK);
    CHECK(IDXGIDevice_GetAdapter(dxgi,&adapter)==S_OK);
    CHECK(IDXGIAdapter_GetParent(adapter,&IID_IDXGIFactory2,(void **)&factory)==S_OK);
    DXGI_SWAP_CHAIN_DESC1 desc={.Width=96,.Height=64,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,
        .BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT|DXGI_USAGE_SHADER_INPUT|DXGI_USAGE_BACK_BUFFER,
        .SampleDesc={1,0},.BufferCount=1,.SwapEffect=DXGI_SWAP_EFFECT_SEQUENTIAL};
    IDXGISwapChain1 *chain,*again;
    CHECK(IDXGIFactory2_CreateSwapChainForHwnd(factory,(IUnknown *)dev,hwnd,&desc,NULL,NULL,&chain)==S_OK);
    CHECK(IDXGISwapChain1_QueryInterface(chain,&IID_IDXGISwapChain1,(void **)&again)==S_OK && again==chain);
    IDXGISwapChain1_Release(again);
    HWND target;
    CHECK(IDXGISwapChain1_GetHwnd(chain,&target)==S_OK && target==hwnd);
    ID3D11Texture2D *tex;
    ID3D11RenderTargetView *rtv;
    CHECK(IDXGISwapChain1_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void **)&tex)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)tex,NULL,&rtv)==S_OK);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,rtv,((FLOAT[4]){0,1,0,1}));
    ID3D11RenderTargetView_Release(rtv);
    ID3D11Texture2D_Release(tex);
    DXGI_PRESENT_PARAMETERS present={.DirtyRectsCount=1};
    CHECK(IDXGISwapChain1_Present1(chain,0,0,&present)==DXGI_ERROR_INVALID_CALL);
    RECT dirty={1,2,20,40};
    present.pDirtyRects=&dirty;
    CHECK(IDXGISwapChain1_Present1(chain,0,DXGI_PRESENT_TEST,&present)==S_OK);
    CHECK(IDXGISwapChain1_Present1(chain,0,0,&present)==S_OK);
    UINT count;
    CHECK(IDXGISwapChain1_GetLastPresentCount(chain,&count)==S_OK && count==1);
    CHECK(IDXGISwapChain1_ResizeBuffers(chain,0,128,80,DXGI_FORMAT_UNKNOWN,0)==S_OK);
    DXGI_SWAP_CHAIN_DESC1 after;
    CHECK(IDXGISwapChain1_GetDesc1(chain,&after)==S_OK && after.Width==128 && after.Height==80 &&
        after.BufferUsage==desc.BufferUsage && after.SwapEffect==desc.SwapEffect);
    CHECK(IDXGISwapChain1_Release(chain)==0);
    IDXGIFactory2_Release(factory);
    IDXGIAdapter_Release(adapter);
    IDXGIDevice_Release(dxgi);
    ID3D11DeviceContext_Release(ctx);
    ID3D11Device_Release(dev);
}

/* The MinGW dcomp.h interfaces use C++ overloads. Keep the C probe limited
 * to the SDK prefixes it calls. */
struct dc_device { const struct {
    IUnknownVtbl unknown;
    HRESULT (WINAPI *commit)(void *);
    void *wait,*statistics;
    HRESULT (WINAPI *create_target)(void *,HWND,BOOL,void **);
    HRESULT (WINAPI *create_visual)(void *,void **);
    HRESULT (WINAPI *create_surface)(void *,UINT,UINT,DXGI_FORMAT,DXGI_ALPHA_MODE,void **);
} *vt; };
struct dc_surface { const struct {
    IUnknownVtbl unknown;
    HRESULT (WINAPI *begin)(void *,const RECT *,REFIID,void **,POINT *);
    HRESULT (WINAPI *end)(void *);
} *vt; };
struct dc_target { const struct {
    IUnknownVtbl unknown;
    HRESULT (WINAPI *set_root)(void *,void *);
} *vt; };
struct dc_visual { const struct {
    IUnknownVtbl unknown;
    void *offset[4],*transform[2],*parent,*effect,*interpolation,*border,*clip[2];
    HRESULT (WINAPI *set_content)(void *,IUnknown *);
} *vt; };

/* A flip recycles an older allocation. Only declared damage may replace
 * the last frame, even when the unwritten buffer contents are unrelated. */
static void check_damage(IDXGISwapChain3 *flip,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *view,
        ID3D11Texture2D *previous,ID3D11Texture2D *stage)
{
    RECT parts[]={{39,5,73,34},{8,18,55,51},{11,24,20,31}};
    DXGI_PRESENT_PARAMETERS damage={3,parts};
    for (UINT frame=0;frame<2;frame++) {
        RECT scroll={5,8,64,62},pixel={11,29,15,33};
        POINT offset={-7,6};
        DXGI_PRESENT_PARAMETERS moved={1,&pixel,&scroll,&offset};
        if (frame) ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){0,0,1,1}));
        CHECK(IDXGISwapChain3_Present1(flip,0,0,frame ? &moved : &damage)==S_OK);
        D3D11_MAPPED_SUBRESOURCE data;
        ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,(ID3D11Resource *)previous);
        CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&data)==S_OK);
        for (int y=0;y<64;y++) for (int x=0;x<96;x++) {
            BOOL scrolled=frame && x>=5 && x<64 && y>=8 && y<62;
            int sx=x+(scrolled ? 7 : 0),sy=y-(scrolled ? 6 : 0);
            BOOL green=(sx>=39 && sx<73 && sy>=5 && sy<34) || (sx>=8 && sx<55 && sy>=18 && sy<51);
            BOOL blue=frame && x>=11 && x<15 && y>=29 && y<33;
            UINT *row=(UINT *)((BYTE *)data.pData+y*data.RowPitch);
            CHECK(row[x]==(blue ? 0xff0000ff : green ? 0xff00ff00 : 0xffff0000));
        }
        ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    }
    parts[2].bottom=65;
    CHECK(IDXGISwapChain3_Present1(flip,0,0,&damage)==DXGI_ERROR_INVALID_CALL);
    parts[2].bottom=31;
    POINT bad={INT_MIN,0};
    damage.pScrollRect=parts;
    CHECK(IDXGISwapChain3_Present1(flip,0,0,&damage)==DXGI_ERROR_INVALID_CALL);
    damage.pScrollOffset=&bad;
    CHECK(IDXGISwapChain3_Present1(flip,0,0,&damage)==DXGI_ERROR_INVALID_CALL);
    CHECK(IDXGISwapChain3_GetCurrentBackBufferIndex(flip)==1);
}

static void check_composition(IDXGIDevice *dxgi,ID3D11Device *device,ID3D11DeviceContext *ctx,HWND hwnd)
{
    static const IID device_iid={0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,4,7,0xf3}};
    HMODULE module=LoadLibraryW(L"dcomp.dll");
    HRESULT (WINAPI *create)(IDXGIDevice *,REFIID,void **)=(void *)GetProcAddress(module,"DCompositionCreateDevice");
    struct dc_device *dc;
    struct dc_target *target;
    struct dc_visual *visual;
    CHECK(create && create(dxgi,&device_iid,(void **)&dc)==S_OK);
    CHECK(dc->vt->create_target(dc,hwnd,TRUE,(void **)&target)==S_OK);
    CHECK(dc->vt->create_visual(dc,(void **)&visual)==S_OK);
    CHECK(target->vt->set_root(target,visual)==S_OK);
    IDXGIFactory2 *f;
    __typeof__(&CreateDXGIFactory1) create_factory=(void *)GetProcAddress(GetModuleHandleW(L"dxgi.dll"),"CreateDXGIFactory1");
    CHECK(create_factory && create_factory(&IID_IDXGIFactory2,(void **)&f)==S_OK);
    DXGI_SWAP_CHAIN_DESC1 desc={.Width=96,.Height=64,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,
        .SampleDesc={1,0},.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT|DXGI_USAGE_SHADER_INPUT,
        .BufferCount=2,.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL,.AlphaMode=DXGI_ALPHA_MODE_IGNORE,
        .Flags=DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO};
    IDXGISwapChain1 *chain;
    IDXGISwapChain3 *flip;
    CHECK(IDXGIFactory2_CreateSwapChainForComposition(f,(IUnknown *)device,&desc,NULL,&chain)==S_OK);
    CHECK(IDXGISwapChain1_QueryInterface(chain,&IID_IDXGISwapChain3,(void **)&flip)==S_OK);
    IDXGISwapChain1_Release(chain);
    UINT support;
    CHECK(IDXGISwapChain3_CheckColorSpaceSupport(flip,DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,&support)==S_OK &&
        (support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT));
    CHECK(IDXGISwapChain3_SetColorSpace1(flip,DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)==S_OK);
    ID3D11Texture2D *buffer;
    ID3D11RenderTargetView *view;
    CHECK(IDXGISwapChain3_GetBuffer(flip,0,&IID_ID3D11Texture2D,(void **)&buffer)==S_OK);
    D3D11_TEXTURE2D_DESC texture;
    ID3D11Texture2D_GetDesc(buffer,&texture);
    CHECK((texture.BindFlags&D3D11_BIND_SHADER_RESOURCE) && (texture.BindFlags&D3D11_BIND_RENDER_TARGET));
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){1,0,0,1}));
    CHECK(IDXGISwapChain3_Present(flip,0,DXGI_PRESENT_TEST)==S_OK && !IDXGISwapChain3_GetCurrentBackBufferIndex(flip));
    CHECK(IDXGISwapChain3_Present1(flip,0,DXGI_PRESENT_USE_DURATION,NULL)==S_OK &&
        IDXGISwapChain3_GetCurrentBackBufferIndex(flip)==1);
    ID3D11Texture2D *previous,*stage;
    CHECK(IDXGISwapChain3_GetBuffer(flip,2,&IID_ID3D11Texture2D,(void **)&previous)==DXGI_ERROR_INVALID_CALL);
    CHECK(IDXGISwapChain3_GetBuffer(flip,1,&IID_ID3D11Texture2D,(void **)&previous)==S_OK && previous!=buffer);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){0,1,0,1}));
    RECT strip={5,0,10,64};
    DXGI_PRESENT_PARAMETERS partial={1,&strip};
    CHECK(IDXGISwapChain3_Present1(flip,0,DXGI_PRESENT_TEST,&partial)==S_OK);
    CHECK(IDXGISwapChain3_GetCurrentBackBufferIndex(flip)==1);
    texture.Usage=D3D11_USAGE_STAGING;
    texture.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    texture.BindFlags=0;
    CHECK(ID3D11Device_CreateTexture2D(device,&texture,NULL,&stage)==S_OK);
    for (UINT i=0;i<2;i++) {
        D3D11_MAPPED_SUBRESOURCE data;
        ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,(ID3D11Resource *)(i ? previous : buffer));
        CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&data)==S_OK);
        CHECK(*(UINT *)data.pData==(i ? 0xffff0000 : 0xff00ff00));
        ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    }
    check_damage(flip,ctx,view,previous,stage);
    ID3D11Texture2D_Release(stage);
    ID3D11Texture2D_Release(previous);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(buffer);
    CHECK(visual->vt->set_content(visual,(IUnknown *)flip)==S_OK);
    CHECK(dc->vt->commit(dc)==S_OK);
    CHECK(IDXGISwapChain3_ResizeBuffers1(flip,3,100,80,DXGI_FORMAT_UNKNOWN,desc.Flags,NULL,NULL)==S_OK);
    CHECK(!IDXGISwapChain3_GetCurrentBackBufferIndex(flip));
    CHECK(IDXGISwapChain3_GetBuffer(flip,0,&IID_ID3D11Texture2D,(void **)&buffer)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    /* Resizing invalidates the old history. The subsequent flips use the
     * most recently presented frame regardless of the recycled buffer. */
    for (UINT i=0;i<4;i++) {
        ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){i==0,i==1,i==2,1}));
        strip.left=5*(i+1);
        strip.right=strip.left+5;
        CHECK(IDXGISwapChain3_Present1(flip,0,0,&partial)==S_OK);
        CHECK(IDXGISwapChain3_GetCurrentBackBufferIndex(flip)==(i+1)%3);
    }
    texture.Width=100;
    texture.Height=80;
    CHECK(ID3D11Device_CreateTexture2D(device,&texture,NULL,&stage)==S_OK);
    CHECK(IDXGISwapChain3_GetBuffer(flip,1,&IID_ID3D11Texture2D,(void **)&previous)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,(ID3D11Resource *)previous);
    D3D11_MAPPED_SUBRESOURCE frame;
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&frame)==S_OK);
    const UINT *row=frame.pData;
    CHECK(row[5]==0xffff0000 && row[10]==0xff00ff00 && row[15]==0xff0000ff && row[20]==0xff000000);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    ID3D11Texture2D_Release(previous);
    ID3D11Texture2D_Release(stage);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(buffer);
    CHECK(IDXGISwapChain3_Release(flip)>0);
    CHECK(dc->vt->commit(dc)==S_OK);
    CHECK(visual->vt->set_content(visual,NULL)==S_OK);
    CHECK(dc->vt->commit(dc)==S_OK);
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    CHECK(IDXGIFactory2_CreateSwapChainForComposition(f,(IUnknown *)device,&desc,NULL,&chain)==S_OK);
    CHECK(IDXGISwapChain1_Present1(chain,0,DXGI_PRESENT_TEST,&partial)==DXGI_ERROR_INVALID_CALL);
    CHECK(IDXGISwapChain1_Present1(chain,0,DXGI_PRESENT_TEST,NULL)==S_OK);
    IDXGISwapChain1_Release(chain);
    struct dc_surface *layer;
    CHECK(dc->vt->create_surface(dc,96,64,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,
        (void **)&layer)==S_OK);
    RECT region={4,6,34,22};
    POINT origin;
    CHECK(FAILED(layer->vt->begin(layer,&region,&IID_ID3D11Texture2D,(void **)&buffer,&origin)) && !buffer);
    CHECK(visual->vt->set_content(visual,(IUnknown *)layer)==S_OK);
    for (UINT i=0;i<3;i++) {
        CHECK(layer->vt->begin(layer,i ? &region : NULL,&IID_ID3D11Texture2D,(void **)&buffer,&origin)==S_OK);
        CHECK(origin.x==(i ? region.left : 0) && origin.y==(i ? region.top : 0));
        CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
        ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){i==0,i==1,i==2,1}));
        ID3D11RenderTargetView_Release(view);
        ID3D11Texture2D_Release(buffer);
        CHECK(layer->vt->end(layer)==S_OK && dc->vt->commit(dc)==S_OK);
        region.left+=20;
        region.right+=20;
    }
    CHECK(visual->vt->set_content(visual,NULL)==S_OK);
    CHECK(dc->vt->commit(dc)==S_OK);
    IUnknown_Release((IUnknown *)layer);
    IUnknown_Release((IUnknown *)visual);
    IUnknown_Release((IUnknown *)target);
    IUnknown_Release((IUnknown *)dc);
    IDXGIFactory2_Release(f);
    FreeLibrary(module);
}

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
    check_composition(dxgi,device,ctx,hwnd);
    DXGI_SWAP_CHAIN_DESC desc={.BufferDesc={.Format=DXGI_FORMAT_R8G8B8A8_UNORM},.SampleDesc={1,0},
        .BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT,.BufferCount=2,.OutputWindow=hwnd,
        .Windowed=TRUE,.SwapEffect=DXGI_SWAP_EFFECT_DISCARD};
    IDXGISwapChain *chain;
    CHECK(IDXGIFactory_CreateSwapChain(factory,(IUnknown *)device,&desc,&chain)==S_OK);
    HWND child=CreateWindowExW(0,wc.lpszClassName,L"Child",WS_CHILD|WS_VISIBLE,
        0,0,96,64,hwnd,NULL,NULL,NULL);
    CHECK(child);
    check_child(child);
    DestroyWindow(child);
    IDXGIFactory_Release(factory);
    IDXGIAdapter_Release(adapter);
    IDXGIDevice_Release(dxgi);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==2 &&
        desc.BufferDesc.Width==client.right && desc.BufferDesc.Height==client.bottom);
    DXGI_MODE_DESC mode={.Width=376,.Height=204,.Format=desc.BufferDesc.Format};
    CHECK(IDXGISwapChain_ResizeTarget(chain,NULL)==DXGI_ERROR_INVALID_CALL);
    CHECK(IDXGISwapChain_ResizeTarget(chain,&mode)==S_OK);
    CHECK(GetClientRect(hwnd,&client) && client.right==376 && client.bottom==204);
    DXGI_SWAP_CHAIN_DESC unchanged;
    CHECK(IDXGISwapChain_GetDesc(chain,&unchanged)==S_OK &&
        unchanged.BufferDesc.Width==desc.BufferDesc.Width && unchanged.BufferDesc.Height==desc.BufferDesc.Height);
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
    /* A retained view blocks resize. The old context binding is removed
     * even on failure, as observed for both Windows bitblt swap effects. */
    CHECK(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_UNKNOWN,0)==DXGI_ERROR_INVALID_CALL);
    ID3D11RenderTargetView *bound=(void *)1;
    ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&bound,NULL);
    CHECK(!bound);
    CHECK(FAILED(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_R32_FLOAT,0)));
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&view,NULL);
    ID3D11RenderTargetView_Release(view);
    CHECK(FAILED(IDXGISwapChain_Present(chain,5,0)));
    CHECK(IDXGISwapChain_Present(chain,1,0)==S_OK);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,0,96,64,DXGI_FORMAT_UNKNOWN,0)==S_OK);
    ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&bound,NULL);
    CHECK(!bound);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==2 &&
        desc.BufferDesc.Width==96 && desc.BufferDesc.Height==64 && desc.BufferDesc.Format==DXGI_FORMAT_R8G8B8A8_UNORM);
    CHECK(IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void **)&buffer)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    ID3D11Texture2D_Release(buffer);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,color);
    HANDLE thread=CreateThread(NULL,0,present_on_thread,chain,0,NULL);
    DWORD code;
    CHECK(thread && WaitForSingleObject(thread,5000)==WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(thread,&code) && code==S_OK);
    CloseHandle(thread);
    UINT presents;
    CHECK(IDXGISwapChain_GetLastPresentCount(chain,&presents)==S_OK && presents==2);
    ID3D11RenderTargetView_Release(view);
    check_color_views(device,ctx,DXGI_FORMAT_R8G8B8A8_TYPELESS,DXGI_FORMAT_R8G8B8A8_UNORM);
    check_color_views(device,ctx,DXGI_FORMAT_B8G8R8A8_TYPELESS,DXGI_FORMAT_B8G8R8A8_UNORM);
    D3D11_TEXTURE2D_DESC offscreen={96,64,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,
        {1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    CHECK(ID3D11Device_CreateTexture2D(device,&offscreen,NULL,&buffer)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)buffer,NULL,&view)==S_OK);
    ID3D11Texture2D_Release(buffer);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&view,NULL);
    CHECK(IDXGISwapChain_ResizeBuffers(chain,1,0,0,DXGI_FORMAT_B8G8R8A8_UNORM,0)==S_OK);
    ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&bound,NULL);
    CHECK(bound==view);
    ID3D11RenderTargetView_Release(bound);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,0,NULL,NULL);
    ID3D11RenderTargetView_Release(view);
    CHECK(IDXGISwapChain_GetDesc(chain,&desc)==S_OK && desc.BufferCount==1 &&
        desc.BufferDesc.Width==client.right && desc.BufferDesc.Height==client.bottom);
    CHECK(IDXGISwapChain_Release(chain)==0);
    DestroyWindow(hwnd);
}

static void check_buffer_copies(ID3D11Device *dev,ID3D11DeviceContext *ctx)
{
    D3D11_BUFFER_DESC desc={24,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE};
    ID3D11Buffer *stage,*vertices,*output,*bound[2];
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(ID3D11Device_CreateBuffer(dev,&desc,NULL,&stage)==S_OK);
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_WRITE_DISCARD,0,&map)==E_INVALIDARG);
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_WRITE,0,&map)==S_OK);
    CHECK(map.RowPitch==24 && map.DepthPitch==24);
    for (UINT j=0;j<24;j++) ((BYTE *)map.pData)[j]=(BYTE)(42+j);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags=0;
    CHECK(ID3D11Device_CreateBuffer(dev,&desc,NULL,&vertices)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)vertices,(ID3D11Resource *)stage);
    D3D11_BOX range={3,0,0,10,1,1};
    ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)stage,0,14,0,0,(ID3D11Resource *)vertices,0,&range);
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ_WRITE,0,&map)==S_OK);
    for (UINT j=0;j<24;j++) CHECK(((BYTE *)map.pData)[j]==42+(j>=14 && j<21 ? j-11 : j));
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    ID3D11Buffer_Release(stage);
    ID3D11Buffer_Release(vertices);
    desc.BindFlags=D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_VERTEX_BUFFER;
    CHECK(ID3D11Device_CreateBuffer(dev,&desc,NULL,&output)==S_OK);
    UINT offset=4,stride=8;
    ID3D11DeviceContext_IASetVertexBuffers(ctx,0,1,&output,&stride,&offset);
    ID3D11DeviceContext_IAGetVertexBuffers(ctx,0,1,bound,NULL,NULL);
    CHECK(bound[0]==output);
    ID3D11Buffer_Release(bound[0]);
    ID3D11DeviceContext_SOSetTargets(ctx,1,&output,&offset);
    ID3D11DeviceContext_IAGetVertexBuffers(ctx,0,1,bound,NULL,NULL);
    CHECK(!bound[0]);
    ID3D11DeviceContext_IASetVertexBuffers(ctx,0,1,&output,&stride,&offset);
    ID3D11DeviceContext_IAGetVertexBuffers(ctx,0,1,bound,NULL,NULL);
    CHECK(!bound[0]);
    ID3D11Buffer_Release(output);
    ID3D11DeviceContext_SOGetTargets(ctx,2,bound);
    CHECK(bound[0]==output && !bound[1]);
    ID3D11DeviceContext_SOSetTargets(ctx,0,NULL,NULL);
    CHECK(ID3D11Buffer_Release(bound[0])==0);
    ID3D11DeviceContext_SOGetTargets(ctx,2,bound);
    CHECK(!bound[0] && !bound[1]);
}

static void check_queries(ID3D11Device *dev,ID3D11DeviceContext *ctx)
{
    D3D11_QUERY_DESC desc={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    ID3D11Query *clock,*time,*event;
    CHECK(ID3D11Device_CreateQuery(dev,&desc,NULL)==S_FALSE);
    CHECK(ID3D11Device_CreateQuery(dev,&desc,&clock)==S_OK);
    desc.Query=D3D11_QUERY_TIMESTAMP;
    CHECK(ID3D11Device_CreateQuery(dev,&desc,&time)==S_OK);
    desc.Query=D3D11_QUERY_EVENT;
    CHECK(ID3D11Device_CreateQuery(dev,&desc,&event)==S_OK);
    CHECK(ID3D11Query_GetDataSize(time)==8 && ID3D11Query_GetDataSize(event)==sizeof(BOOL));
    ID3D11DeviceContext_Begin(ctx,(ID3D11Asynchronous *)clock);
    CHECK(ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)clock,NULL,0,0)==S_FALSE);
    ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)time);
    ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)clock);
    ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)event);
    BOOL ready=FALSE;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT data;
    UINT64 tick,again;
    HRESULT hr;
    do hr=ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)event,&ready,sizeof(ready),0);
    while (hr==S_FALSE);
    CHECK(hr==S_OK && ready);
    do hr=ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)clock,&data,sizeof(data),0);
    while (hr==S_FALSE);
    CHECK(hr==S_OK && (data.Disjoint || data.Frequency==1000000000));
    do hr=ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)time,&tick,sizeof(tick),D3D11_ASYNC_GETDATA_DONOTFLUSH);
    while (hr==S_FALSE);
    CHECK(hr==S_OK && (data.Disjoint || tick));
    CHECK(ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)time,&again,sizeof(again),0)==S_OK && again==tick);
    CHECK(ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)time,&again,4,0)==E_INVALIDARG);
    ID3D11Query_Release(time);
    ID3D11Query_Release(clock);
    ID3D11Query_Release(event);
}

static void check_video_processor(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11VideoDevice *video,
        ID3D11VideoContext1 *vc,ID3D11Resource *source)
{
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc={.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE,
        .InputFrameRate={30,1},.InputWidth=8,.InputHeight=6,.OutputFrameRate={30,1},.OutputWidth=32,.OutputHeight=20};
    ID3D11VideoProcessorEnumerator *e;
    ID3D11VideoProcessor *vp;
    CHECK(ID3D11VideoDevice_CreateVideoProcessorEnumerator(video,&desc,&e)==S_OK);
    D3D11_VIDEO_PROCESSOR_CAPS caps;
    UINT support;
    CHECK(ID3D11VideoProcessorEnumerator_GetVideoProcessorCaps(e,&caps)==S_OK && caps.RateConversionCapsCount);
    CHECK(ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(e,DXGI_FORMAT_NV12,&support)==S_OK &&
        (support&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT));
    CHECK(ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(e,DXGI_FORMAT_B8G8R8A8_UNORM,&support)==S_OK &&
        (support&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT));
    CHECK(ID3D11VideoDevice_CreateVideoProcessor(video,e,0,&vp)==S_OK);
    BYTE yuv[8*9];
    for (UINT i=0;i<sizeof(yuv);i++) yuv[i]=i>=48 ? 128 : i%8<4 ? 16 : 235;
    ID3D11DeviceContext_UpdateSubresource(ctx,source,1,NULL,yuv,8,0);
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in_desc={.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D,.Texture2D={0,1}};
    ID3D11VideoProcessorInputView *in;
    CHECK(ID3D11VideoDevice_CreateVideoProcessorInputView(video,source,e,&in_desc,&in)==S_OK);
    D3D11_TEXTURE2D_DESC td={32,20,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET};
    ID3D11Texture2D *target,*stage;
    CHECK(ID3D11Device_CreateTexture2D(dev,&td,NULL,&target)==S_OK);
    ID3D11Resource *dest=(ID3D11Resource *)target;
    ID3D11RenderTargetView *rt;
    CHECK(ID3D11Device_CreateRenderTargetView(dev,dest,NULL,&rt)==S_OK);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,rt,((FLOAT[4]){0,1,0,1}));
    ID3D11RenderTargetView_Release(rt);
    ID3D11VideoProcessorOutputView *out;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out_desc={.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D};
    CHECK(ID3D11VideoDevice_CreateVideoProcessorOutputView(video,dest,e,&out_desc,&out)==S_OK);
    const RECT crop={4,0,8,6},area={8,4,24,16},clip={2,2,30,18};
    const D3D11_VIDEO_COLOR blue={.RGBA={0,0,1,1}};
    ID3D11VideoContext1_VideoProcessorSetOutputTargetRect(vc,vp,TRUE,&clip);
    ID3D11VideoContext1_VideoProcessorSetOutputBackgroundColor(vc,vp,FALSE,&blue);
    ID3D11VideoContext1_VideoProcessorSetStreamSourceRect(vc,vp,0,TRUE,&crop);
    ID3D11VideoContext1_VideoProcessorSetStreamDestRect(vc,vp,0,TRUE,&area);
    ID3D11VideoContext1_VideoProcessorSetStreamColorSpace1(vc,vp,0,DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
    ID3D11VideoContext1_VideoProcessorSetStreamAutoProcessingMode(vc,vp,0,FALSE);
    RECT got;
    BOOL enabled;
    ID3D11VideoContext1_VideoProcessorGetStreamSourceRect(vc,vp,0,&enabled,&got);
    CHECK(enabled && got.left==4 && got.right==8);
    D3D11_VIDEO_PROCESSOR_STREAM stream={.Enable=TRUE,.pInputSurface=in};
    CHECK(ID3D11VideoContext1_VideoProcessorBlt(vc,vp,out,0,0,NULL)==E_INVALIDARG);
    CHECK(ID3D11VideoContext1_VideoProcessorBlt(vc,vp,out,0,1,&stream)==S_OK);
    td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    td.BindFlags=0;
    CHECK(ID3D11Device_CreateTexture2D(dev,&td,NULL,&stage)==S_OK);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,dest);
    D3D11_MAPPED_SUBRESOURCE data;
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&data)==S_OK);
    for (UINT y=0;y<20;y++) for (UINT x=0;x<32;x++) {
        const UINT value=*(UINT *)((BYTE *)data.pData+y*data.RowPitch+x*4);
        if (x<2 || x>=30 || y<2 || y>=18) CHECK(value==0xff00ff00);
        else if (x<8 || x>=24 || y<4 || y>=16) CHECK(value==0xff0000ff);
        else CHECK((value&0xfffefefe)==0xfffefefe);
    }
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
    ID3D11Texture2D_Release(stage);
    ID3D11VideoProcessorOutputView_Release(out);
    ID3D11Texture2D_Release(target);
    ID3D11VideoProcessorInputView_Release(in);
    ID3D11VideoProcessor_Release(vp);
    ID3D11VideoProcessorEnumerator_Release(e);
}

static void check_video(ID3D11Device *dev,ID3D11DeviceContext *ctx)
{
    ID3D11VideoDevice *video;
    ID3D11VideoContext1 *vc;
    ID3D11Device *parent;
    CHECK(ID3D11Device_QueryInterface(dev,&IID_ID3D11VideoDevice,(void **)&video)==S_OK);
    CHECK(ID3D11DeviceContext_QueryInterface(ctx,&IID_ID3D11VideoContext1,(void **)&vc)==S_OK);
    ID3D11VideoContext1_GetDevice(vc,&parent);
    CHECK(parent==dev);
    ID3D11Device_Release(parent);
    UINT support;
    CHECK(ID3D11Device_CheckFormatSupport(dev,DXGI_FORMAT_NV12,&support)==S_OK);
    CHECK((support&D3D11_FORMAT_SUPPORT_DECODER_OUTPUT) && (support&D3D11_FORMAT_SUPPORT_SHADER_SAMPLE));
    D3D11_TEXTURE2D_DESC desc={8,6,1,2,DXGI_FORMAT_NV12,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_DECODER|D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture2D *texture,*stage;
    BYTE pixels[2][12*9];
    for (UINT i=0;i<2;i++) for (UINT j=0;j<12*9;j++) pixels[i][j]=j+110*i;
    D3D11_SUBRESOURCE_DATA initial[]={{pixels[0],12,0},{pixels[1],12,0}};
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,initial,&texture)==S_OK);
    ID3D11Resource *resource=(ID3D11Resource *)texture;
    D3D11_SHADER_RESOURCE_VIEW_DESC view={.Format=DXGI_FORMAT_R8_UNORM,
        .ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY,.Texture2DArray={0,1,1,1}};
    ID3D11ShaderResourceView *srv;
    CHECK(ID3D11Device_CreateShaderResourceView(dev,resource,&view,&srv)==S_OK);
    ID3D11ShaderResourceView_Release(srv);
    view.Format=DXGI_FORMAT_R8G8_UNORM;
    CHECK(ID3D11Device_CreateShaderResourceView(dev,resource,&view,&srv)==S_OK);
    ID3D11Resource *actual;
    ID3D11ShaderResourceView_GetResource(srv,&actual);
    CHECK(actual==resource);
    ID3D11Resource_Release(actual);
    ID3D11ShaderResourceView_Release(srv);
    view.Texture2DArray.FirstArraySlice=2;
    CHECK(ID3D11Device_CreateShaderResourceView(dev,resource,&view,&srv)==E_INVALIDARG);
    const UINT profiles=ID3D11VideoDevice_GetVideoDecoderProfileCount(video);
    GUID id;
    CHECK(ID3D11VideoDevice_GetVideoDecoderProfile(video,profiles,&id)==E_INVALIDARG);
    for (UINT i=0;i<profiles;i++) {
        BOOL supported=FALSE;
        CHECK(ID3D11VideoDevice_GetVideoDecoderProfile(video,i,&id)==S_OK);
        CHECK(ID3D11VideoDevice_CheckVideoDecoderFormat(video,&id,DXGI_FORMAT_NV12,&supported)==S_OK && supported);
        ID3D11VideoDecoderOutputView *output;
        D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC vd={id,D3D11_VDOV_DIMENSION_TEXTURE2D,{1}},got;
        CHECK(ID3D11VideoDevice_CreateVideoDecoderOutputView(video,resource,&vd,&output)==S_OK);
        ID3D11VideoDecoderOutputView_GetDesc(output,&got);
        CHECK(got.Texture2D.ArraySlice==1);
        for (UINT j=0;j<sizeof(id);j++) CHECK(((BYTE *)&got.DecodeProfile)[j]==((BYTE *)&id)[j]);
        ID3D11VideoDecoderOutputView_Release(output);
    }
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&stage)==S_OK);
    ID3D11Resource *readback=(ID3D11Resource *)stage;
    ID3D11DeviceContext_CopyResource(ctx,readback,resource);
    D3D11_BOX box={2,2,0,6,6,1};
    ID3D11DeviceContext_CopySubresourceRegion(ctx,readback,0,0,0,0,resource,1,&box);
    for (UINT i=0;i<2;i++) {
        D3D11_MAPPED_SUBRESOURCE mapped;
        CHECK(ID3D11DeviceContext_Map(ctx,readback,i,D3D11_MAP_READ,0,&mapped)==S_OK);
        CHECK(mapped.RowPitch>=8);
        for (UINT y=0;y<9;y++) for (UINT x=0;x<8;x++) {
            BOOL patch=!i && x<4 && (y<4 || (y>=6 && y<8));
            BYTE expected=patch ? pixels[1][(y+(y<6 ? 2 : 1))*12+x+2] : pixels[i][y*12+x];
            CHECK(((BYTE *)mapped.pData)[y*mapped.RowPitch+x]==expected);
        }
        ID3D11DeviceContext_Unmap(ctx,readback,i);
    }
    ID3D11Texture2D_Release(stage);
    check_video_processor(dev,ctx,video,vc,resource);
    ID3D11Texture2D_Release(texture);
    ID3D11VideoContext1_Release(vc);
    ID3D11VideoDevice_Release(video);
}

static void check_large_target(ID3D11Device *dev,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE2D_DESC desc={3840,2160,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},
        D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,0};
    ID3D11Texture2D *target,*small;
    ID3D11RenderTargetView *view;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&target)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)target,NULL,&view)==S_OK);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,((FLOAT[4]){0,1,0,1}));
    desc.Width=desc.Height=1;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&small)==S_OK);
    const D3D11_BOX corner={3839,2159,0,3840,2160,1};
    ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)small,0,0,0,0,(ID3D11Resource *)target,0,&corner);
    D3D11_MAPPED_SUBRESOURCE mapped;
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)small,0,D3D11_MAP_READ,0,&mapped)==S_OK);
    CHECK(*(UINT *)mapped.pData==0xff00ff00);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)small,0);
    ID3D11Texture2D_Release(small);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(target);
}

static void check_read_only_depth(ID3D11Device *device,ID3D11DeviceContext *ctx,
        ID3D11Texture2D *depth,D3D11_DEPTH_STENCIL_VIEW_DESC desc)
{
    const UINT both=D3D11_DSV_READ_ONLY_DEPTH|D3D11_DSV_READ_ONLY_STENCIL;
    ID3D11Resource *resource=(ID3D11Resource *)depth;
    ID3D11DepthStencilView *view,*bound;
    for (desc.Flags=0;desc.Flags<=both;++desc.Flags) {
        D3D11_DEPTH_STENCIL_VIEW_DESC actual;
        CHECK(ID3D11Device_CreateDepthStencilView(device,resource,&desc,NULL)==S_FALSE);
        CHECK(ID3D11Device_CreateDepthStencilView(device,resource,&desc,&view)==S_OK);
        ID3D11DepthStencilView_GetDesc(view,&actual);
        CHECK(actual.Flags==desc.Flags && actual.Format==desc.Format && actual.ViewDimension==desc.ViewDimension);
        ID3D11DeviceContext_OMSetRenderTargets(ctx,0,NULL,view);
        ID3D11DeviceContext_OMGetRenderTargets(ctx,0,NULL,&bound);
        CHECK(bound==view);
        ID3D11DepthStencilView_Release(bound);
        ID3D11DeviceContext_OMSetRenderTargets(ctx,0,NULL,NULL);
        ID3D11DepthStencilView_Release(view);
    }
    desc.Flags=both+1;
    CHECK(ID3D11Device_CreateDepthStencilView(device,resource,&desc,&view)==E_INVALIDARG && !view);
}

static void check_framebuffer(void)
{
    HMODULE dll=LoadLibraryW(L"d3d11.dll");
    __typeof__(&D3D11CreateDevice) create=(void *)GetProcAddress(dll,"D3D11CreateDevice");
    D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0},level;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    CHECK(create && create(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        levels,3,D3D11_SDK_VERSION,&dev,&level,&ctx)==S_OK);
    CHECK(level==D3D_FEATURE_LEVEL_11_0 && ID3D11Device_GetFeatureLevel(dev)==level);
    check_buffer_copies(dev,ctx);
    check_queries(dev,ctx);
    check_video(dev,ctx);
    check_large_target(dev,ctx);
    UINT quality;
    D3D11_TEXTURE2D_DESC desc={400,300,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_GENERATE_MIPS},actual;
    CHECK(ID3D11Device_CheckMultisampleQualityLevels(dev,desc.Format,1,&quality)==S_OK && quality==1);
    CHECK(ID3D11Device_CheckMultisampleQualityLevels(dev,desc.Format,2,&quality)==S_OK && !quality);
    CHECK(ID3D11Device_CheckMultisampleQualityLevels(dev,desc.Format,4,&quality)==S_OK && quality==1);
    CHECK(ID3D11Device_CheckMultisampleQualityLevels(dev,desc.Format,8,&quality)==S_OK && !quality);
    ID3D11Texture2D *color,*depth;
    ID3D11ShaderResourceView *src;
    ID3D11RenderTargetView *rtv;
    ID3D11DepthStencilView *dsv;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&color)==S_OK);
    ID3D11Texture2D_GetDesc(color,&actual);
    CHECK(actual.MiscFlags==D3D11_RESOURCE_MISC_GENERATE_MIPS && actual.MipLevels==1);
    CHECK(ID3D11Device_CreateShaderResourceView(dev,(ID3D11Resource *)color,NULL,&src)==S_OK);
    ID3D11DeviceContext_GenerateMips(ctx,src);
    ID3D11ShaderResourceView_Release(src);
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)color,NULL,&rtv)==S_OK);
    const FLOAT blue[]={0,0,1,1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx,rtv,((FLOAT[4]){1,0,0,1}));
    D3D11_TEXTURE2D_DESC ms=desc;
    ms.BindFlags=D3D11_BIND_RENDER_TARGET;
    ms.SampleDesc.Count=4;
    ms.MiscFlags=0;
    ID3D11Texture2D *multisample;
    ID3D11RenderTargetView *msrt;
    D3D11_RENDER_TARGET_VIEW_DESC msview={.Format=ms.Format,.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D};
    CHECK(ID3D11Device_CreateTexture2D(dev,&ms,NULL,&multisample)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)multisample,&msview,&msrt)==E_INVALIDARG);
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)multisample,NULL,&msrt)==S_OK);
    ID3D11RenderTargetView_GetDesc(msrt,&msview);
    CHECK(msview.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DMS);
    ms.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    ms.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    CHECK(ID3D11Device_CreateTexture2D(dev,&ms,NULL,&depth)==S_OK);
    CHECK(ID3D11Device_CreateDepthStencilView(dev,(ID3D11Resource *)depth,NULL,&dsv)==S_OK);
    D3D11_DEPTH_STENCIL_VIEW_DESC msdepth;
    ID3D11DepthStencilView_GetDesc(dsv,&msdepth);
    CHECK(msdepth.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS);
    check_read_only_depth(dev,ctx,depth,msdepth);
    ID3D11DeviceContext_ClearDepthStencilView(ctx,dsv,D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,msrt,blue);
    ID3D11DeviceContext_ResolveSubresource(ctx,(ID3D11Resource *)color,0,(ID3D11Resource *)multisample,0,desc.Format);
    ID3D11DepthStencilView_Release(dsv);
    ID3D11Texture2D_Release(depth);
    ID3D11RenderTargetView_Release(msrt);
    ID3D11Texture2D_Release(multisample);
    D3D11_TEXTURE2D_DESC staging={1,1,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},
        D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
    ID3D11Texture2D *pixel;
    D3D11_MAPPED_SUBRESOURCE mapped;
    CHECK(ID3D11Device_CreateTexture2D(dev,&staging,NULL,&pixel)==S_OK);
    D3D11_BOX center={200,150,0,201,151,1};
    ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)pixel,0,0,0,0,
        (ID3D11Resource *)color,0,&center);
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)pixel,0,D3D11_MAP_READ,0,&mapped)==S_OK);
    CHECK(*(UINT *)mapped.pData==0xffff0000 && mapped.RowPitch>=4);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)pixel,0);
    ID3D11Texture2D_Release(pixel);
    desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
    desc.Format=DXGI_FORMAT_R24G8_TYPELESS;
    desc.MiscFlags=0;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&depth)==S_OK);
    ID3D11Texture2D_GetDesc(depth,&actual);
    CHECK(actual.Format==desc.Format && actual.BindFlags==desc.BindFlags);
    D3D11_DEPTH_STENCIL_VIEW_DESC view={DXGI_FORMAT_D24_UNORM_S8_UINT,D3D11_DSV_DIMENSION_TEXTURE2D};
    check_read_only_depth(dev,ctx,depth,view);
    D3D11_SHADER_RESOURCE_VIEW_DESC sample={.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
        .ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D,.Texture2D={0,1}};
    CHECK(ID3D11Device_CreateDepthStencilView(dev,(ID3D11Resource *)depth,&view,&dsv)==S_OK);
    CHECK(FAILED(ID3D11Device_CreateShaderResourceView(dev,(ID3D11Resource *)depth,NULL,&src)));
    CHECK(ID3D11Device_CreateShaderResourceView(dev,(ID3D11Resource *)depth,&sample,&src)==S_OK);
    ID3D11ShaderResourceView_Release(src);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&rtv,dsv);
    ID3D11DeviceContext_ClearDepthStencilView(ctx,dsv,D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,0,NULL,NULL);
    ID3D11DepthStencilView_Release(dsv);
    ID3D11Texture2D_Release(depth);
    desc.Format=DXGI_FORMAT_R32G8X24_TYPELESS;
    view.Format=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    CHECK(ID3D11Device_CreateTexture2D(dev,&desc,NULL,&depth)==S_OK);
    check_read_only_depth(dev,ctx,depth,view);
    ID3D11Texture2D_Release(depth);
    ID3D11RenderTargetView_Release(rtv);
    ID3D11Texture2D_Release(color);
    ID3D11DeviceContext_Release(ctx);
    ID3D11Device_Release(dev);
}

/* Keep a live parent target while a second process creates its own device.
 * Exit with a live buffer as happens when a GPU helper is restarted. */
static void check_child(HWND hwnd)
{
    WCHAR path[MAX_PATH],args[]=L"interop.exe --child=00000000";
    for (UINT n=0;n<8;n++) args[sizeof(args)/sizeof(*args)-2-n]=L"0123456789abcdef"[((UINT_PTR)hwnd>>(4*n))&15];
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION pi;
    DWORD code;
    CHECK(GetModuleFileNameW(NULL,path,MAX_PATH));
    CHECK(CreateProcessW(path,args,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi));
    CloseHandle(pi.hThread);
    CHECK(WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(pi.hProcess,&code));
    CloseHandle(pi.hProcess);
    if (code!=42) ExitProcess(code);
}

void start(void)
{
    HMODULE dll=LoadLibraryA("d3d10.dll");
    CHECK(dll);
    __typeof__(&D3D10CreateDevice) create=(void *)GetProcAddress(dll,"D3D10CreateDevice");
    ID3D10Device *ten=(void *)1;
    CHECK(create && create(NULL,D3D10_DRIVER_TYPE_HARDWARE,NULL,0,0,&ten)==E_INVALIDARG && !ten);
    CHECK(create(NULL,D3D10_DRIVER_TYPE_HARDWARE,NULL,0,D3D10_SDK_VERSION,&ten)==S_OK && ten);
    for (WCHAR *p=GetCommandLineW();*p;p++) {
        const WCHAR *flag=L" --child=";
        unsigned i=0;
        while (flag[i] && flag[i]==p[i]) i++;
        if (flag[i]) continue;
        UINT_PTR hwnd=0;
        for (;p[i];i++) hwnd=hwnd*16+(p[i]>='a' ? p[i]-'a'+10 : p[i]-'0');
        if (hwnd) check_remote_swapchain((HWND)hwnd);
        D3D10_TEXTURE2D_DESC desc={8,5,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},
            D3D10_USAGE_DEFAULT,D3D10_BIND_RENDER_TARGET};
        ID3D10Texture2D *tex;
        ID3D10RenderTargetView *view;
        const FLOAT green[4]={0,1,0,1};
        CHECK(ID3D10Device_CreateTexture2D(ten,&desc,NULL,&tex)==S_OK);
        CHECK(ID3D10Device_CreateRenderTargetView(ten,(ID3D10Resource *)tex,NULL,&view)==S_OK);
        ID3D10Device_ClearRenderTargetView(ten,view,green);
        CHECK(ID3D10Device_GetDeviceRemovedReason(ten)==S_OK);
        ExitProcess(42);
    }
    ID3D11Device *eleven;
    check_framebuffer();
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
    check_dynamic_texture(eleven,ctx);
    check_sampled_update(eleven,ctx);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC1_TYPELESS,8);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC2_UNORM,DXGI_FORMAT_BC2_TYPELESS,16);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC3_UNORM,DXGI_FORMAT_BC3_TYPELESS,16);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC1_UNORM_SRGB,DXGI_FORMAT_BC1_UNORM_SRGB,8);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC2_UNORM_SRGB,DXGI_FORMAT_BC2_UNORM_SRGB,16);
    check_block_texture(eleven,ctx,DXGI_FORMAT_BC3_UNORM_SRGB,DXGI_FORMAT_BC3_UNORM_SRGB,16);
    check_srgb_texture(eleven,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    check_srgb_texture(eleven,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    check_volume(eleven,ctx);
    check_context(eleven,ctx);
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
    check_child(NULL);
    check_child(NULL);
    CHECK(ID3D10Device_GetDeviceRemovedReason(ten)==S_OK);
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
