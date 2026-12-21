#include <windows.h>
#include <dcomp.h>
#include <dxgi.h>
#include <d3d11.h>
#ifdef EXECUTE_TEST_DXGI_HWND
#include "../../../process/process-services.h"
#endif
#ifdef EXECUTE_TEST_D3D11_SHADER
#include "shader-fixture-code.h"
#endif

extern "C" {
__declspec(dllimport) HRESULT ExecuteDxgiSetAdapter(DWORD,LONG,UINT);
__declspec(dllimport) HRESULT ExecuteDxgiCreateDevice(IDXGIAdapter1 *,IDXGIDevice **);
__declspec(dllimport) int _cputs(const char *);
#ifdef EXECUTE_TEST_D3D11_READBACK
__declspec(dllimport) LONG NTAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
__declspec(dllimport) LONG NTAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) LONG NTAPI NtFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);
#endif
#ifdef EXECUTE_TEST_D3D11_BINDINGS
__declspec(dllimport) HRESULT ExecuteDxgiValidateBoundShadersFixture(ID3D11DeviceContext *);
#endif
#if defined(EXECUTE_TEST_D3D11_RTV) || defined(EXECUTE_TEST_DCOMP_ALPHA)
unsigned GuiRequest(HWND,unsigned,unsigned,const void *);
#endif
#ifdef EXECUTE_TEST_D3D11_COM
__declspec(dllimport) HRESULT ExecuteDxgiCreateD3D11FixtureDevice(IDXGIAdapter1 *,ID3D11Device **);
#endif
#ifdef EXECUTE_TEST_D3D11_TEXTURE
__declspec(dllimport) HRESULT ExecuteDxgiCreateD3D11Texture2D(IDXGIDevice *,const D3D11_TEXTURE2D_DESC *,
    const D3D11_SUBRESOURCE_DATA *,IDXGISurface **);
__declspec(dllimport) HRESULT ExecuteDxgiUploadD3D11Texture2D(IDXGIDevice *,IDXGISurface *,
    const D3D11_TEXTURE2D_DESC *,const D3D11_SUBRESOURCE_DATA *);
#endif
}

static IDXGIDevice *device;
static IDCompositionDesktopDevice *scene;
static IDCompositionVisual2 *visual;
static IDCompositionSurface *surface;

static void require(bool good,UINT code) { if (!good) ExitProcess(code); }

static bool same_guid(REFIID a,REFIID b)
{
    const auto* x=reinterpret_cast<const BYTE*>(&a), *y=reinterpret_cast<const BYTE*>(&b);
    for (UINT i=0;i<sizeof(IID);++i) if (x[i]!=y[i]) return false;
    return true;
}
class Impostor : public IUnknown {
    ULONG refs=1;
public:
    HRESULT WINAPI QueryInterface(REFIID iid,void **out) override {
        *out=nullptr;
        if (same_guid(iid,__uuidof(IDXGIDevice))) return device->QueryInterface(iid,out);
        if (!same_guid(iid,__uuidof(IUnknown))) return E_NOINTERFACE;
        *out=this; AddRef(); return S_OK;
    }
    ULONG WINAPI AddRef() override { return ++refs; }
    ULONG WINAPI Release() override { return --refs; }
};

#ifdef EXECUTE_TEST_D3D11_TEXTURE
static D3D11_TEXTURE2D_DESC typed_desc()
{
    return {2,2,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,0,0,0};
}
static void tiled_rows(BYTE *rows,UINT color)
{
    for (UINT row=0;row<2;row++)
        for (UINT i=0;i<8;i++) rows[row*9+i]=(BYTE)(color>>((i%4)*8));
    rows[8]=0xa5; // Padding is not a texel, and there is no trailing pad.
}
#ifdef EXECUTE_TEST_D3D11_COM
static ID3D11Device *d3d;
static IUnknown *identity(IUnknown *object)
{
    IUnknown *out;
    require(object->QueryInterface(__uuidof(IUnknown),(void **)&out)==S_OK && out,110);
    return out;
}
static void same_identity(IUnknown *a,IUnknown *b,bool expected)
{
    IUnknown *left=identity(a),*right=identity(b);
    require((left==right)==expected,111);
    left->Release();
    right->Release();
}
static void create_com_device(IDXGIAdapter1 *adapter)
{
    ID3D11Device *again=(ID3D11Device *)1;
    require(ExecuteDxgiCreateD3D11FixtureDevice(nullptr,&again)==E_INVALIDARG && !again,113);
    require(ExecuteDxgiCreateD3D11FixtureDevice(adapter,&d3d)==S_OK && d3d,114);
    require(d3d->QueryInterface(__uuidof(IDXGIDevice),(void **)&device)==S_OK && device,116);
    same_identity(device,d3d,true);
    require(device->QueryInterface(__uuidof(ID3D11Device),(void **)&again)==S_OK && again==d3d,115);
    again->Release();
    require(d3d->GetDeviceRemovedReason()==S_OK,170);
    DWORD data=0;
    require(d3d->CheckFeatureSupport(D3D11_FEATURE_THREADING,&data,sizeof(data))==E_NOTIMPL,117);
}
static void com_constructor()
{
    BYTE rows[17];
    tiled_rows(rows,0xffac00ac);
    D3D11_TEXTURE2D_DESC desc=typed_desc(),bad=desc;
    D3D11_SUBRESOURCE_DATA init={rows,9,0};
    require(d3d->CreateTexture2D(&desc,&init,nullptr)==S_FALSE,118);
    ID3D11Texture2D *texture=(ID3D11Texture2D *)1;
    bad.Width=0;
    require(d3d->CreateTexture2D(&bad,&init,&texture)==E_INVALIDARG && !texture,119);
    bad=desc; bad.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    require(d3d->CreateTexture2D(&bad,&init,&texture)==DXGI_ERROR_UNSUPPORTED && !texture,120);
    require(d3d->CreateTexture2D(&desc,&init,&texture)==S_OK && texture,121);
    ID3D11Device *owner=nullptr;
    texture->GetDevice(&owner);
    require(owner==d3d,122);
    IDXGISurface *surface=nullptr;
    require(texture->QueryInterface(__uuidof(IDXGISurface),(void **)&surface)==S_OK && surface,123);
    same_identity(texture,surface,true);
    ID3D11Resource *resource=nullptr;
    require(surface->QueryInterface(__uuidof(ID3D11Resource),(void **)&resource)==S_OK && resource,124);
    same_identity(resource,texture,true);
    resource->Release();
    IDXGIDevice *back=nullptr;
    require(surface->GetDevice(__uuidof(IDXGIDevice),(void **)&back)==S_OK && back==device,125);
    back->Release();
    DXGI_MAPPED_RECT mapped;
    require(surface->Map(&mapped,DXGI_MAP_WRITE)==DXGI_ERROR_UNSUPPORTED && !mapped.pBits,126);
    D3D11_TEXTURE2D_DESC got={};
    D3D11_RESOURCE_DIMENSION type=D3D11_RESOURCE_DIMENSION_UNKNOWN;
    texture->GetDesc(&got);
    texture->GetType(&type);
    require(got.Width==2 && got.Height==2 && got.MipLevels==1 && got.Format==desc.Format &&
        type==D3D11_RESOURCE_DIMENSION_TEXTURE2D,127);
    ID3D11DeviceContext *immediate=nullptr,*again=nullptr;
    d3d->GetImmediateContext(&immediate);
    owner->GetImmediateContext(&again);
    require(immediate && again==immediate && immediate->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE,128);
    same_identity(immediate,owner,false);
    owner->Release();
    require(again->Release()==1,129);
    const DWORD tag=0xac1234ab;
    const GUID key={0xc137823d,0x8216,0x4a51,{8,3,6,0,1,5,4,1}};
    require(texture->SetPrivateData(key,sizeof(tag),&tag)==S_OK,130);
    DWORD got_tag=0;
    UINT bytes=sizeof(got_tag);
    require(surface->GetPrivateData(key,&bytes,&got_tag)==S_OK && got_tag==tag,131);
    require(texture->SetPrivateDataInterface(key,immediate)==S_OK,132);
    require(immediate->Release()==1,133);

    // The aggregate texture's last ref, not the D3D11 view, owns GPU destruction.
    require(texture->Release()==1 && surface->Release()==0,134);
    d3d->GetImmediateContext(&immediate);
    require(immediate==again,135);
    immediate->GetDevice(&owner);
    require(owner==d3d,136);
    owner->Release();
    require(immediate->Release()==0,137);
}
#endif

