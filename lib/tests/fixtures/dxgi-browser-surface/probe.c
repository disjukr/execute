#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <dxgi.h>
#include <d3d11.h>
#include <initguid.h>

__declspec(dllimport) HRESULT WINAPI ExecuteDxgiSetAdapter(DWORD low,LONG high,UINT kind);
__declspec(dllimport) HRESULT WINAPI ExecuteDxgiCreateDevice(IDXGIAdapter1 *,IDXGIDevice **);
__declspec(dllimport) HRESULT WINAPI ExecuteDxgiPresentSurface(IDXGISurface *);
static void require(BOOL ok,UINT code) { if (!ok) ExitProcess(code); }
void *memcpy(void *dst,const void *src,size_t n)
{
    for(size_t i=0;i<n;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}

static LRESULT (WINAPI *window_default)(HWND,UINT,WPARAM,LPARAM);
static LRESULT CALLBACK composition_window(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    return window_default(hwnd,msg,wparam,lparam);
}
static void open_target(void)
{
    const HMODULE user=LoadLibraryW(L"user32.dll");
    require(user!=NULL,161);
    __typeof__(&RegisterClassW) register_class=(void *)GetProcAddress(user,"RegisterClassW");
    __typeof__(&CreateWindowExW) create_window=(void *)GetProcAddress(user,"CreateWindowExW");
    window_default=(void *)GetProcAddress(user,"DefWindowProcW");
    require(register_class && create_window && window_default,162);
    WNDCLASSW wc={.lpfnWndProc=composition_window,.lpszClassName=L"ExecuteSnapshotGuestHWND"};
    require(register_class(&wc)!=0,163);
    require(create_window(0,wc.lpszClassName,L"Opt-in DXGI snapshot",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                          0,0,150,110,NULL,NULL,NULL,NULL)!=NULL,164);
}

void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    const BOOL disabled=mode==L'#';
    require(ExecuteDxgiSetAdapter(123,456,1)==S_OK,140);
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    require(CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory)==S_OK &&
            IDXGIFactory1_EnumAdapters1(factory,0,&adapter)==S_OK,141);
    IDXGIDevice *device=(IDXGIDevice *)1;
    HRESULT creation=ExecuteDxgiCreateDevice(adapter,&device);
    if (disabled)
    {
        require(creation==DXGI_ERROR_UNSUPPORTED && !device,142);
        IDXGIAdapter1_Release(adapter);
        IDXGIFactory1_Release(factory);
        ExitProcess(42);
    }
    require(creation==S_OK && device,143);
    if(mode==L'@') open_target();
    IDXGIDevice *second=(IDXGIDevice *)1;
    require(ExecuteDxgiCreateDevice(adapter,&second)==DXGI_ERROR_INVALID_CALL && !second,144);
    ID3D11Device *fake=(ID3D11Device *)1;
    require(IDXGIDevice_QueryInterface(device,&IID_ID3D11Device,(void **)&fake)==E_NOINTERFACE && !fake,145);
    IDXGIAdapter *actual;
    IUnknown *identity;
    require(IDXGIDevice_GetAdapter(device,&actual)==S_OK && (void *)actual==(void *)adapter &&
            IDXGIDevice_QueryInterface(device,&IID_IUnknown,(void **)&identity)==S_OK &&
            (void *)identity==(void *)device,146);
    IDXGIAdapter_Release(actual);
    IUnknown_Release(identity);
    DXGI_SURFACE_DESC desc={2,2,DXGI_FORMAT_B8G8R8A8_UNORM,{2,0}};
    IDXGISurface *surface=(IDXGISurface *)1;
    require(IDXGIDevice_CreateSurface(device,&desc,1,DXGI_CPU_ACCESS_DYNAMIC,NULL,&surface)==DXGI_ERROR_UNSUPPORTED &&
            !surface,147);
    desc.SampleDesc.Count=1;
    require(IDXGIDevice_CreateSurface(device,&desc,1,DXGI_USAGE_RENDER_TARGET_OUTPUT,NULL,&surface)==DXGI_ERROR_UNSUPPORTED &&
            !surface,148);
    require(IDXGIDevice_CreateSurface(device,&desc,1,DXGI_CPU_ACCESS_DYNAMIC,NULL,&surface)==S_OK && surface,149);
    DXGI_SURFACE_DESC actual_desc;
    require(IDXGISurface_GetDesc(surface,&actual_desc)==S_OK && actual_desc.Width==2 && actual_desc.Height==2 &&
            actual_desc.Format==desc.Format && actual_desc.SampleDesc.Count==1,150);
    require(IDXGISurface_GetDevice(surface,&IID_IUnknown,(void **)&identity)==S_OK &&
            (void *)identity==(void *)device,151);
    IUnknown_Release(identity);
    require(IDXGIDevice_Release(device)==1,152); /* Only the surface keeps the device attached. */
    require(ExecuteDxgiPresentSurface(surface)==DXGI_ERROR_INVALID_CALL,153);
    require(IDXGISurface_Unmap(surface)==DXGI_ERROR_INVALID_CALL,154);
    DXGI_MAPPED_RECT map;
    require(IDXGISurface_Map(surface,&map,DXGI_MAP_READ)==DXGI_ERROR_UNSUPPORTED && !map.pBits,155);
    require(IDXGISurface_Map(surface,&map,DXGI_MAP_WRITE|DXGI_MAP_DISCARD)==S_OK && map.Pitch==64 && map.pBits,156);
    DXGI_MAPPED_RECT denied;
    require(IDXGISurface_Map(surface,&denied,DXGI_MAP_WRITE)==DXGI_ERROR_INVALID_CALL && !denied.pBits &&
            ExecuteDxgiPresentSurface(surface)==DXGI_ERROR_INVALID_CALL,157);
    const UINT32 colors[]={0xff765432,0xffe8202a,0xff326bdc,0xffce27bb};
    memcpy(map.pBits,colors,8);
    memcpy(map.pBits+map.Pitch,colors+2,8);
    require(IDXGISurface_Unmap(surface)==S_OK && ExecuteDxgiPresentSurface(surface)==S_OK,158);
    IDXGIResource *not_resource=(IDXGIResource *)1;
    require(IDXGISurface_QueryInterface(surface,&IID_IDXGIResource,(void **)&not_resource)==E_NOINTERFACE &&
            !not_resource,159);
    require(IDXGISurface_Release(surface)==0 && IDXGIAdapter1_Release(adapter)==0 &&
            IDXGIFactory1_Release(factory)==0,160);
    ExitProcess(42);
}
