#include <windows.h>
#include <dcomp.h>
#include <dxgi.h>
#include <d3d11.h>

extern "C" {
__declspec(dllimport) HRESULT ExecuteDxgiSetAdapter(DWORD,LONG,UINT);
__declspec(dllimport) HRESULT ExecuteDxgiCreateDevice(IDXGIAdapter1 *,IDXGIDevice **);
__declspec(dllimport) int _cputs(const char *);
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
    bad=desc; bad.BindFlags=D3D11_BIND_RENDER_TARGET;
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

static void stage(UINT bgra)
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
    BYTE rows[17];
    tiled_rows(rows,bgra);
    context->UpdateSubresource(texture,0,nullptr,rows,9,0);
    require(surface->EndDraw()==S_OK && surface->EndDraw()==(HRESULT)0x88980802,85);
    tiled_rows(rows,0xffffff00);
    context->UpdateSubresource(texture,0,nullptr,rows,9,0);
    texture->Release();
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
        case 'A': stage(0xffff0000); _cputs("red staged\n"); return 0;
        case 'B': require(scene->Commit()==S_OK,86); _cputs("red commit\n"); return 0;
        case 'C': stage(0xff00ff00); _cputs("green staged\n"); return 0;
        case 'D': require(surface->Release()==1,87); surface=nullptr;
                  require(scene->Commit()==S_OK,88); _cputs("green commit\n"); return 0;
        case 'L': require(scene->Commit()==E_FAIL,89); _cputs("lost commit refused\n"); return 0;
        case 'X': require(visual->SetContent(nullptr)==S_OK,90); _cputs("released\n"); return 0;
        case 'F': require(scene->Commit()==S_OK,91); _cputs("cleared\n"); return 0;
        case 'Q': PostQuitMessage(42); return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

extern "C" void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    const bool plain=mode==L'#';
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
    factory->Release();
    adapter->Release();
#ifdef EXECUTE_TEST_D3D11_TEXTURE
#ifdef EXECUTE_TEST_D3D11_COM
    if (mode==L'!') { (void)d3d->GetFeatureLevel(); ExitProcess(140); }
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
    com_constructor();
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
#ifdef EXECUTE_TEST_D3D11_COM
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