#ifdef EXECUTE_TEST_D3D11_RTV
static D3D11_TEXTURE2D_DESC target_desc()
{
    auto desc=typed_desc();
    desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    return desc;
}
static void test_views()
{
    auto desc=target_desc();
    ID3D11Texture2D *texture;
    require(d3d->CreateTexture2D(&desc,nullptr,&texture)==S_OK,150);
    ID3D11RenderTargetView *view=(ID3D11RenderTargetView *)1;
    D3D11_RENDER_TARGET_VIEW_DESC good={DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_RTV_DIMENSION_TEXTURE2D,{0}};
    D3D11_RENDER_TARGET_VIEW_DESC bad=good;
    bad.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    require(d3d->CreateRenderTargetView(texture,&bad,&view)==E_INVALIDARG && !view,151);
    bad=good; bad.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    require(d3d->CreateRenderTargetView(texture,&bad,&view)==E_INVALIDARG && !view,152);
    bad=good; bad.Texture2D.MipSlice=1;
    require(d3d->CreateRenderTargetView(texture,&bad,&view)==E_INVALIDARG && !view,153);
    require(d3d->CreateRenderTargetView(texture,&good,nullptr)==S_FALSE,154);
    require(d3d->CreateRenderTargetView(texture,nullptr,&view)==S_OK && view,155);
    ID3D11View *base=nullptr;
    require(view->QueryInterface(__uuidof(ID3D11View),(void **)&base)==S_OK && base,156);
    same_identity(view,base,true); same_identity(view,texture,false);
    base->Release();
    ID3D11Device *owner;
    view->GetDevice(&owner);
    require(owner==d3d,157);
    owner->Release();
    D3D11_RENDER_TARGET_VIEW_DESC output={};
    view->GetDesc(&output);
    require(output.Format==good.Format && output.ViewDimension==good.ViewDimension && output.Texture2D.MipSlice==0,158);
    require(texture->Release()==1,159);
    ID3D11Resource *held;
    view->GetResource(&held);
    same_identity(held,texture,true);
    require(view->Release()==0 && held->Release()==0,160);
}
static void test_wire_scope(bool disabled)
{
    struct request { UINT cmd,id,width,height,pitch,size; UINT64 ptr; };
    static_assert(sizeof(request)==32);
    auto call=[](request data){ return GuiRequest(nullptr,0xffff0101,2,&data); };
    if (disabled) {
        require(call({16,1,0,0,0,28,1})==0xc00000bb,305);
        require(call({15,0,0,0,0,12,1})==0xc00000bb,243);
        require(call({13,0,1,1,0,4,1})==0xc00000bb,232);
        require(call({14,0,0,1,0,4,1})==0xc00000bb,233);
        require(call({12,0,0,0,0,4,1})==0xc00000bb,208);
        require(call({11,0,0,0,0,0,0})==0xc00000bb,172);
        require(call({10,1,0,0,0,16,1})==0xc00000bb,161);
        return;
    }
    require(call({11,1,0,0,0,0,0})==0xc000000d,173);
    require(call({11,0,0,0,0,16,1})==0xc000000d,174);
    const UINT token=call({9,0,2,2,0,0,0});
    require(token && token<=0x7fffffff,162);
    require(call({10,token,0,0,0,16,1})==0xc0000005,163);
    require(call({16,token,0,0,0,28,1})==0xc0000005,306);
    require(call({16,token,0,0,0,16,1})==0xc000000d,307);
    require(call({4,token,0,0,0,0,0})==0,164);
    require(call({10,token,0,0,0,16,1})==0xc0000008,165);
    require(call({16,token,0,0,0,28,1})==0xc0000008,308);
}
#endif

#ifdef EXECUTE_TEST_D3D11_VERTEX
static ID3D11Resource *vertex_resource;
static void test_vertex_buffer()
{
    FLOAT points[12]={-0.95f,-0.95f,0,1, -0.05f,-0.95f,0,1, -0.50f,0.95f,0,1};
    const D3D11_BUFFER_DESC desc={sizeof(points),D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER,0,0,0};
    const D3D11_SUBRESOURCE_DATA initial={points,17,19}; // Buffer ignores image pitches.
    require(d3d->CreateBuffer(&desc,&initial,nullptr)==S_FALSE,190);
    ID3D11Buffer *buffer=(ID3D11Buffer *)1;
    require(d3d->CreateBuffer(nullptr,&initial,&buffer)==E_INVALIDARG && !buffer,191);
    require(d3d->CreateBuffer(&desc,nullptr,&buffer)==E_INVALIDARG && !buffer,192);
    auto bad=desc;
    bad.ByteWidth=65540;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,193);
    bad=desc; bad.ByteWidth=47;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,194);
    bad=desc; bad.Usage=D3D11_USAGE_DYNAMIC;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,195);
    bad=desc; bad.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,196);
    bad=desc; bad.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,197);
    bad=desc; bad.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bad.StructureByteStride=16;
    require(d3d->CreateBuffer(&bad,&initial,&buffer)==DXGI_ERROR_UNSUPPORTED && !buffer,198);
    const D3D11_SUBRESOURCE_DATA unreadable={(void *)1,0,0};
    require(d3d->CreateBuffer(&desc,&unreadable,&buffer)==E_INVALIDARG && !buffer,199);
    require(d3d->CreateBuffer(&desc,&initial,&buffer)==S_OK && buffer,200);
    volatile FLOAT *rewrite=points;
    for (UINT i=0;i<12;i+=4) rewrite[i]=-points[i]; // A CPU alias would draw the mirror triangle.
    require(buffer->QueryInterface(__uuidof(ID3D11Resource),(void **)&vertex_resource)==S_OK,201);
    same_identity(buffer,vertex_resource,true);
    D3D11_RESOURCE_DIMENSION type=D3D11_RESOURCE_DIMENSION_UNKNOWN;
    vertex_resource->GetType(&type);
    require(type==D3D11_RESOURCE_DIMENSION_BUFFER,202);
    ID3D11Device *owner=nullptr;
    vertex_resource->GetDevice(&owner);
    require(owner==d3d,203);
    owner->Release();
    D3D11_BUFFER_DESC got={};
    buffer->GetDesc(&got);
    require(got.ByteWidth==sizeof(points) && got.Usage==D3D11_USAGE_IMMUTABLE &&
        got.BindFlags==D3D11_BIND_VERTEX_BUFFER && !got.CPUAccessFlags && !got.MiscFlags && !got.StructureByteStride,204);
    require(buffer->Release()==1,205);
}
#endif

#ifdef EXECUTE_TEST_D3D11_IO
static ID3D11Buffer *bound_vertex;
static ID3D11RenderTargetView *bound_target;
static ID3D11Texture2D *bound_texture;
static void check_io(ID3D11DeviceContext *ctx,ID3D11Buffer *vertex,ID3D11RenderTargetView *target)
{
    ID3D11Buffer *read_vertex=(ID3D11Buffer *)1;
    UINT stride=99,offset=99;
    ctx->IAGetVertexBuffers(0,1,&read_vertex,&stride,&offset);
    require(read_vertex==vertex && stride==(vertex ? 16 : 0) && !offset,270);
    if (read_vertex) {
        D3D11_BUFFER_DESC desc={};
        read_vertex->GetDesc(&desc);
        require(desc.ByteWidth==48 && desc.Usage==D3D11_USAGE_IMMUTABLE,271);
        ID3D11Device *owner=nullptr;
        read_vertex->GetDevice(&owner);
        require(owner==d3d,272);
        owner->Release();
        read_vertex->Release();
    }
    D3D11_PRIMITIVE_TOPOLOGY topology=D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
    ctx->IAGetPrimitiveTopology(&topology);
    require(topology==(vertex ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST : D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED),273);

    ID3D11RenderTargetView *read_target=(ID3D11RenderTargetView *)1;
    ID3D11DepthStencilView *depth=(ID3D11DepthStencilView *)1;
    ctx->OMGetRenderTargets(1,&read_target,&depth);
    require(read_target==target && !depth,274);
    if (read_target) {
        ID3D11Resource *resource=nullptr;
        read_target->GetResource(&resource);
        require(static_cast<ID3D11Texture2D *>(resource)==bound_texture,275);
        ID3D11Device *owner=nullptr;
        resource->GetDevice(&owner);
        require(owner==d3d,276);
        owner->Release();
        resource->Release();
        read_target->Release();
    }
}
static void bind_io()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    check_io(ctx,nullptr,nullptr);
    require(vertex_resource && vertex_resource->QueryInterface(__uuidof(ID3D11Buffer),(void **)&bound_vertex)==S_OK,277);
    require(vertex_resource->Release()==1,278);
    vertex_resource=nullptr;
    auto desc=typed_desc();
    desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    require(d3d->CreateTexture2D(&desc,nullptr,&bound_texture)==S_OK,279);
    require(d3d->CreateRenderTargetView(bound_texture,nullptr,&bound_target)==S_OK,280);
    require(bound_texture->Release()==1,281);
    const UINT stride=16,zero=0,misaligned=1,exhausted=4,overflow=0xfffffffcu,wrong_stride=12;
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&stride,&zero);
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&stride,&zero);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,&bound_target,nullptr);
    ctx->OMSetRenderTargets(1,&bound_target,nullptr);
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&wrong_stride,&zero);
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&stride,&misaligned);
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&stride,&exhausted);
    ctx->IASetVertexBuffers(0,1,&bound_vertex,&stride,&overflow);
    ctx->IASetVertexBuffers(1,1,(ID3D11Buffer *const *)1,&stride,&zero);
    const void *counterfeit_vertex=*(const void *const *)bound_vertex;
    ID3D11Buffer *invalid=(ID3D11Buffer *)&counterfeit_vertex;
    ctx->IASetVertexBuffers(0,1,&invalid,&stride,&zero);
    invalid=(ID3D11Buffer *)bound_target;
    ctx->IASetVertexBuffers(0,1,&invalid,&stride,&zero);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    const void *counterfeit_target=*(const void *const *)bound_target;
    ID3D11RenderTargetView *wrong=(ID3D11RenderTargetView *)&counterfeit_target;
    ctx->OMSetRenderTargets(1,&wrong,nullptr);
    wrong=(ID3D11RenderTargetView *)bound_vertex;
    ctx->OMSetRenderTargets(1,&wrong,nullptr);
    ctx->OMSetRenderTargets(2,(ID3D11RenderTargetView *const *)1,nullptr);
    ctx->OMSetRenderTargets(0,nullptr,(ID3D11DepthStencilView *)1);
    check_io(ctx,bound_vertex,bound_target);
    require(bound_vertex->Release()==0 && bound_target->Release()==0,282);
    require(ctx->Release()==0,283);
    d3d->GetImmediateContext(&ctx);
    check_io(ctx,bound_vertex,bound_target); // Only internal pins remain.
    require(ctx->Release()==0,284);
}
static void unbind_rebind_io()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    ID3D11Buffer *vertex;
    ID3D11RenderTargetView *view;
    UINT stride,offset;
    ctx->IAGetVertexBuffers(0,1,&vertex,&stride,&offset);
    ctx->OMGetRenderTargets(1,&view,nullptr);
    require(vertex==bound_vertex && view==bound_target,285);
    ID3D11Buffer *empty=nullptr;
    ctx->IASetVertexBuffers(0,1,&empty,nullptr,nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    check_io(ctx,nullptr,nullptr);
    ctx->IASetVertexBuffers(0,1,&vertex,&stride,&offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,&view,nullptr);
    ctx->ClearState();
    check_io(ctx,nullptr,nullptr);
    ctx->IASetVertexBuffers(0,1,&vertex,&stride,&offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,&view,nullptr);
    require(vertex->Release()==0 && view->Release()==0,286);
    require(ctx->Release()==0,287);
}
static void lost_io()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    ID3D11Buffer *empty=nullptr;
    ctx->IASetVertexBuffers(0,1,&empty,nullptr,nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    check_io(ctx,bound_vertex,bound_target);
    require(ctx->Release()==0,288);
}
#endif

