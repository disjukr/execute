#include <windows.h>
#include <d2d1_1.h>
#include <d3d11_4.h>

extern "C" __declspec(dllimport) int _cputs(const char *);

static void require(bool condition, UINT status)
{
    if (!condition) ExitProcess(status);
}

static void check(HRESULT status, UINT missing)
{
    if (FAILED(status)) ExitProcess(status);
    require(status==S_OK,missing);
}

static IUnknown *identity(IUnknown *object)
{
    IUnknown *result=nullptr;
    require(object,98);
    check(object->QueryInterface(__uuidof(IUnknown),(void **)&result),99);
    return result;
}

static constexpr D2D1_RECT_F rectangle={1,1,3,3};

static void create_geometry(ID2D1Factory1 **factory,ID2D1RectangleGeometry **geometry)
{
    HMODULE d2d=LoadLibraryW(L"d2d1.dll");
    require(d2d,101);
    using Factory=HRESULT (WINAPI *)(D2D1_FACTORY_TYPE,REFIID,const D2D1_FACTORY_OPTIONS *,void **);
    const auto create_factory=reinterpret_cast<Factory>(GetProcAddress(d2d,"D2D1CreateFactory"));
    require(create_factory,102);
    check(create_factory(D2D1_FACTORY_TYPE_MULTI_THREADED,__uuidof(ID2D1Factory1),nullptr,(void **)factory),103);
    require(*factory,104);
    check((*factory)->CreateRectangleGeometry(&rectangle,geometry),105);
    FLOAT area=0;
    check((*geometry)->ComputeArea(nullptr,0.25f,&area),106);
    require(area==4,107);
    const D2D1_MATRIX_3X2_F transform={0,3,2,0,101,53};
    check((*geometry)->ComputeArea(&transform,0.25f,&area),138);
    require(area==24,139);
    _cputs("Direct2D factory and geometry\n");
}

extern "C" void start_geometry(void)
{
    ID2D1Factory1 *factory=nullptr;
    ID2D1RectangleGeometry *geometry=nullptr;
    create_geometry(&factory,&geometry);
    geometry->Release();
    factory->Release();
    ExitProcess(42);
}

