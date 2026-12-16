#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>

void check_ddraw_readback(HWND window)
{
    __typeof__(&DirectDrawCreateEx) create=(void *)GetProcAddress(GetModuleHandleW(L"ddraw.dll"),"DirectDrawCreateEx");
    IDirectDraw7 *dd;
    IDirect3D7 *d3d;
    IDirectDrawSurface7 *target;
    IDirect3DDevice7 *device;
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_WIDTH|DDSD_HEIGHT|DDSD_CAPS,
        .dwWidth=16,.dwHeight=16,.ddsCaps.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE};
    if (!create || create(NULL,(void **)&dd,&IID_IDirectDraw7,NULL) ||
        IDirectDraw7_SetCooperativeLevel(dd,window,DDSCL_NORMAL) ||
        IDirectDraw7_CreateSurface(dd,&desc,&target,NULL) ||
        IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d) ||
        IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device)) ExitProcess(1195);
    RECT region={1,2,4,5};
    DWORD flags=DDLOCK_READONLY|DDLOCK_WAIT;
    if (IDirect3DDevice7_Clear(device,0,NULL,D3DCLEAR_TARGET,0xff1287ee,1.f,0) ||
        IDirectDrawSurface7_Lock(target,&region,&desc,flags,NULL) ||
        desc.lPitch!=64 || !desc.lpSurface || *(DWORD *)desc.lpSurface!=0xff1287ee ||
        IDirectDrawSurface7_Lock(target,NULL,&desc,flags,NULL)!=DDERR_SURFACEBUSY ||
        IDirectDrawSurface7_Unlock(target,&region) ||
        IDirectDrawSurface7_Unlock(target,&region)!=DDERR_NOTLOCKED) ExitProcess(1196);
    /* The surface owns the rendered image even after releasing the device. */
    if (IDirect3DDevice7_Clear(device,0,NULL,D3DCLEAR_TARGET,0xff002299,1.f,0) ||
        IDirect3DDevice7_Release(device) || IDirectDrawSurface7_Lock(target,NULL,&desc,flags,NULL) ||
        ((DWORD *)desc.lpSurface)[255]!=0xff002299 || IDirectDrawSurface7_Unlock(target,NULL) ||
        IDirectDrawSurface7_Release(target)) ExitProcess(1197);
    IDirect3D7_Release(d3d);
    if (IDirectDraw7_Release(dd)) ExitProcess(1198);
}