#ifdef EXECUTE_TEST_D3D11_SHADER
static ID3D11VertexShader *shader_a,*shader_b;
static ID3D11PixelShader *shader_ps;
static ID3D11InputLayout *shader_layout;
static void test_shaders()
{
    const D3D11_INPUT_ELEMENT_DESC element={"position",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,
        D3D11_INPUT_PER_VERTEX_DATA,0};
    require(d3d->CreateVertexShader(vs_a,sizeof(vs_a),nullptr,nullptr)==S_FALSE,210);
    require(d3d->CreatePixelShader(literal_ps,sizeof(literal_ps),nullptr,nullptr)==S_FALSE,211);
    require(d3d->CreateInputLayout(&element,1,vs_a,sizeof(vs_a),nullptr)==S_FALSE,212);
    require(d3d->CreateVertexShader(literal_ps,sizeof(literal_ps),nullptr,nullptr)==E_INVALIDARG,234);
    shader_a=(ID3D11VertexShader *)1;
    require(d3d->CreateVertexShader(literal_ps,sizeof(literal_ps),nullptr,&shader_a)==E_INVALIDARG &&
        !shader_a,213);
    require(d3d->CreateVertexShader(vs_a,32,nullptr,&shader_a)==E_INVALIDARG && !shader_a,214);
    require(d3d->CreateVertexShader(vs_a,sizeof(vs_a),(ID3D11ClassLinkage *)1,&shader_a)==DXGI_ERROR_UNSUPPORTED &&
        !shader_a,215);
    require(d3d->CreateVertexShader((void *)1,sizeof(vs_a),nullptr,&shader_a)==E_INVALIDARG &&
        !shader_a,235);
    auto bad=element; bad.AlignedByteOffset=4;
    require(d3d->CreateInputLayout(&bad,1,vs_a,sizeof(vs_a),nullptr)==E_INVALIDARG,236);
    shader_layout=(ID3D11InputLayout *)1;
    require(d3d->CreateInputLayout(&bad,1,vs_a,sizeof(vs_a),&shader_layout)==E_INVALIDARG &&
        !shader_layout,216);
    require(d3d->CreateInputLayout((D3D11_INPUT_ELEMENT_DESC *)1,1,vs_a,sizeof(vs_a),&shader_layout)==
        E_INVALIDARG && !shader_layout,237);
    bad=element; bad.SemanticName=(const char *)1;
    require(d3d->CreateInputLayout(&bad,1,vs_a,sizeof(vs_a),&shader_layout)==E_INVALIDARG &&
        !shader_layout,238);
    require(d3d->CreateInputLayout(&element,2,vs_a,sizeof(vs_a),&shader_layout)==DXGI_ERROR_UNSUPPORTED &&
        !shader_layout,217);
    require(d3d->CreateVertexShader(vs_a,sizeof(vs_a),nullptr,&shader_a)==S_OK && shader_a,218);
    require(d3d->CreateVertexShader(vs_b,sizeof(vs_b),nullptr,&shader_b)==S_OK && shader_b,219);
    require(d3d->CreatePixelShader(literal_ps,sizeof(literal_ps),nullptr,&shader_ps)==S_OK && shader_ps,220);
    require(d3d->CreateInputLayout(&element,1,vs_a,sizeof(vs_a),&shader_layout)==S_OK &&
        shader_layout,221);
    require(d3d->CreateVertexShader(vs_b,sizeof(vs_b),nullptr,nullptr)==S_FALSE,239);
    ID3D11DeviceChild *child;
    require(shader_a->QueryInterface(__uuidof(ID3D11DeviceChild),(void **)&child)==S_OK,222);
    same_identity(shader_a,child,true);
    same_identity(shader_a,shader_b,false);
    ID3D11Device *owner;
    child->GetDevice(&owner);
    require(owner==d3d,223);
    owner->Release();
    require(shader_ps->QueryInterface(__uuidof(ID3D11VertexShader),(void **)&owner)==E_NOINTERFACE &&
        !owner,224);
    shader_layout->GetDevice(&owner);
    require(owner==d3d,225);
    owner->Release();
    const GUID key={0x01347a02,0x572b,0x2208,{2,3,5,7,8,9,4,1}};
    const UINT tag=0xa76812b3;
    require(shader_a->SetPrivateData(key,sizeof(tag),&tag)==S_OK,226);
    UINT got=0,size=sizeof(got);
    require(child->GetPrivateData(key,&size,&got)==S_OK && got==tag,227);
    require(child->Release()==1,228);
}
#endif

#ifdef EXECUTE_TEST_D3D11_BINDINGS
static ID3D11VertexShader *bound_a,*bound_b;
static ID3D11PixelShader *bound_ps;
static ID3D11InputLayout *bound_layout;
static void check_binding_tuple(ID3D11DeviceContext *ctx,ID3D11VertexShader *vs,
        ID3D11PixelShader *ps,ID3D11InputLayout *layout)
{
    ID3D11VertexShader *read_vs=(ID3D11VertexShader *)1;
    ID3D11PixelShader *read_ps=(ID3D11PixelShader *)1;
    ID3D11InputLayout *read_layout=(ID3D11InputLayout *)1;
    UINT count=99;
    ID3D11ClassInstance *unused=(ID3D11ClassInstance *)1;
    ctx->VSGetShader(&read_vs,&unused,&count);
    require(read_vs==vs && !count && unused==(ID3D11ClassInstance *)1,244);
    count=99;
    ctx->PSGetShader(&read_ps,&unused,&count);
    require(read_ps==ps && !count && unused==(ID3D11ClassInstance *)1,245);
    ctx->IAGetInputLayout(&read_layout);
    require(read_layout==layout,246);
    if (read_vs) read_vs->Release();
    if (read_ps) read_ps->Release();
    if (read_layout) read_layout->Release();
}
static void begin_shader_bindings()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    check_binding_tuple(ctx,nullptr,nullptr,nullptr);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==E_INVALIDARG,247);
    require(ExecuteDxgiValidateBoundShadersFixture(nullptr)==E_INVALIDARG,248);
    bound_a=shader_a; bound_b=shader_b; bound_ps=shader_ps; bound_layout=shader_layout;
    ctx->IASetInputLayout(shader_layout);
    ctx->VSSetShader(shader_a,nullptr,0);
    ctx->VSSetShader(shader_a,nullptr,0); // repeated setters do not create extra pins
    ctx->PSSetShader(shader_ps,nullptr,0);
    ctx->VSSetShader(reinterpret_cast<ID3D11VertexShader *>(shader_ps),nullptr,0);
    ctx->PSSetShader(reinterpret_cast<ID3D11PixelShader *>(shader_a),nullptr,0);
    ctx->IASetInputLayout(reinterpret_cast<ID3D11InputLayout *>(shader_a));
    ctx->VSSetShader(shader_b,(ID3D11ClassInstance *const *)1,1);
    // An unregistered object with the right vtable, or a bad address, is
    // never dereferenced or admitted by the typed owner registry.
    const void *counterfeit=*(const void *const *)shader_b;
    ctx->VSSetShader((ID3D11VertexShader *)&counterfeit,nullptr,0);
    ctx->VSSetShader((ID3D11VertexShader *)1,nullptr,0);
    check_binding_tuple(ctx,bound_a,bound_ps,bound_layout);
    require(shader_a->Release()==0 && shader_ps->Release()==0 && shader_layout->Release()==0,249);
    shader_a=nullptr; shader_ps=nullptr; shader_layout=nullptr;
    require(ctx->Release()==0,250);
    d3d->GetImmediateContext(&ctx); // device alive, context state pins still own real modules
    check_binding_tuple(ctx,bound_a,bound_ps,bound_layout);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==S_OK,251);
    require(ctx->Release()==0,252);
}
static void replace_shader_binding()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    ctx->VSSetShader(shader_b,nullptr,0);
    require(shader_b->Release()==0,253);
    shader_b=nullptr;
    check_binding_tuple(ctx,bound_b,bound_ps,bound_layout);

    ID3D11PixelShader *hold_ps;
    ctx->PSGetShader(&hold_ps,nullptr,nullptr);
    ctx->PSSetShader(nullptr,nullptr,0);
    check_binding_tuple(ctx,bound_b,nullptr,bound_layout);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==E_INVALIDARG,254);
    ctx->PSSetShader(hold_ps,nullptr,0);
    require(hold_ps->Release()==0,255);

    ID3D11InputLayout *hold_layout;
    ctx->IAGetInputLayout(&hold_layout);
    ctx->IASetInputLayout(nullptr);
    check_binding_tuple(ctx,bound_b,bound_ps,nullptr);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==E_INVALIDARG,256);
    ctx->IASetInputLayout(hold_layout);
    require(hold_layout->Release()==0,257);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==S_OK,258);
    require(ctx->Release()==0,259);
}
static void clear_shader_bindings()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ctx->VSGetShader(&vs,nullptr,nullptr);
    ctx->PSGetShader(&ps,nullptr,nullptr);
    ctx->IAGetInputLayout(&layout);
    ctx->ClearState();
    check_binding_tuple(ctx,nullptr,nullptr,nullptr);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==E_INVALIDARG,260);
    ctx->VSSetShader(vs,nullptr,0);
    ctx->PSSetShader(ps,nullptr,0);
    ctx->IASetInputLayout(layout);
    require(vs->Release()==0 && ps->Release()==0 && layout->Release()==0,261);
    require(ctx->Release()==0,262);
}
static void test_lost_bindings()
{
    ID3D11DeviceContext *ctx;
    d3d->GetImmediateContext(&ctx);
    ctx->VSSetShader(nullptr,nullptr,0);
    ctx->PSSetShader(nullptr,nullptr,0);
    ctx->IASetInputLayout(nullptr);
    check_binding_tuple(ctx,bound_b,bound_ps,bound_layout);
    require(ExecuteDxgiValidateBoundShadersFixture(ctx)==DXGI_ERROR_DEVICE_REMOVED,263);
    require(ctx->Release()==0,264);
}
#endif