extern "C" void start_lines(void)
{
    ID2D1Factory1 *factory=nullptr;
    ID2D1RectangleGeometry *geometry=nullptr;
    create_geometry(&factory,&geometry);
    geometry->Release();
    HDC dc=CreateCompatibleDC(nullptr);
    require(dc,140);
    BITMAPINFO info={};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=16;
    info.bmiHeader.biHeight=-6;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    void *bits;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    require(bitmap && bits,141);
    HGDIOBJ old=SelectObject(dc,bitmap);
    require(old,142);
    D2D1_RENDER_TARGET_PROPERTIES props={};
    props.pixelFormat={DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE};
    props.dpiX=props.dpiY=96;
    ID2D1DCRenderTarget *target=nullptr;
    check(factory->CreateDCRenderTarget(&props,&target),143);
    const RECT rect={0,0,16,6};
    check(target->BindDC(dc,&rect),144);
    const D2D1_COLOR_F black={0,0,0,1}, red={1,0,0,1};
    ID2D1SolidColorBrush *brush=nullptr;
    check(target->CreateSolidColorBrush(&red,nullptr,&brush),145);

    const FLOAT pattern[]={2,2};
    D2D1_STROKE_STYLE_PROPERTIES stroke={};
    stroke.dashStyle=D2D1_DASH_STYLE_CUSTOM;
    stroke.miterLimit=10;
    ID2D1StrokeStyle *dash=nullptr,*offset=nullptr;
    auto base=static_cast<ID2D1Factory *>(factory);
    check(base->CreateStrokeStyle(&stroke,pattern,2,&dash),146);
    stroke.dashOffset=1;
    check(base->CreateStrokeStyle(&stroke,pattern,2,&offset),147);
    ID2D1PathGeometry *path=nullptr;
    check(base->CreatePathGeometry(&path),148);
    ID2D1GeometrySink *sink=nullptr;
    check(path->Open(&sink),149);
    sink->BeginFigure({0,4.5f},D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine({5,4.5f});
    sink->AddLine({16,4.5f});
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    check(sink->Close(),150);
    sink->Release();

    target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    target->BeginDraw();
    target->Clear(&black);
    target->DrawLine({0,.5f},{16,.5f},brush,1,dash);
    target->DrawLine({0,1.5f},{16,1.5f},brush,1,offset);
    target->DrawLine({0,3},{16,3},brush,2,dash);
    target->DrawGeometry(path,brush,1,dash);
    target->DrawLine({14,5.5f},{2,5.5f},brush,1,nullptr);
    check(target->EndDraw(nullptr,nullptr),151);
    for (UINT y=0;y<6;y++) for (UINT x=0;x<16;x++) {
        const bool ink=y==5 ? x>=2 && x<14 : y==2 || y==3 ? x%8<4 : (x+(y==1))%4<2;
        require(GetPixel(dc,x,y)==(ink ? RGB(255,0,0) : 0),152+y);
    }
    brush->Release();
    path->Release();
    offset->Release();
    dash->Release();
    target->Release();
    factory->Release();
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    _cputs("Direct2D solid and custom dashed strokes\n");
    ExitProcess(42);
}

extern "C" void start(void)
{
    ID2D1Factory1 *factory=nullptr;
    ID2D1RectangleGeometry *geometry=nullptr;
    create_geometry(&factory,&geometry);
    HMODULE d3d=LoadLibraryW(L"d3d11.dll");
    require(d3d,108);
    const auto create_device=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3d,"D3D11CreateDevice"));
    require(create_device,109);
    ID3D11Device *device=nullptr;
    check(create_device(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                        nullptr,0,D3D11_SDK_VERSION,&device,nullptr,nullptr),110);
    require(device,111);
    ID3D11Multithread *multithread=nullptr;
    check(device->QueryInterface(__uuidof(ID3D11Multithread),(void **)&multithread),112);
    const BOOL previous=multithread->SetMultithreadProtected(TRUE);
    require(multithread->GetMultithreadProtected(),113);
    IDXGIDevice *dxgi=nullptr;
    check(device->QueryInterface(__uuidof(IDXGIDevice),(void **)&dxgi),114);
    IUnknown *d3d_identity=identity(device), *dxgi_identity=identity(dxgi);
    require(d3d_identity==dxgi_identity,115);
    d3d_identity->Release();
    dxgi_identity->Release();
    _cputs("WARP device and shared DXGI identity\n");

    ID2D1Device *d2d_device=nullptr;
    check(factory->CreateDevice(dxgi,&d2d_device),116);
    ID2D1DeviceContext *context=nullptr;
    check(d2d_device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context),117);
    ID2D1Device *context_owner=nullptr;
    context->GetDevice(&context_owner);
    IUnknown *owner_identity=identity(context_owner), *d2d_identity=identity(d2d_device);
    require(owner_identity==d2d_identity,118);
    owner_identity->Release();
    d2d_identity->Release();
    context_owner->Release();
    _cputs("Direct2D device and context\n");

    D3D11_TEXTURE2D_DESC desc={};
    desc.Width=desc.Height=4;
    desc.MipLevels=desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count=1;
    desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D *texture=nullptr;
    check(device->CreateTexture2D(&desc,nullptr,&texture),119);
    IDXGISurface *surface=nullptr;
    check(texture->QueryInterface(__uuidof(IDXGISurface),(void **)&surface),120);
    D2D1_BITMAP_PROPERTIES1 bitmap_desc={};
    bitmap_desc.pixelFormat={desc.Format,D2D1_ALPHA_MODE_PREMULTIPLIED};
    bitmap_desc.dpiX=bitmap_desc.dpiY=96;
    bitmap_desc.bitmapOptions=D2D1_BITMAP_OPTIONS_TARGET;
    ID2D1Bitmap1 *bitmap=nullptr;
    check(context->CreateBitmapFromDxgiSurface(surface,&bitmap_desc,&bitmap),121);
    const D2D1_COLOR_F blue={0,0,1,1}, red={1,0,0,1};
    ID2D1SolidColorBrush *brush=nullptr;
    check(context->CreateSolidColorBrush(&red,nullptr,&brush),122);
    context->SetTarget(bitmap);
    context->SetDpi(96,96);
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    context->BeginDraw();
    context->Clear(&blue);
    context->FillGeometry(geometry,brush);
    check(context->EndDraw(nullptr,nullptr),123);
    context->SetTarget(nullptr);

    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging=nullptr;
    check(device->CreateTexture2D(&desc,nullptr,&staging),124);
    ID3D11DeviceContext *immediate=nullptr;
    device->GetImmediateContext(&immediate);
    require(immediate,125);
    immediate->CopyResource(staging,texture);
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(immediate->Map(staging,0,D3D11_MAP_READ,0,&mapped),126);
    require(mapped.pData && mapped.RowPitch>=4*sizeof(UINT32),127);
    for (UINT y=0;y<4;++y) {
        const auto row=(const UINT32 *)((const BYTE *)mapped.pData+y*mapped.RowPitch);
        for (UINT x=0;x<4;++x) {
            const UINT32 expected=x>=1 && x<3 && y>=1 && y<3 ? 0xffff0000 : 0xff0000ff;
            require(row[x]==expected,128);
        }
    }
    immediate->Unmap(staging,0);
    immediate->Release();
    staging->Release();
    brush->Release();
    bitmap->Release();
    surface->Release();
    texture->Release();
    context->Release();
    d2d_device->Release();
    dxgi->Release();
    multithread->SetMultithreadProtected(previous);
    multithread->Release();
    device->Release();
    geometry->Release();
    factory->Release();
    _cputs("Direct2D draw and DXGI texture readback\n");
    ExitProcess(42);
}
