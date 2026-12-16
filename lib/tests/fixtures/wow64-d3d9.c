#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

static WORD control_word(void)
{
    WORD cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw;
}

static void set_control_word(WORD cw)
{
    __asm__ volatile("fldcw %0" : : "m"(cw));
}

static void check_device(IDirect3D9 *api,HWND window,DWORD flags,WORD expected)
{
    D3DPRESENT_PARAMETERS pp={
        .Windowed=TRUE,.hDeviceWindow=window,.SwapEffect=D3DSWAPEFFECT_DISCARD,
        .PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE,
        .BackBufferWidth=128,.BackBufferHeight=96,.BackBufferFormat=D3DFMT_X8R8G8B8,
    };
    IDirect3DDevice9 *device=NULL;
    D3DDEVICE_CREATION_PARAMETERS params;
    WORD original=control_word();
    set_control_word(0xb7f);  /* Extended precision, round up, all exceptions masked. */
    if (control_word()!=0xb7f) ExitProcess(11);
    if (FAILED(IDirect3D9_CreateDevice(api,0,D3DDEVTYPE_HAL,window,flags,&pp,&device)) || !device)
        ExitProcess(12);
    if (control_word()!=expected) ExitProcess(13);
    if (FAILED(IDirect3DDevice9_GetCreationParameters(device,&params)) || params.BehaviorFlags!=flags ||
        !IDirect3DDevice9_GetSoftwareVertexProcessing(device)) ExitProcess(14);
    if (IDirect3DDevice9_Release(device)) ExitProcess(15);
    if (control_word()!=expected) ExitProcess(16);
    set_control_word(original);
}

void start(void)
{
    HINSTANCE self=GetModuleHandleW(NULL);
    WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.hInstance=self,.lpszClassName=L"DevicePrecision"};
    if (!RegisterClassW(&wc)) ExitProcess(1);
    HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VISIBLE,12,12,240,180,NULL,NULL,self,NULL);
    if (!window) ExitProcess(2);
    IDirect3D9 *api=Direct3DCreate9(D3D_SDK_VERSION);
    if (!api) ExitProcess(3);
    check_device(api,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,0x7f);
    check_device(api,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,0xb7f);
    if (IDirect3D9_Release(api) || !DestroyWindow(window)) ExitProcess(4);
    ExitProcess(42);
}