static void typed_constructor()
{
    BYTE rows[17];
    tiled_rows(rows,0xffac00ac);
    D3D11_TEXTURE2D_DESC desc=typed_desc(),bad=desc;
    D3D11_SUBRESOURCE_DATA init={rows,9,0};
    require(ExecuteDxgiCreateD3D11Texture2D(device,&desc,&init,nullptr)==S_FALSE,94);
    IDXGISurface *texture=(IDXGISurface *)1;
    bad.Width=0;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,&init,&texture)==E_INVALIDARG && !texture,95);
    bad=desc; bad.Usage=D3D11_USAGE_IMMUTABLE; bad.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,nullptr,&texture)==E_INVALIDARG && !texture,96);
    bad=desc; bad.BindFlags=D3D11_BIND_RENDER_TARGET;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,&init,&texture)==DXGI_ERROR_UNSUPPORTED && !texture,97);
    bad=desc; bad.MipLevels=0;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,nullptr,&texture)==DXGI_ERROR_UNSUPPORTED && !texture,98);
    bad=desc; bad.SampleDesc.Count=2;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,&init,&texture)==E_INVALIDARG && !texture,99);
    bad=desc; bad.ArraySize=2;
    require(ExecuteDxgiCreateD3D11Texture2D(device,&bad,&init,&texture)==DXGI_ERROR_UNSUPPORTED && !texture,100);
    D3D11_SUBRESOURCE_DATA wrong={rows,7,0};
    require(ExecuteDxgiCreateD3D11Texture2D(device,&desc,&wrong,&texture)==E_INVALIDARG && !texture,101);
    require(ExecuteDxgiCreateD3D11Texture2D(device,&desc,&init,&texture)==S_OK && texture,102);
    IDXGIDevice *owner=nullptr;
    require(texture->GetDevice(__uuidof(IDXGIDevice),(void **)&owner)==S_OK && owner==device,103);
    owner->Release();
    ID3D11Texture2D *claim=(ID3D11Texture2D *)1;
    require(texture->QueryInterface(__uuidof(ID3D11Texture2D),(void **)&claim)==E_NOINTERFACE && !claim,104);
    DXGI_MAPPED_RECT map;
    require(texture->Map(&map,DXGI_MAP_WRITE)==DXGI_ERROR_UNSUPPORTED && !map.pBits,105);
    require(texture->Release()==0,106);
}
#endif

static void upload(IDXGISurface *update,UINT bgra)
{
#ifdef EXECUTE_TEST_D3D11_TEXTURE
    BYTE rows[17]; tiled_rows(rows,bgra);
    D3D11_TEXTURE2D_DESC desc=typed_desc();
    const D3D11_SUBRESOURCE_DATA source={rows,9,0};
    require(ExecuteDxgiUploadD3D11Texture2D(device,update,&desc,&source)==S_OK,107);
#else
    DXGI_MAPPED_RECT map;
    require(update->Map(&map,DXGI_MAP_WRITE|DXGI_MAP_DISCARD)==S_OK && map.Pitch>=8,80);
    for (UINT row=0;row<2;row++)
        for (UINT col=0;col<2;col++)
            reinterpret_cast<UINT *>(map.pBits+row*map.Pitch)[col]=bgra;
    require(update->Unmap()==S_OK,81);
#endif
}

static void stage(UINT bgra,bool triangle=false,UINT count=6,UINT first=1)
{
#ifdef EXECUTE_TEST_D3D11_COM
    ID3D11Texture2D *texture=nullptr;
    POINT typed_offset={1,1};
    require(surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&texture,&typed_offset)==S_OK &&
        texture && !typed_offset.x && !typed_offset.y,138);
    ID3D11Device *owner=nullptr;
    texture->GetDevice(&owner);
    require(owner==d3d,139);
    ID3D11DeviceContext *context=nullptr;
    owner->GetImmediateContext(&context);
#ifdef EXECUTE_TEST_D3D11_RTV
    ID3D11RenderTargetView *view=nullptr;
    require(owner->CreateRenderTargetView(texture,nullptr,&view)==S_OK && view,166);
    texture->Release();
    const FLOAT color[4]={(FLOAT)((bgra>>16)&255)/255,(FLOAT)((bgra>>8)&255)/255,(FLOAT)(bgra&255)/255,1};
    context->ClearRenderTargetView(view,color);
#ifdef EXECUTE_TEST_D3D11_DRAW
    ID3D11Buffer *vertices=nullptr;
    if (triangle) {
        // Offset skips one float4; StartVertexLocation skips another. Both
        // poison vertices would alter the asymmetric four-pixel proof if used.
        const FLOAT points[8][4]={
            {0.98f,0.98f,0,1}, {0.98f,0.98f,0,1},
            {-0.95f,0.05f,0,1}, {-0.05f,0.05f,0,1}, {-0.5f,0.95f,0,1},
            {0.05f,-0.95f,0,1}, {0.95f,-0.95f,0,1}, {0.5f,-0.05f,0,1},
        };
        const D3D11_BUFFER_DESC desc={sizeof(points),D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER,0,0,0};
        const D3D11_SUBRESOURCE_DATA initial={points,0,0};
        require(owner->CreateBuffer(&desc,&initial,&vertices)==S_OK,300);
        const UINT stride=16,offset=16;
        context->IASetVertexBuffers(0,1,&vertices,&stride,&offset);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(shader_layout);
        context->VSSetShader(shader_a,nullptr,0);
        context->PSSetShader(shader_ps,nullptr,0);
        context->OMSetRenderTargets(1,&view,nullptr);
        const D3D11_VIEWPORT viewport={0,0,2,2,0,1};
        context->RSSetViewports(1,&viewport);
        context->Draw(0,0); // empty draw: does not submit or touch the producer
        context->Draw(count,first);
        context->ClearState();
    }
#endif
    require(surface->EndDraw()==S_OK && surface->EndDraw()==(HRESULT)0x88980802,85);
    const FLOAT yellow[4]={1,1,0,1};
    context->ClearRenderTargetView(view,yellow);
#ifdef EXECUTE_TEST_D3D11_DRAW
    if (vertices) require(vertices->Release()==0,301);
#endif
    view->Release();
#else
    BYTE rows[17];
    tiled_rows(rows,bgra);
#ifdef EXECUTE_TEST_DCOMP_ALPHA
    require(surface->EndDraw()==DXGI_ERROR_INVALID_CALL,453);
#endif
    context->UpdateSubresource(texture,0,nullptr,rows,9,0);
    require(surface->EndDraw()==S_OK && surface->EndDraw()==(HRESULT)0x88980802,85);
    tiled_rows(rows,0xffffff00);
    context->UpdateSubresource(texture,0,nullptr,rows,9,0);
    texture->Release();
#endif
    context->Release();
    owner->Release();
#else
    IDXGISurface *update;
    POINT offset;
    require(surface->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&update,&offset)==S_OK &&
            update && !offset.x && !offset.y,82);
    IDXGISurface *second=(IDXGISurface *)1;
    require(surface->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&second,&offset)==
            (HRESULT)0x88980801 && !second,83);
    IDXGIDevice *owner;
    require(update->GetDevice(__uuidof(IDXGIDevice),(void **)&owner)==S_OK && owner==device,84);
    owner->Release();
    upload(update,bgra);
    require(surface->EndDraw()==S_OK && surface->EndDraw()==(HRESULT)0x88980802,85);
    // EndDraw freezes the published frame. A retained update can no longer
    // mutate its immutable texture snapshot before the later scene Commit.
    upload(update,0xffffff00);
    update->Release();
#endif
}

#ifdef EXECUTE_TEST_D3D11_RTV
static ID3D11Texture2D *copy_src,*copy_dst;
static bool copy_region;

