#include <windows.h>
#include <dcomp.h>
#include <d3d11.h>

#include "resource-device.h"

extern "C" {
__declspec(dllimport) HRESULT ExecuteTestGetResource(IDXGISurface *,software_resource_texture **);
__declspec(dllimport) HRESULT ExecuteTestCreateSoftwareDevice(IDXGIDevice **);
__declspec(dllimport) int _cputs(const char *);
}

static IDCompositionDesktopDevice *scene;
static IDCompositionSurface *surface;
static IDCompositionVisual2 *visual;
static IDXGISurface *held_update;

static void require(bool check,UINT code) { if (!check) ExitProcess(code); }
static void color_bytes(BYTE *bytes,unsigned pixels,UINT color)
{
    for (unsigned i=0;i<pixels;++i)
        for (unsigned k=0;k<4;++k) bytes[i*4+k]=(BYTE)(color>>(k*8));
}
static software_resource_context *get_context(IDXGISurface *surface,software_resource_texture **texture,
                                               software_resource_device **device)
{
    software_resource_context *context;
    require(ExecuteTestGetResource(surface,texture)==S_OK &&
            (*texture)->lpVtbl->GetDevice(*texture,device)==S_OK &&
            (*device)->lpVtbl->GetImmediateContext(*device,&context)==S_OK,35);
    return context;
}
static void upload_full(IDXGISurface *surface,const void *pixels,SIZE_T count,UINT pitch,bool readback)
{
    software_resource_texture *texture;
    software_resource_device *device;
    software_resource_context *context=get_context(surface,&texture,&device);
    const D3D11_SUBRESOURCE_DATA upload={pixels,pitch,0};
    require(context->lpVtbl->UpdateSubresource(context,texture,nullptr,&upload,count)==S_OK,36);
    if (readback) {
        D3D11_TEXTURE2D_DESC desc;
        require(texture->lpVtbl->GetDesc(texture,&desc)==S_OK && desc.Width==7 && desc.Height==5,37);
        desc.Usage=D3D11_USAGE_STAGING;
        desc.BindFlags=0;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        software_resource_texture *staging;
        require(device->lpVtbl->CreateTexture2D(device,&desc,nullptr,0,&staging)==S_OK,38);
        require(context->lpVtbl->CopyTextureRegion(context,staging,0,0,texture,nullptr)==S_OK,39);
        BYTE output[5][40];
        output[0][28]=0xa5;
        require(context->lpVtbl->Readback(context,staging,output,sizeof(output),40)==S_OK &&
                output[0][2]==255 && output[0][3]==255 && output[0][17]==128 && output[0][19]==128 &&
                output[4][17]==128 && output[0][28]==0xa5,40);
        staging->lpVtbl->Release(staging);
    }
    context->lpVtbl->Release(context);
    device->lpVtbl->Release(device);
    texture->lpVtbl->Release(texture);
}
static void begin_full()
{
    POINT p;
    require(surface->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&held_update,&p)==S_OK && !p.x && !p.y,12);
    IDXGISurface *reject=(IDXGISurface *)1;
    require(surface->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&reject,&p)==(HRESULT)0x88980801 && !reject,13);
    IDCompositionSurface *contender;
    require(scene->CreateSurface(1,1,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_IGNORE,&contender)==S_OK,31);
    require(contender->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&reject,&p)==
            (HRESULT)0x88980801 && !reject && contender->Release()==0,32);
    BYTE pixels[5][32];
    for (unsigned row=0;row<5;++row) {
        color_bytes(pixels[row],4,0xffff0000u);
        color_bytes(pixels[row]+16,3,0x80008000u);
    }
    upload_full(held_update,pixels,sizeof(pixels),32,true);
    require(scene->Commit()==S_OK,15); // An open draw is not yet visible.
    _cputs("open\n");
}
static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        HBRUSH blue=CreateSolidBrush(RGB(0,0,255));
        FillRect(dc,&paint.rcPaint,blue);
        DeleteObject(blue);
        EndPaint(hwnd,&paint);
        return 0;
    }
    if (msg==WM_KEYDOWN) switch (w) {
        case 'K': begin_full(); return 0;
        case 'E': {
            require(surface->EndDraw()==S_OK && surface->EndDraw()==(HRESULT)0x88980802,16);
            BYTE afterward[140];
            color_bytes(afterward,35,0xff00ffffu);
            upload_full(held_update,afterward,sizeof(afterward),28,false);
            held_update->Release();
            held_update=nullptr;
            _cputs("ended\n");
            return 0;
        }
        case 'C': require(scene->Commit()==S_OK,18); _cputs("first\n"); return 0;
        case 'P': {
            const RECT rect={1,1,3,3};
            IDXGISurface *updates;
            POINT offset;
            require(surface->BeginDraw(&rect,__uuidof(IDXGISurface),(void **)&updates,&offset)==S_OK,19);
            DXGI_SURFACE_DESC desc;
            require(updates->GetDesc(&desc)==S_OK && desc.Width==2 && desc.Height==2 && !offset.x && !offset.y,20);
            software_resource_texture *texture,*scratch;
            software_resource_device *owner;
            software_resource_context *context=get_context(updates,&texture,&owner);
            D3D11_TEXTURE2D_DESC typed_desc;
            require(texture->lpVtbl->GetDesc(texture,&typed_desc)==S_OK &&
                    typed_desc.Width==2 && typed_desc.Height==2 &&
                    typed_desc.BindFlags==D3D11_BIND_RENDER_TARGET &&
                    owner->lpVtbl->CreateTexture2D(owner,&typed_desc,nullptr,0,&scratch)==S_OK,21);
            updates->Release();
            const FLOAT yellow[4]={1.5f,1.0f,-0.25f,1.0f};
            require(owner->lpVtbl->ClearRenderTarget(owner,scratch,yellow)==S_OK &&
                    context->lpVtbl->CopyTextureRegion(context,texture,0,0,scratch,nullptr)==S_OK,34);
            scratch->lpVtbl->Release(scratch);
            context->lpVtbl->Release(context);
            texture->lpVtbl->Release(texture);
            owner->lpVtbl->Release(owner);
            require(surface->EndDraw()==S_OK && visual->SetOffsetX(6)==S_OK,22);
            _cputs("staged\n");
            return 0;
        }
        case 'D': require(scene->Commit()==S_OK,23); _cputs("dirty\n"); return 0;
        case 'R':
            require(surface->Release()==1,24); // SetContent owns the remaining surface reference.
            surface=nullptr;
            require(visual->SetContent(nullptr)==S_OK,25);
            _cputs("released\n");
            return 0;
        case 'X': require(scene->Commit()==S_OK,26); _cputs("removed\n"); return 0;
        case 'Q': PostQuitMessage(42); return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

extern "C" void start(void)
{
    IDXGIDevice *dxgi;
    IUnknown *identity;
    require(ExecuteTestCreateSoftwareDevice(&dxgi)==S_OK &&
            dxgi->QueryInterface(__uuidof(IUnknown),(void **)&identity)==S_OK,1);
    require(DCompositionCreateDevice3(identity,__uuidof(IDCompositionDesktopDevice),(void **)&scene)==S_OK,2);
    IDCompositionDesktopDevice *foreign;
    require(DCompositionCreateDevice3(dxgi,__uuidof(IDCompositionDesktopDevice),(void **)&foreign)==S_OK,3);
    require(scene->CreateSurface(7,5,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,&surface)==S_OK,4);
    IDCompositionVisual2 *foreign_visual;
    require(foreign->CreateVisual(&foreign_visual)==S_OK && foreign_visual->SetContent(surface)==E_INVALIDARG,5);
    foreign_visual->Release();
    foreign->Release();
    const RECT bad_initial={1,0,7,5};
    IDXGISurface *update=(IDXGISurface *)1;
    POINT at;
    require(surface->BeginDraw(&bad_initial,__uuidof(IDXGISurface),(void **)&update,&at)==E_INVALIDARG &&
            !update,6);
    require(surface->BeginDraw(nullptr,__uuidof(ID3D11Device),(void **)&update,&at)==E_NOINTERFACE &&
            !update,7);
    require(surface->BeginDraw(nullptr,__uuidof(IDXGISurface),(void **)&update,&at)==S_OK,8);
    IUnknown *on_resource;
    require(update->GetDevice(__uuidof(IUnknown),(void **)&on_resource)==S_OK && on_resource==identity,9);
    on_resource->Release();
    update->Release();
    require(surface->EndDraw()==S_OK,10);
    identity->Release();
    require(dxgi->Release()==1,11); // DComp owns the renderer after client release.
    WNDCLASSW wc={0};
    wc.lpfnWndProc=wndproc;
    wc.lpszClassName=L"ExecuteSoftwareDCompProbe";
    require(RegisterClassW(&wc)!=0,27);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Software DComp",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        0,0,120,110,nullptr,nullptr,nullptr,nullptr);
    IDCompositionTarget *target;
    require(hwnd && scene->CreateTargetForHwnd(hwnd,TRUE,&target)==S_OK,28);
    require(scene->CreateVisual(&visual)==S_OK && visual->SetContent(surface)==S_OK &&
            visual->SetOffsetX(4)==S_OK && visual->SetOffsetY(3)==S_OK &&
            target->SetRoot(visual)==S_OK && scene->Commit()==S_OK,29);
    InvalidateRect(hwnd,nullptr,FALSE);
    _cputs("ready\n");
    MSG msg;
    int status;
    while ((status=GetMessageW(&msg,nullptr,0,0))>0) DispatchMessageW(&msg);
    target->Release();
    visual->Release();
    require(scene->Release()==0,33);
    ExitProcess(status<0 ? 30 : (UINT)msg.wParam);
}
