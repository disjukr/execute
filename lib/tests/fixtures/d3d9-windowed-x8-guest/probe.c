#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

static void require(BOOL ok,UINT error)
{
    if (!ok) ExitProcess(error);
}

static LRESULT CALLBACK wndproc(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
    return DefWindowProcW(window,message,wparam,lparam);
}

void start(void)
{
    const BOOL disabled=GetCommandLineW()[0]==L'#';
    const WNDCLASSW window_class={.lpfnWndProc=wndproc,.lpszClassName=L"OwnedX8Fixture"};
    require(RegisterClassW(&window_class)!=0,51);
    const HWND window=CreateWindowExW(0,window_class.lpszClassName,L"Owned X8 fixture",
            WS_POPUP|WS_VISIBLE,20,20,11,7,NULL,NULL,NULL,NULL);
    require(window!=NULL,52);
    RECT client;
    require(GetClientRect(window,&client) && client.right-client.left==11 && client.bottom-client.top==7,53);

    IDirect3D9 *factory=Direct3DCreate9(D3D_SDK_VERSION);
    require(factory!=NULL,54);
    D3DPRESENT_PARAMETERS params={
        .BackBufferWidth=11,.BackBufferHeight=7,.BackBufferFormat=D3DFMT_X8R8G8B8,.BackBufferCount=1,
        .SwapEffect=D3DSWAPEFFECT_DISCARD,.Windowed=TRUE,.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE,
    };
    IDirect3DDevice9 *device=NULL;
    const HRESULT hr=IDirect3D9_CreateDevice(factory,D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING,&params,&device);
    if (disabled) {
        require(hr==D3DERR_NOTAVAILABLE && !device,55);
        require(IDirect3D9_Release(factory)==0,56);
    } else {
        require(hr==D3D_OK && device,57);
        require(IDirect3D9_Release(factory)==1,58);
        require(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET,0x0064bde8,1,0)==D3D_OK,59);
        require(IDirect3DDevice9_Present(device,NULL,NULL,NULL,NULL)==D3D_OK,60);
        require(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET,0x00d24d5c,1,0)==D3D_OK,61);
        require(IDirect3DDevice9_Present(device,NULL,NULL,NULL,NULL)==D3D_OK,62);
    }
    /* Naturally close the owned window before releasing its existing device. */
    require(DestroyWindow(window),64);
    if (device) require(IDirect3DDevice9_Release(device)==0,63);
    ExitProcess(42);
}