static void stage_copy_region()
{
    POINT origin;
    require(surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&copy_dst,&origin)==S_OK,323);
    ID3D11DeviceContext *context;
    d3d->GetImmediateContext(&context);
    auto desc=target_desc();
    desc.Width=desc.Height=3;
    const UINT large[9]={0xff101010,0xff202020,0xff303030, 0xff404040,0xff00ff00,0xff606060,
                         0xff707070,0xffffff00,0xff909090};
    D3D11_SUBRESOURCE_DATA initial={large,12,0};
    ID3D11Texture2D *source;
    require(d3d->CreateTexture2D(&desc,&initial,&source)==S_OK,324);
    const D3D11_BOX box={1,1,0,2,3,1};
    // No previous producer means the other half of this 2x2 texture is not
    // established. This private profile does not publish the partial result.
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&box);
    UINT raw_box[6]={1,1,1,2,1,0};
    const struct {UINT command,destination,source,height,pitch,bytes; UINT64 address;} raw_shape=
        {18,3,4,0,0,sizeof(raw_box),reinterpret_cast<UINT_PTR>(raw_box)};
    // The independent renderer-side validator must also reject a direct
    // request that bypasses the SDK shape or producer checks.
    require(GuiRequest(nullptr,0xffff0101,2,&raw_shape)==0xc000000d,332);
    const UINT fill[4]={0xff204060,0xff204060,0xff204060,0xff204060};
    context->UpdateSubresource(copy_dst,0,nullptr,fill,8,0);
    raw_box[0]=0xffffffffu;
    require(GuiRequest(nullptr,0xffff0101,2,&raw_shape)==0xc000000d,333);
    Impostor foreign;
    const D3D11_BOX overflow={1,1,0,0xffffffffu,3,1};
    const D3D11_BOX empty={1,1,0,1,3,1};
    const D3D11_BOX inverted={2,1,0,1,3,1};
    const D3D11_BOX wrong_depth={1,1,0,2,3,2};
    context->CopySubresourceRegion(copy_dst,0,0xffffffffu,0,0,source,0,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&overflow);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&empty);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&inverted);
    context->CopySubresourceRegion(copy_dst,0,1,1,0,source,0,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&wrong_depth);
    context->CopySubresourceRegion(copy_dst,1,1,0,0,source,0,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,1,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,1,source,0,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,copy_dst,0,&box);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,reinterpret_cast<ID3D11Resource *>(&foreign),0,&box);
    // Resources 3/4 are the first two live targets after this fixture's
    // known constructor probes retired 1/2. Reject bogus identities before
    // looking at the deliberately unreadable region address.
    const struct {UINT command,destination,source,height,pitch,bytes; UINT64 address;} raw[]={
        {18,0x7fffffff,4,0,0,24,0xffffffffffffffffull},
        {18,3,0x7fffffff,0,0,24,0xffffffffffffffffull},
        {18,3,4,0,0,24,0xffffffffffffffffull},
        {18,3,4,0,0,23,0xffffffffffffffffull},
    };
    require(GuiRequest(nullptr,0xffff0101,2,&raw[0])==0xc0000008 &&
            GuiRequest(nullptr,0xffff0101,2,&raw[1])==0xc0000008,325);
    require(GuiRequest(nullptr,0xffff0101,2,&raw[2])==0xc0000005 &&
            GuiRequest(nullptr,0xffff0101,2,&raw[3])==0xc000000d,326);
    context->CopySubresourceRegion(copy_dst,0,1,0,0,source,0,&box);
    desc.Width=desc.Height=1;
    const UINT red=0xffff0000;
    initial={&red,4,0};
    ID3D11Texture2D *small;
    require(d3d->CreateTexture2D(&desc,&initial,&small)==S_OK,327);
    // A null box is the entire 1x1 source, not the destination extent.
    context->CopySubresourceRegion(copy_dst,0,0,0,0,small,0,nullptr);
    require(source->Release()==0 && small->Release()==0,328);

    desc.Width=desc.Height=2048;
    ID3D11Texture2D *large_source=nullptr,*large_copy=nullptr;
    auto too_wide=desc;
    ++too_wide.Width;
    require(d3d->CreateTexture2D(&too_wide,nullptr,&large_source)==DXGI_ERROR_UNSUPPORTED && !large_source &&
            d3d->CreateTexture2D(&desc,&initial,&large_source)==DXGI_ERROR_UNSUPPORTED && !large_source,453);
    require(d3d->CreateTexture2D(&desc,nullptr,nullptr)==S_FALSE &&
            d3d->CreateTexture2D(&desc,nullptr,&large_source)==S_OK &&
            d3d->CreateTexture2D(&desc,nullptr,&large_copy)==S_OK,454);
    ID3D11RenderTargetView *large_view;
    require(d3d->CreateRenderTargetView(large_source,nullptr,&large_view)==S_OK,455);
    const FLOAT magenta[4]={1,0,1,1};
    context->ClearRenderTargetView(large_view,magenta);
    context->CopyResource(large_copy,large_source);
    const D3D11_BOX far_corner={2047,2047,0,2048,2048,1};
    context->CopySubresourceRegion(copy_dst,0,0,0,0,large_copy,0,&far_corner);
    require(large_view->Release()==0 && large_source->Release()==0 && large_copy->Release()==0,456);

    require(surface->EndDraw()==S_OK,329);
    desc=target_desc();
    initial={fill,8,0};
    require(d3d->CreateTexture2D(&desc,&initial,&copy_src)==S_OK,330);
    context->Release();
}

static void stage_copy()
{
    auto desc=target_desc();
    POINT origin;
    require(surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&copy_dst,&origin)==S_OK,310);
    require(d3d->CreateTexture2D(&desc,nullptr,&copy_src)==S_OK,311);
    ID3D11DeviceContext *context;
    d3d->GetImmediateContext(&context);
    // Distinct corners and an odd pitch make a transposition or clear visible.
    const BYTE rows[17]={0,0,255,255, 0,255,0,255, 0xa5, 255,0,0,255, 0,255,255,255};
    context->UpdateSubresource(copy_src,0,nullptr,rows,9,0);
    const struct {UINT command,destination,source,height,pitch,bytes; UINT64 address;} malformed[]={
        {17,0x7fffffff,1,0,0,0,0}, {17,1,1,0,0,0,0},
        {17,1,2,0,0,0,0xffffffffffffffffull}, {17,1,2,1,0,0,0},
    };
    require(GuiRequest(nullptr,0xffff0101,2,&malformed[0])==0xc0000008,312);
    for (UINT i=1;i<4;++i)
        require(GuiRequest(nullptr,0xffff0101,2,&malformed[i])==0xc000000d,313);
    context->CopyResource(copy_dst,copy_src);
    // Valid void calls only submit once, and invalid ones never replace that
    // producer. A live nontexture/foreign COM input must not be dereferenced.
    ID3D11Texture2D *wrong,*unwritten;
    desc.Width=1;
    require(d3d->CreateTexture2D(&desc,nullptr,&wrong)==S_OK,314);
    desc.Width=2;
    require(d3d->CreateTexture2D(&desc,nullptr,&unwritten)==S_OK,315);
    Impostor foreign;
    context->CopyResource(copy_dst,wrong);
    context->CopyResource(copy_dst,unwritten);
    context->CopyResource(copy_dst,copy_dst);
    context->CopyResource(copy_dst,nullptr);
    context->CopyResource(copy_dst,reinterpret_cast<ID3D11Resource *>(&foreign));
    require(wrong->Release()==0 && unwritten->Release()==0 && copy_src->Release()==0,316);
    copy_src=nullptr;
    require(surface->EndDraw()==S_OK,317);

    // Distinct live textures make loss a meaningful rejection rather than
    // short-circuiting it in the guest's shape/type checks.
    require(d3d->CreateTexture2D(&desc,nullptr,&copy_src)==S_OK,318);
    context->UpdateSubresource(copy_src,0,nullptr,rows,9,0);
    context->Release();
}
#endif

#ifdef EXECUTE_TEST_DCOMP_ALPHA
static void stage_alpha(DXGI_ALPHA_MODE mode,UINT bgra)
{
    IDCompositionSurface *next=nullptr;
    require(scene->CreateSurface(2,2,DXGI_FORMAT_B8G8R8A8_UNORM,mode,&next)==S_OK &&
        next && next->EndDraw()==(HRESULT)0x88980802,450);
    require(visual->SetContent(next)==S_OK,451);
    surface->Release();
    surface=next;
    stage(bgra);
}
#endif

