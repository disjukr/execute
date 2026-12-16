#define COBJMACROS
#include <windows.h>
#include <d3d8.h>

void check_d3d8_readback(HWND window)
{
    __typeof__(&Direct3DCreate8) create=(void *)GetProcAddress(GetModuleHandleW(L"d3d8.dll"),"Direct3DCreate8");
    IDirect3D8 *d3d;
    IDirect3DDevice8 *dev,*owner;
    IDirect3DSurface8 *back,*same,*image;
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=16,.BackBufferHeight=12,.BackBufferFormat=D3DFMT_X8R8G8B8,
        .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.Windowed=TRUE,.hDeviceWindow=window,
        .FullScreen_PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE};
    if (!create || !(d3d=create(D3D_SDK_VERSION))) ExitProcess(1211);
    if (IDirect3D8_CreateDevice(d3d,0,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev)) ExitProcess(1212);
    if (IDirect3DDevice8_GetBackBuffer(dev,0,D3DBACKBUFFER_TYPE_MONO,&back)) ExitProcess(1213);
    if (IDirect3DDevice8_GetRenderTarget(dev,&same) || same!=back || IDirect3DSurface8_Release(same)!=1) ExitProcess(1214);
    if (IDirect3DDevice8_Reset(dev,&pp)!=D3DERR_INVALIDCALL) ExitProcess(1215);
    if (IDirect3DDevice8_CreateImageSurface(dev,16,12,pp.BackBufferFormat,&image)) ExitProcess(1200);
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT data;
    if (IDirect3DSurface8_GetDesc(image,&desc) || desc.Format!=D3DFMT_X8R8G8B8 ||
        desc.Type!=D3DRTYPE_SURFACE || desc.Pool!=D3DPOOL_SYSTEMMEM || desc.Size!=16*12*4 ||
        IDirect3DSurface8_GetDevice(image,&owner) || owner!=dev || !IDirect3DDevice8_Release(owner) ||
        IDirect3DDevice8_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00235acd,1.f,0) ||
        IDirect3DDevice8_CopyRects(dev,back,NULL,0,image,NULL) ||
        IDirect3DSurface8_LockRect(image,&data,NULL,D3DLOCK_READONLY) ||
        data.Pitch!=64 || !data.pBits || ((DWORD *)data.pBits)[191]!=0xff235acd ||
        IDirect3DDevice8_CopyRects(dev,back,NULL,0,image,NULL)!=D3DERR_INVALIDCALL ||
        IDirect3DSurface8_UnlockRect(image)) ExitProcess(1201);
    RECT areas[]={{1,2,4,4},{5,5,6,6}};
    POINT points[]={{2,3},{15,11}},invalid={14,11};
    if (IDirect3DDevice8_Clear(dev,0,NULL,D3DCLEAR_TARGET,0xff129933,1.f,0) ||
        IDirect3DDevice8_CopyRects(dev,back,areas,1,image,&invalid)!=D3DERR_INVALIDCALL ||
        IDirect3DDevice8_CopyRects(dev,back,areas,2,image,points) ||
        IDirect3DSurface8_LockRect(image,&data,NULL,D3DLOCK_READONLY)) ExitProcess(1202);
    for (UINT y=0;y<12;y++) for (UINT x=0;x<16;x++) {
        BOOL copied=(x>=2 && x<5 && y>=3 && y<5) || (x==15 && y==11);
        if (((DWORD *)data.pBits)[y*16+x]!=(copied?0xff129933:0xff235acd)) ExitProcess(1203);
    }
    if (IDirect3DSurface8_UnlockRect(image) || IDirect3DSurface8_Release(back) ||
        IDirect3DDevice8_Reset(dev,&pp) || IDirect3DDevice8_Release(dev)!=1 ||
        IDirect3DSurface8_Release(image) || IDirect3D8_Release(d3d)) ExitProcess(1204);
}
