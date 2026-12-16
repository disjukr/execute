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

/* Plain surfaces stay lockable in video memory as well as in system
 * memory. One 4x4 block of DXT1 has an eight-byte row. */
static void check_offscreen(IDirect3D9 *api,IDirect3DDevice9 *dev)
{
    IDirect3DSurface9 *s;
    D3DLOCKED_RECT lock;
    if (FAILED(IDirect3D9_CheckDeviceFormat(api,0,D3DDEVTYPE_HAL,D3DFMT_X8R8G8B8,
            0,D3DRTYPE_SURFACE,D3DFMT_DXT1)) ||
        SUCCEEDED(IDirect3D9_CheckDeviceFormat(api,0,D3DDEVTYPE_HAL,D3DFMT_X8R8G8B8,
            D3DUSAGE_RENDERTARGET,D3DRTYPE_SURFACE,D3DFMT_DXT1))) ExitProcess(31);
    if (IDirect3DDevice9_CreateOffscreenPlainSurface(dev,4,4,D3DFMT_DXT1,
            D3DPOOL_MANAGED,&s,NULL)!=D3DERR_INVALIDCALL) ExitProcess(32);
    const D3DPOOL pools[]={D3DPOOL_DEFAULT,D3DPOOL_SYSTEMMEM,D3DPOOL_SCRATCH};
    for (UINT i=0;i<3;i++) {
        if (FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(dev,4,4,D3DFMT_DXT1,pools[i],&s,NULL)) ||
            FAILED(IDirect3DSurface9_LockRect(s,&lock,NULL,0)) || lock.Pitch!=8) ExitProcess(33);
        ((DWORD *)lock.pBits)[1]=0x13572468;
        if (FAILED(IDirect3DSurface9_UnlockRect(s)) ||
            FAILED(IDirect3DSurface9_LockRect(s,&lock,NULL,D3DLOCK_READONLY)) ||
            ((DWORD *)lock.pBits)[1]!=0x13572468 || FAILED(IDirect3DSurface9_UnlockRect(s)) ||
            IDirect3DSurface9_Release(s)) ExitProcess(34);
    }
}

/* A managed texture keeps its system copy on eviction and reset. Force
 * pressure through reservations only, without filling hundreds of MiB. */
static void check_residency(IDirect3DDevice9 *dev,D3DPRESENT_PARAMETERS params)
{
    IDirect3DTexture9 *t,*reservations[5];
    D3DLOCKED_RECT lock;
    UINT free=IDirect3DDevice9_GetAvailableTextureMem(dev);
    for (UINT i=0;i<5;i++)
        if (FAILED(IDirect3DDevice9_CreateTexture(dev,4096,4096,1,0,D3DFMT_X8R8G8B8,
                i==4 ? D3DPOOL_SYSTEMMEM : D3DPOOL_MANAGED,&reservations[i],NULL))) ExitProcess(20);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)!=free) ExitProcess(21);
    for (UINT i=0;i<5;i++) IDirect3DTexture9_Release(reservations[i]);

    if (FAILED(IDirect3DDevice9_CreateTexture(dev,1024,1024,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&t,NULL)) ||
        IDirect3DTexture9_SetLOD(t,1) || FAILED(IDirect3DTexture9_LockRect(t,1,&lock,NULL,0))) ExitProcess(22);
    *(DWORD *)lock.pBits=0xff397adc;
    if (FAILED(IDirect3DTexture9_UnlockRect(t,1))) ExitProcess(23);
    IDirect3DTexture9_PreLoad(t);
    UINT reduced=IDirect3DDevice9_GetAvailableTextureMem(dev);
    if (reduced>=free || IDirect3DTexture9_SetLOD(t,0)!=1) ExitProcess(24);
    IDirect3DTexture9_PreLoad(t);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)>=reduced) ExitProcess(25);

    for (UINT i=0;i<4;i++)
        if (FAILED(IDirect3DDevice9_CreateTexture(dev,4096,4096,1,0,D3DFMT_X8R8G8B8,
                D3DPOOL_DEFAULT,&reservations[i],NULL))) ExitProcess(26);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)) ExitProcess(27);
    for (UINT i=0;i<4;i++) IDirect3DTexture9_Release(reservations[i]);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)!=free || IDirect3DTexture9_SetLOD(t,1)) ExitProcess(28);
    IDirect3DTexture9_PreLoad(t);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)!=reduced ||
        FAILED(IDirect3DDevice9_EvictManagedResources(dev)) ||
        IDirect3DDevice9_GetAvailableTextureMem(dev)!=free) ExitProcess(29);
    IDirect3DTexture9_PreLoad(t);
    if (FAILED(IDirect3DDevice9_Reset(dev,&params)) ||
        IDirect3DDevice9_GetAvailableTextureMem(dev)!=free ||
        FAILED(IDirect3DTexture9_LockRect(t,1,&lock,NULL,D3DLOCK_READONLY)) ||
        *(DWORD *)lock.pBits!=0xff397adc || FAILED(IDirect3DTexture9_UnlockRect(t,1))) ExitProcess(30);
    IDirect3DTexture9_PreLoad(t);
    if (IDirect3DDevice9_GetAvailableTextureMem(dev)!=reduced || IDirect3DTexture9_Release(t) ||
        IDirect3DDevice9_GetAvailableTextureMem(dev)!=free) ExitProcess(31);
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
    D3DCAPS9 caps;
    const DWORD filtering=D3DPTFILTERCAPS_MINFANISOTROPIC|D3DPTFILTERCAPS_MAGFANISOTROPIC;
    if (FAILED(IDirect3D9_GetDeviceCaps(api,0,D3DDEVTYPE_HAL,&caps)) ||
        caps.MaxAnisotropy<1 || caps.MaxAnisotropy>16 ||
        !!(caps.RasterCaps&D3DPRASTERCAPS_ANISOTROPY)!=(caps.MaxAnisotropy>1) ||
        (caps.TextureFilterCaps&filtering)!=(caps.MaxAnisotropy>1 ? filtering : 0)) ExitProcess(17);
    DWORD limit=caps.MaxAnisotropy;
    WORD original=control_word();
    set_control_word(0xb7f);  /* Extended precision, round up, all exceptions masked. */
    if (control_word()!=0xb7f) ExitProcess(11);
    if (FAILED(IDirect3D9_CreateDevice(api,0,D3DDEVTYPE_HAL,window,flags,&pp,&device)) || !device)
        ExitProcess(12);
    if (control_word()!=expected) ExitProcess(13);
    if (FAILED(IDirect3DDevice9_GetDeviceCaps(device,&caps)) || caps.MaxAnisotropy!=limit)
        ExitProcess(18);
    if (FAILED(IDirect3DDevice9_GetCreationParameters(device,&params)) || params.BehaviorFlags!=flags ||
        !IDirect3DDevice9_GetSoftwareVertexProcessing(device)) ExitProcess(14);
    if (!(flags&D3DCREATE_FPU_PRESERVE)) {
        check_offscreen(api,device);
        check_residency(device,pp);
    }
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