static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if(msg==WM_PAINT)
    {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        HBRUSH blue=CreateSolidBrush(RGB(0,0,255));
        FillRect(dc,&paint.rcPaint,blue);
        DeleteObject(blue);
        EndPaint(hwnd,&paint);
        return 0;
    }
    if(msg==WM_KEYDOWN) switch(w)
    {
#ifdef EXECUTE_TEST_D3D11_VERTEX
        case 'V': require(vertex_resource && vertex_resource->Release()==0,206);
                  vertex_resource=nullptr; _cputs("vertex retired\n"); return 0;
#endif
#ifdef EXECUTE_TEST_D3D11_SHADER
        case 'J': require(shader_a && shader_a->Release()==0,229);
                  shader_a=nullptr; _cputs("shader retired\n"); return 0;
#endif
#ifdef EXECUTE_TEST_D3D11_IO
        case 'I': bind_io(); _cputs("bound native I/O\n"); return 0;
        case 'O': unbind_rebind_io(); _cputs("rebound native I/O\n"); return 0;
        case 'N': lost_io(); _cputs("lost native I/O unchanged\n"); return 0;
#endif
#ifdef EXECUTE_TEST_D3D11_BINDINGS
        case 'T': begin_shader_bindings(); _cputs("bound native shaders\n"); return 0;
        case 'U': replace_shader_binding(); _cputs("replaced native shaders\n"); return 0;
        case 'W': clear_shader_bindings(); _cputs("cleared native bindings\n"); return 0;
        case 'Y': test_lost_bindings(); _cputs("lost native bindings unchanged\n"); return 0;
#endif
#ifdef EXECUTE_TEST_D3D11_DRAW
        case 'G': stage(0xffff0000,true); _cputs("triangle staged\n"); return 0;
        case 'P': stage(0xffff0000,true,6,0xffffffffu); return 0;
        case 'Z': stage(0xffff0000,true,0xffffffffu,1); return 0;
        case 'H': require(scene->Commit()==S_OK,302); _cputs("triangle commit\n"); return 0;
        case 'M': {
            ID3D11DeviceContext *ctx;
            d3d->GetImmediateContext(&ctx);
            ctx->Draw(3,0);
            require(d3d->GetDeviceRemovedReason()==DXGI_ERROR_DEVICE_REMOVED,303);
            ctx->Release();
            _cputs("lost draw ignored\n");
            return 0;
        }
#endif
#ifdef EXECUTE_TEST_D3D11_RTV
        case 'R': if (copy_region) stage_copy_region(); else stage_copy();
                  _cputs("copy staged\n"); return 0;
        case 'S': require(surface->Release()==1,322); surface=nullptr;
                  require(scene->Commit()==S_OK,319); _cputs("copy committed\n"); return 0;
        case 'E': {
            ID3D11DeviceContext *context;
            d3d->GetImmediateContext(&context);
            require(d3d->GetDeviceRemovedReason()==DXGI_ERROR_DEVICE_REMOVED,320);
            if (copy_region) context->CopySubresourceRegion(copy_dst,0,0,0,0,copy_src,0,nullptr);
            else context->CopyResource(copy_dst,copy_src);
            copy_src->Release(); copy_src=nullptr;
            copy_dst->Release(); copy_dst=nullptr;
            context->Release();
            _cputs("lost copy ignored\n");
            return 0;
        }
#endif
#ifdef EXECUTE_TEST_DCOMP_ALPHA
        case 'A': stage(0x80800000); _cputs("red staged\n"); return 0;
        case 'H': stage_alpha(DXGI_ALPHA_MODE_IGNORE,0x00ff0000); _cputs("ignore staged\n"); return 0;
        case 'J': stage_alpha(DXGI_ALPHA_MODE_UNSPECIFIED,0x8000c800); _cputs("unspecified staged\n"); return 0;
        case 'W': stage_alpha(DXGI_ALPHA_MODE_PREMULTIPLIED,0x80800000); _cputs("premultiplied staged\n"); return 0;
#else
        case 'A': stage(0xffff0000); _cputs("red staged\n"); return 0;
#endif
        case 'B': require(scene->Commit()==S_OK,86); _cputs("red commit\n"); return 0;
        case 'C': stage(0xff00ff00); _cputs("green staged\n"); return 0;
        case 'D': require(surface->Release()==1,87); surface=nullptr;
                  require(scene->Commit()==S_OK,88); _cputs("green commit\n"); return 0;
#ifdef EXECUTE_TEST_D3D11_COM
        case 'K': require(d3d->GetDeviceRemovedReason()==DXGI_ERROR_DEVICE_REMOVED,171);
#ifdef EXECUTE_TEST_D3D11_SHADER
                  {
                      ID3D11VertexShader *lost=(ID3D11VertexShader *)1;
                      require(d3d->CreateVertexShader(vs_a,sizeof(vs_a),nullptr,&lost)==DXGI_ERROR_DEVICE_REMOVED &&
                          !lost,230);
                  }
#endif
                  _cputs("owning device removed\n"); return 0;
#endif
        case 'L': require(scene->Commit()==E_FAIL,89); _cputs("lost commit refused\n"); return 0;
        case 'X':
#ifdef EXECUTE_TEST_DCOMP_ALPHA
                  require(surface->Release()==1,456);
                  surface=nullptr;
#endif
                  require(visual->SetContent(nullptr)==S_OK,90); _cputs("released\n"); return 0;
        case 'F': require(scene->Commit()==S_OK,91); _cputs("cleared\n"); return 0;
        case 'Q': PostQuitMessage(42); return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

#ifdef EXECUTE_TEST_D3D11_READBACK
static void finish_readback(ID3D11Texture2D *stage,ID3D11DeviceContext *context)
{
    if (stage) require(stage->Release()==0,340);
    if (context) require(context->Release()==0,341);
    require(d3d->Release()==1 && device->Release()==0,342);
    ExitProcess(42);
}

static void test_rgba_readback(ID3D11DeviceContext *context,ID3D11Texture2D *bgra_stage)
{
    D3D11_TEXTURE2D_DESC desc=target_desc();
    desc.Width=3;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ID3D11Texture2D *target,*stage;
    require(d3d->CreateTexture2D(&desc,nullptr,&target)==S_OK && target,457);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    desc.BindFlags=0;
    require(d3d->CreateTexture2D(&desc,nullptr,&stage)==S_OK && stage,458);
    D3D11_RENDER_TARGET_VIEW_DESC wrong={DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_RTV_DIMENSION_TEXTURE2D,{0}};
    ID3D11RenderTargetView *view=(ID3D11RenderTargetView *)1;
    require(d3d->CreateRenderTargetView(target,&wrong,&view)==E_INVALIDARG && !view,459);
    require(d3d->CreateRenderTargetView(target,nullptr,&view)==S_OK && view,460);
    view->GetDesc(&wrong);
    require(wrong.Format==DXGI_FORMAT_R8G8B8A8_UNORM,461);
    const FLOAT red[4]={1,0,0,1};
    context->ClearRenderTargetView(view,red);
    context->CopyResource(bgra_stage,target);
    context->CopyResource(stage,target);
    D3D11_MAPPED_SUBRESOURCE map={};
    require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==S_OK && map.RowPitch==12 && map.DepthPitch==24,462);
    const BYTE *pixels=(const BYTE *)map.pData;
    for (UINT i=0;i<6;++i)
        require(pixels[i*4]==255 && !pixels[i*4+1] && !pixels[i*4+2] && pixels[i*4+3]==255,463);
    context->Unmap(stage,0);
    require(view->Release()==0 && target->Release()==0 && stage->Release()==0,464);
    _cputs("RGBA8 render target bytes verified\n");
}

static void test_readback(WCHAR mode)
{
    auto rd=typed_desc();
    rd.Width=3;
    rd.Usage=D3D11_USAGE_STAGING;
    rd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *stage=(ID3D11Texture2D *)1;
    if (mode==L'{')
    {
        require(d3d->CreateTexture2D(&rd,nullptr,&stage)==DXGI_ERROR_UNSUPPORTED && !stage,343);
        finish_readback(nullptr,nullptr);
    }
    require(d3d->CreateTexture2D(&rd,nullptr,nullptr)==S_FALSE &&
        d3d->CreateTexture2D(&rd,nullptr,&stage)==S_OK && stage,344);
    auto bad=rd;
    bad.Format=DXGI_FORMAT_A8_UNORM;
    ID3D11Texture2D *wrong=(ID3D11Texture2D *)1;
    require(d3d->CreateTexture2D(&bad,nullptr,&wrong)==DXGI_ERROR_UNSUPPORTED && !wrong,345);
    bad=rd; bad.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    require(d3d->CreateTexture2D(&bad,nullptr,&wrong)==DXGI_ERROR_UNSUPPORTED && !wrong,346);
    ID3D11DeviceContext *context;
    d3d->GetImmediateContext(&context);
    IDXGISurface *surface;
    DXGI_MAPPED_RECT prohibited;
    require(stage->QueryInterface(__uuidof(IDXGISurface),(void **)&surface)==S_OK &&
        surface->Map(&prohibited,DXGI_MAP_WRITE)==DXGI_ERROR_UNSUPPORTED && !prohibited.pBits,347);
    surface->Release();
    D3D11_MAPPED_SUBRESOURCE map={(void *)1,1,1};
    require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==DXGI_ERROR_INVALID_CALL &&
        !map.pData && !map.RowPitch && !map.DepthPitch,348);
    require(context->Map(stage,1,D3D11_MAP_READ,0,&map)==E_INVALIDARG &&
        context->Map(stage,0,D3D11_MAP_WRITE,0,&map)==E_INVALIDARG &&
        context->Map(stage,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map)==DXGI_ERROR_UNSUPPORTED,349);

    auto desc=target_desc(); desc.Width=3;
    const UINT colors[6]={0xff123456,0xffed0000,0xff00ed00,0xff0000ed,0xffeded00,0xff00eded};
    const D3D11_SUBRESOURCE_DATA initial={colors,12,0};
    ID3D11Texture2D *source;
    require(d3d->CreateTexture2D(&desc,&initial,&source)==S_OK,350);
    require(context->Map(source,0,D3D11_MAP_READ,0,&map)==E_INVALIDARG,351);
    context->CopySubresourceRegion(stage,0,0,0,0,source,0,nullptr);
    require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==DXGI_ERROR_INVALID_CALL,352);
    context->CopyResource(stage,source);
    require(source->Release()==0,353);

    // No native address crosses to the browser/broker. One writable page
    // followed by a protected page must reject without a partial CPU copy.
    const HANDLE current=(HANDLE)(INT_PTR)-1;
    void *pages=nullptr;
    SIZE_T bytes=8192;
    require(!NtAllocateVirtualMemory(current,&pages,0,&bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE) && pages,354);
    auto *edge=(BYTE *)pages+4096-8;
    for (UINT i=0;i<8;++i) edge[i]=0x5a;
    void *second=(BYTE *)pages+4096;
    SIZE_T protectBytes=4096;
    ULONG protect;
    require(!NtProtectVirtualMemory(current,&second,&protectBytes,PAGE_READONLY,&protect),355);
    const struct {UINT command,resource,width,height,pitch,bytes;UINT64 address;} raw=
        {20,1,0,0,0,sizeof(colors),reinterpret_cast<UINT_PTR>(edge)};
    require(GuiRequest(nullptr,0xffff0101,2,&raw)==0xc0000005,356);
    for (UINT i=0;i<8;++i) require(edge[i]==0x5a,357);
    require(GuiRequest(nullptr,0xffff0101,3,&raw)==0xc00000bb,358);
    bytes=0;
    require(!NtFreeVirtualMemory(current,&pages,&bytes,MEM_RELEASE),370);
    if (mode==L')')
    {
        map={(void *)1,1,1};
        require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==DXGI_ERROR_DEVICE_REMOVED &&
            !map.pData && !map.RowPitch && !map.DepthPitch,359);
        require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==DXGI_ERROR_DEVICE_REMOVED &&
            !map.pData && d3d->GetDeviceRemovedReason()==DXGI_ERROR_DEVICE_REMOVED,360);
        _cputs("lost readback withheld\n");
        finish_readback(stage,context);
    }
    require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==S_OK &&
        map.pData && map.RowPitch==12 && map.DepthPitch==sizeof(colors),361);
    auto *pixels=(const UINT *)map.pData;
    for (UINT i=0;i<6;++i) require(pixels[i]==colors[i],362);
    D3D11_MAPPED_SUBRESOURCE again={(void *)1,1,1};
    require(context->Map(stage,0,D3D11_MAP_READ,0,&again)==DXGI_ERROR_INVALID_CALL && !again.pData,363);
    require(d3d->CreateTexture2D(&desc,nullptr,&source)==S_OK,364);
    ID3D11RenderTargetView *view;
    require(d3d->CreateRenderTargetView(source,nullptr,&view)==S_OK,365);
    const FLOAT cyan[4]={0,1,1,1};
    context->ClearRenderTargetView(view,cyan);
    context->CopyResource(stage,source); // mapped: must not submit
    for (UINT i=0;i<6;++i) require(pixels[i]==colors[i],366);
    context->Unmap(stage,0);
    context->Unmap(stage,0);
    context->CopyResource(stage,source);
    require(view->Release()==0 && source->Release()==0,367);
    require(context->Map(stage,0,D3D11_MAP_READ,0,&map)==S_OK && map.pData,368);
    pixels=(const UINT *)map.pData;
    for (UINT i=0;i<6;++i) require(pixels[i]==0xff00ffff,369);
    context->Unmap(stage,0);
    test_rgba_readback(context,stage);
    UINT scratch[7]={};
    auto stale=raw;
    stale.address=reinterpret_cast<UINT_PTR>(scratch);
    stale.bytes=sizeof(scratch);
    require(GuiRequest(nullptr,0xffff0101,2,&stale)==0xc0000008,371);
    require(stage->Release()==0,372);
    stale.bytes=sizeof(colors);
    require(GuiRequest(nullptr,0xffff0101,2,&stale)==0xc0000008,373);
    for (UINT i=0;i<7;++i) require(!scratch[i],374);
    _cputs("odd-pitch staging pixels verified\n");
    finish_readback(nullptr,context);
}
#endif

