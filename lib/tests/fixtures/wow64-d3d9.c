#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include "d3d9-buffer-probe.h"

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

/* Drive the PE texture allocator, upload bridge and sampler together.
 * The three levels have deliberately unrelated colours. In particular a
 * driver-generated chain from the red base would fail the first draw. */
static void check_mips(IDirect3DDevice9 *dev)
{
    IDirect3DTexture9 *tex;
    IDirect3DSurface9 *target,*cpu;
    D3DLOCKED_RECT lock;
    const DWORD colors[]={0xffed1122,0xff22ca33,0xff3322bc,0xffb655aa};
    const float vertices[][6]={{0,0,0,1,0,0},{0,192,0,1,0,1024},{256,0,0,1,1024,0}};
    if (FAILED(IDirect3DDevice9_CreateTexture(dev,4,4,0,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&tex,NULL)) ||
        IDirect3DTexture9_GetLevelCount(tex)!=3 || FAILED(IDirect3DDevice9_GetRenderTarget(dev,0,&target)) ||
        FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(dev,128,96,D3DFMT_X8R8G8B8,
                                                           D3DPOOL_SYSTEMMEM,&cpu,NULL))) ExitProcess(32);
    for (int level=2;level>=0;--level) {
        if (FAILED(IDirect3DTexture9_LockRect(tex,level,&lock,NULL,0))) ExitProcess(33);
        for (UINT y=0;y<(4u>>level);++y)
            for (UINT x=0;x<(4u>>level);++x)
                ((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]=colors[level];
        if (FAILED(IDirect3DTexture9_UnlockRect(tex,level))) ExitProcess(34);
    }
    if (FAILED(IDirect3DDevice9_SetTexture(dev,0,(IDirect3DBaseTexture9 *)tex)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_LIGHTING,FALSE)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)) ||
        FAILED(IDirect3DDevice9_SetTextureStageState(dev,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1)) ||
        FAILED(IDirect3DDevice9_SetFVF(dev,D3DFVF_XYZRHW|D3DFVF_TEX1))) ExitProcess(35);
    for (UINT pass=0;pass<3;pass++) {
        if (pass==1) {
            if (FAILED(IDirect3DTexture9_LockRect(tex,2,&lock,NULL,0))) ExitProcess(36);
            *(DWORD *)lock.pBits=colors[3];
            if (FAILED(IDirect3DTexture9_UnlockRect(tex,2))) ExitProcess(37);
        } else if (pass==2) IDirect3DTexture9_SetLOD(tex,1);
        if (FAILED(IDirect3DDevice9_SetSamplerState(dev,0,D3DSAMP_MIPFILTER,
                pass==2 ? D3DTEXF_NONE : D3DTEXF_POINT))) ExitProcess(44);
        if (FAILED(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0)) ||
            FAILED(IDirect3DDevice9_BeginScene(dev))) ExitProcess(45);
        if (FAILED(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,vertices,sizeof(vertices[0])))) ExitProcess(46);
        if (FAILED(IDirect3DDevice9_EndScene(dev))) ExitProcess(47);
        if (FAILED(IDirect3DDevice9_GetRenderTargetData(dev,target,cpu))) ExitProcess(48);
        if (FAILED(IDirect3DSurface9_LockRect(cpu,&lock,NULL,D3DLOCK_READONLY))) ExitProcess(38);
        DWORD pixel=((DWORD *)((BYTE *)lock.pBits+24*lock.Pitch))[32];
        if (pixel!=colors[pass==2 ? 1 : pass+2]) ExitProcess(39+pass);
        if (FAILED(IDirect3DSurface9_UnlockRect(cpu))) ExitProcess(43);
    }
    IDirect3DDevice9_SetTexture(dev,0,NULL);
    IDirect3DTexture9_Release(tex);
    IDirect3DSurface9_Release(target);
    IDirect3DSurface9_Release(cpu);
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
        check_mips(device);
        check_d3d9_buffer_identity(device);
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