#ifdef EXECUTE_TEST_DXGI_HWND
static IDXGISwapChain *window_chain;
static ID3D11Texture2D *window_back;
#ifdef EXECUTE_TEST_D3D11_READBACK
static bool window_copy_readback;
static D3D11_TEXTURE2D_DESC window_staging_desc()
{
    auto desc=typed_desc();
    desc.Width=4;
    desc.Height=3;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    return desc;
}
static void verify_window_back_readback(ID3D11DeviceContext *context,bool green)
{
    const auto desc=window_staging_desc();
    ID3D11Texture2D *stage;
    require(d3d->CreateTexture2D(&desc,nullptr,&stage)==S_OK && stage,444);
    context->CopyResource(stage,window_back);
    D3D11_MAPPED_SUBRESOURCE data;
    require(context->Map(stage,0,D3D11_MAP_READ,0,&data)==S_OK &&
        data.pData && data.RowPitch==16 && data.DepthPitch==48,445);
    const auto *pixels=(const UINT *)data.pData;
    for (UINT i=0;i<12;++i) require(pixels[i]==(green ? 0xff00ff00u : 0xffff0000u),446);
    context->Unmap(stage,0);
    require(stage->Release()==0,447);
    _cputs("owned swapchain buffer staged and mapped\n");
}
#endif

static void clear_window_back(bool green)
{
    ID3D11DeviceContext *context;
    ID3D11RenderTargetView *view;
    require(d3d->CreateRenderTargetView(window_back,nullptr,&view)==S_OK,410);
    d3d->GetImmediateContext(&context);
    const FLOAT color[4]={green ? 0.0f : 1.0f,green ? 1.0f : 0.0f,0,1};
    context->ClearRenderTargetView(view,color);
#ifdef EXECUTE_TEST_D3D11_READBACK
    if (window_copy_readback) verify_window_back_readback(context,green);
#endif
    context->Release();
    require(view->Release()==0,411);
}
static void expect_present_count(UINT expected)
{
    UINT count=0xffffffffu;
    require(window_chain->GetLastPresentCount(&count)==S_OK && count==expected,412);
}
static void finish_swapchain(bool still_live)
{
    require(window_chain->Release()==0,413);
    window_chain=nullptr;
    D3D11_TEXTURE2D_DESC desc;
    window_back->GetDesc(&desc);
    require(desc.Width==4 && desc.Height==3 && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM,414);
    if (still_live) clear_window_back(true); // actual GPU resource survives final chain Release
    require(window_back->Release()==0,415);
    window_back=nullptr;
    PostQuitMessage(42);
}
static LRESULT CALLBACK swapchain_wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_PAINT)
    {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        HBRUSH blue=CreateSolidBrush(RGB(0,0,255));
        FillRect(dc,&paint.rcPaint,blue);
        DeleteObject(blue);
        EndPaint(hwnd,&paint);
        return 0;
    }
    if (msg==WM_KEYDOWN) switch(w)
    {
        case 'A': clear_window_back(false); _cputs("window staged red\n"); return 0;
        case 'B': require(window_chain->Present(0,0)==S_OK,416); expect_present_count(1);
                  _cputs("window present red\n"); return 0;
        case 'C': clear_window_back(true); _cputs("window staged green\n"); return 0;
        case 'D': require(window_chain->Present(0,0)==S_OK,417); expect_present_count(2);
                  _cputs("window present green\n"); return 0;
        case 'F': require(GuiRequest(hwnd,GUI_HIDE,0,nullptr),441);
                  require(window_chain->Present(0,0)==DXGI_STATUS_OCCLUDED,418); expect_present_count(2);
                  require(GuiRequest(hwnd,GUI_SHOW,0,nullptr),442);
                  _cputs("hidden present withheld\n"); return 0;
        case 'L': require(window_chain->Present(0,0)==DXGI_ERROR_DEVICE_REMOVED,419);
                  require(d3d->GetDeviceRemovedReason()==DXGI_ERROR_DEVICE_REMOVED,420);
                  expect_present_count(2); _cputs("lost frame withheld\n"); return 0;
        case 'X': {
            const bool live=d3d->GetDeviceRemovedReason()==S_OK;
            require(DestroyWindow(hwnd),421);
            require(window_chain->Present(0,0)==DXGI_ERROR_DEVICE_REMOVED,422);
            expect_present_count(2);
            _cputs(live ? "retired HWND independently rejected\n" : "lost swapchain released\n");
            finish_swapchain(live);
            return 0;
        }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

static void test_window_swapchain(WCHAR mode,IDXGIFactory1 *factory)
{
#ifdef EXECUTE_TEST_D3D11_READBACK
    window_copy_readback=mode==L';';
    if (mode==L'[')
    {
        const auto staging=window_staging_desc();
        ID3D11Texture2D *disabled=(ID3D11Texture2D *)1;
        require(d3d->CreateTexture2D(&staging,nullptr,&disabled)==DXGI_ERROR_UNSUPPORTED && !disabled,448);
    }
#endif
    WNDCLASSW wc={};
    wc.lpfnWndProc=swapchain_wndproc;
    wc.lpszClassName=L"ExecuteDxgiHwndSwapchain";
    require(RegisterClassW(&wc)!=0,423);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"DXGI browser swapchain",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,0,0,120,110,nullptr,nullptr,nullptr,nullptr);
    require(hwnd!=nullptr,424);
    const DXGI_SWAP_CHAIN_DESC desc={{4,3,{0,1},DXGI_FORMAT_B8G8R8A8_UNORM,
        DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED,DXGI_MODE_SCALING_UNSPECIFIED},
        {1,0},DXGI_USAGE_RENDER_TARGET_OUTPUT,1,hwnd,TRUE,DXGI_SWAP_EFFECT_SEQUENTIAL,0};
    auto candidate=desc;
    if (mode==L']')
    {
        window_chain=(IDXGISwapChain *)1;
        require(factory->CreateSwapChain(d3d,&candidate,&window_chain)==DXGI_ERROR_UNSUPPORTED && !window_chain,425);
        const UINT malformed[8]={5,1};
        require(GuiRequest(hwnd,0xffff0101,2,malformed)==0xc000000d,443);
        require(DestroyWindow(hwnd),426);
        factory->Release();
        require(d3d->Release()==1 && device->Release()==0,427);
        ExitProcess(42);
    }
    candidate.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    require(factory->CreateSwapChain(d3d,&candidate,&window_chain)==DXGI_ERROR_UNSUPPORTED && !window_chain,428);
    candidate=desc;
    candidate.OutputWindow=(HWND)(UINT_PTR)0x7fffffff;
    require(factory->CreateSwapChain(d3d,&candidate,&window_chain)==DXGI_ERROR_INVALID_CALL && !window_chain &&
        d3d->GetDeviceRemovedReason()==S_OK,429);
    Impostor foreign;
    candidate=desc;
    require(factory->CreateSwapChain(&foreign,&candidate,&window_chain)==DXGI_ERROR_INVALID_CALL && !window_chain,430);
    require(factory->CreateSwapChain(d3d,&candidate,&window_chain)==S_OK && window_chain,431);
    IDXGISwapChain *duplicate=(IDXGISwapChain *)1;
    require(factory->CreateSwapChain(d3d,&candidate,&duplicate)==DXGI_ERROR_INVALID_CALL && !duplicate,432);
    IDXGIFactory1 *back_factory;
    require(window_chain->GetParent(__uuidof(IDXGIFactory1),(void **)&back_factory)==S_OK && back_factory==factory,433);
    back_factory->Release();
    factory->Release();
    IDXGIDevice *owner;
    require(window_chain->GetDevice(__uuidof(IDXGIDevice),(void **)&owner)==S_OK && owner==device,434);
    owner->Release();
    IDXGISurface *dxgi;
    require(window_chain->GetBuffer(0,__uuidof(ID3D11Texture2D),(void **)&window_back)==S_OK &&
        window_chain->GetBuffer(0,__uuidof(IDXGISurface),(void **)&dxgi)==S_OK,435);
    same_identity(window_back,dxgi,true);
    dxgi->Release();
    dxgi=(IDXGISurface *)1;
    require(window_chain->GetBuffer(1,__uuidof(IDXGISurface),(void **)&dxgi)==DXGI_ERROR_INVALID_CALL && !dxgi,436);
    require(window_chain->GetDesc(&candidate)==S_OK && candidate.OutputWindow==hwnd &&
        candidate.BufferCount==1 && candidate.BufferDesc.Width==4,437);
    require(window_chain->ResizeBuffers(1,4,3,DXGI_FORMAT_B8G8R8A8_UNORM,0)==DXGI_ERROR_UNSUPPORTED &&
        window_chain->SetFullscreenState(TRUE,nullptr)==DXGI_ERROR_UNSUPPORTED &&
        window_chain->Present(1,0)==DXGI_ERROR_UNSUPPORTED && window_chain->Present(0,DXGI_PRESENT_TEST)==DXGI_ERROR_UNSUPPORTED &&
        window_chain->Present(0,0)==DXGI_ERROR_INVALID_CALL,438);
    expect_present_count(0);
    InvalidateRect(hwnd,nullptr,FALSE);
    _cputs("window ready\n");
    MSG msg;
    int result;
    while ((result=GetMessageW(&msg,nullptr,0,0))>0) DispatchMessageW(&msg);
    require(!result && msg.wParam==42 && !window_chain && !window_back,439);
    require(d3d->Release()==1 && device->Release()==0,440);
    ExitProcess(42);
}
#endif

extern "C" void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    const bool plain=mode==L'#';
#ifdef EXECUTE_TEST_DCOMP_ALPHA
    const UINT with_opaque[8]={7,1,1};
    const UINT bad_mode[8]={7,1,2};
    if (plain || mode==L'=')
    {
        require(GuiRequest(nullptr,0xffff0101,2,with_opaque)==0xc00000bb,454);
        if (!plain) ExitProcess(42);
    }
    else require(GuiRequest(nullptr,0xffff0101,2,bad_mode)==0xc000000d,455);
#endif
#ifdef EXECUTE_TEST_D3D11_RTV
    if (plain) {
        test_wire_scope(true);
        const UINT copy[8]={17,1,2};
        require(GuiRequest(nullptr,0xffff0101,2,copy)==0xc00000bb,321);
        const UINT region[8]={18,1,2,0,0,24};
        require(GuiRequest(nullptr,0xffff0101,2,region)==0xc00000bb,331);
    }
    copy_region=mode==L'@';
#endif
    require(ExecuteDxgiSetAdapter(123,456,1)==S_OK,60);
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    require(CreateDXGIFactory1(__uuidof(IDXGIFactory1),(void **)&factory)==S_OK &&
            factory->EnumAdapters1(0,&adapter)==S_OK,61);
#ifdef EXECUTE_TEST_D3D11_COM
    if (plain) {
        ID3D11Device *disabled=(ID3D11Device *)1;
        require(ExecuteDxgiCreateD3D11FixtureDevice(adapter,&disabled)==DXGI_ERROR_UNSUPPORTED && !disabled,62);
        ExitProcess(42);
    }
    if (mode==L'&') {
        require(ExecuteDxgiCreateDevice(adapter,&device)==S_OK && device,63);
        ID3D11Device *forbidden=(ID3D11Device *)1;
        require(device->QueryInterface(__uuidof(ID3D11Device),(void **)&forbidden)==E_NOINTERFACE && !forbidden,112);
        require(device->Release()==0,148);
        adapter->Release();
        factory->Release();
        ExitProcess(42);
    }
    create_com_device(adapter);
#else
    HRESULT hr=ExecuteDxgiCreateDevice(adapter,&device);
    if(plain) { require(hr==DXGI_ERROR_UNSUPPORTED && !device,62); ExitProcess(42); }
    require(hr==S_OK && device,63);
#endif
#ifdef EXECUTE_TEST_DXGI_HWND
    if (mode==L'[' || mode==L']' || mode==L';')
    {
        adapter->Release();
        test_window_swapchain(mode,factory);
    }
#endif
    factory->Release();
    adapter->Release();
#ifdef EXECUTE_TEST_D3D11_READBACK
    if (mode==L'(' || mode==L')' || mode==L'{') test_readback(mode);
#endif
#ifdef EXECUTE_TEST_D3D11_TEXTURE
#ifdef EXECUTE_TEST_D3D11_COM
#ifdef EXECUTE_TEST_D3D11_DRAW
    if (mode==L'>') {
        ID3D11DeviceContext *ctx;
        d3d->GetImmediateContext(&ctx);
        ctx->Draw(3,0); // no viewport, no vertex/shader/attachment binds
        ExitProcess(304);
    }
#endif
    if (mode==L'!') {
        require(d3d->GetFeatureLevel()==D3D_FEATURE_LEVEL_10_0,140);
        ExitProcess(42);
    }
    if (mode==L'~') {
        D3D11_TEXTURE2D_DESC desc=typed_desc();
        ID3D11Texture2D *texture=nullptr;
        require(d3d->CreateTexture2D(&desc,nullptr,&texture)==S_OK && texture,141);
        ID3D11DeviceContext *context=nullptr;
        d3d->GetImmediateContext(&context);
        BYTE rows[17]={};
        context->UpdateSubresource(texture,0,nullptr,rows,7,0);
        ExitProcess(142);
    }
    if (mode==L'%') {
        const DXGI_SURFACE_DESC desc={2,2,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0}};
        IDXGISurface *plain_surface=nullptr;
        require(device->CreateSurface(&desc,1,DXGI_CPU_ACCESS_DYNAMIC,nullptr,&plain_surface)==S_OK &&
            plain_surface,146);
        ID3D11DeviceContext *context=nullptr;
        d3d->GetImmediateContext(&context);
        BYTE rows[17]={};
        context->UpdateSubresource(reinterpret_cast<ID3D11Resource *>(plain_surface),0,nullptr,rows,9,0);
        ExitProcess(147);
    }
#ifdef EXECUTE_TEST_D3D11_RTV
    if (mode==L':') {
        auto desc=target_desc();
        ID3D11Texture2D *texture;
        ID3D11RenderTargetView *view;
        require(d3d->CreateTexture2D(&desc,nullptr,&texture)==S_OK &&
            d3d->CreateRenderTargetView(texture,nullptr,&view)==S_OK,167);
        ID3D11DeviceContext *context;
        d3d->GetImmediateContext(&context);
        union {UINT raw;FLOAT value;} nan={0x7fc00000};
        const FLOAT invalid[4]={nan.value,0,0,1};
        context->ClearRenderTargetView(view,invalid);
        ExitProcess(168);
    }
    if (mode==L'^') {
        test_wire_scope(false);
        require(d3d->Release()==1 && device->Release()==0,169);
        ExitProcess(42);
    }
#endif
    com_constructor();
#ifdef EXECUTE_TEST_D3D11_RTV
    test_views();
#endif
#ifdef EXECUTE_TEST_D3D11_VERTEX
    test_vertex_buffer();
#endif
#ifdef EXECUTE_TEST_D3D11_SHADER
    // Auxiliary negative-mode processes never reach completion windows.
    test_shaders();
#endif
#else
    typed_constructor();
#endif
#endif

    Impostor proxy;
    IDCompositionDesktopDevice *wrong=(IDCompositionDesktopDevice *)1;
    require(DCompositionCreateDevice3(&proxy,__uuidof(IDCompositionDesktopDevice),(void **)&wrong)==E_NOTIMPL &&
            !wrong,64);
#ifdef EXECUTE_TEST_D3D11_COM
    IUnknown *renderer=d3d;
#else
    IUnknown *renderer=device;
#endif
    require(DCompositionCreateDevice3(renderer,__uuidof(IDCompositionDesktopDevice),(void **)&scene)==S_OK &&
            scene,65);
    IDCompositionDesktopDevice *foreign;
    require(DCompositionCreateDevice3(device,__uuidof(IDCompositionDesktopDevice),(void **)&foreign)==S_OK,66);
    require(scene->CreateSurface(2,2,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,&surface)==S_OK,67);
#ifdef EXECUTE_TEST_DCOMP_ALPHA
    IDCompositionSurface *straight=(IDCompositionSurface *)1;
    require(scene->CreateSurface(2,2,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_STRAIGHT,&straight)
        ==E_NOTIMPL && !straight,452);
#endif
    IDCompositionVisual2 *other;
    require(foreign->CreateVisual(&other)==S_OK && other->SetContent(surface)==E_INVALIDARG,68);
    other->Release();
    foreign->Release();
    const RECT dirty={0,0,1,1};
    IDXGISurface *not_yet;
    POINT offset;
    require(surface->BeginDraw(&dirty,__uuidof(IDXGISurface),(void **)&not_yet,&offset)==E_NOTIMPL &&
            !not_yet,69);
#ifndef EXECUTE_TEST_D3D11_COM
    ID3D11Texture2D *not_d3d11;
    require(surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),(void **)&not_d3d11,&offset)==E_NOINTERFACE &&
            !not_d3d11,70);
#endif
    require(scene->CreateVisual(&visual)==S_OK && visual->SetContent(surface)==S_OK &&
            visual->SetOffsetX(4)==S_OK && visual->SetOffsetY(3)==S_OK,71);
    WNDCLASSW wc={};
    wc.lpfnWndProc=wndproc;
    wc.lpszClassName=L"ExecuteDCompWebGpuProbe";
    require(RegisterClassW(&wc)!=0,72);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"DComp WebGPU surface",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        0,0,120,110,nullptr,nullptr,nullptr,nullptr);
    IDCompositionTarget *target;
    require(hwnd && scene->CreateTargetForHwnd(hwnd,TRUE,&target)==S_OK && target->SetRoot(visual)==S_OK &&
            scene->Commit()==S_OK,73);
    InvalidateRect(hwnd,nullptr,FALSE);
    _cputs("ready\n");
    MSG msg;
    int status;
    while ((status=GetMessageW(&msg,nullptr,0,0))>0) DispatchMessageW(&msg);
    target->Release();
    visual->Release();
    require(scene->Release()==0,74);
#ifdef EXECUTE_TEST_D3D11_VERTEX
    require(!vertex_resource,207);
#endif
#ifdef EXECUTE_TEST_D3D11_COM
#ifdef EXECUTE_TEST_D3D11_SHADER
#ifdef EXECUTE_TEST_D3D11_BINDINGS
    require(!shader_a && !shader_b && !shader_ps && !shader_layout,265);
#else
    require(!shader_a && shader_b->Release()==0 && shader_ps->Release()==0 && shader_layout->Release()==0,231);
#endif
#endif
    ID3D11DeviceContext *one=nullptr;
    d3d->GetImmediateContext(&one);
    require(d3d->Release()==2 && device->Release()==1,143);
    ID3D11Device *still_live=nullptr;
    one->GetDevice(&still_live);
    require(still_live==d3d && still_live->Release()==1,144);
    require(one->Release()==0,145); // last context reference retires the device
#else
    require(device->Release()==0,74);
#endif
    ExitProcess(status<0 ? 75 : (UINT)msg.wParam);
}
