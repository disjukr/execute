#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include "texture.h"

static void require(BOOL condition, UINT code) { if (!condition) ExitProcess(code); }
static const IID unrelated={0xdeadbeef};
static const IID d3d_device={0xdb6f6ddb,0xac77,0x4e88,{0x82,0x53,0x81,0x9d,0xf9,0xbb,0xf1,0x40}};

void start(void)
{
    IDXGIDevice *device,*origin;
    require(create_software_texture_device(&device)==S_OK,1);
    IUnknown *identity,*texture_identity,*from_subobject;
    require(IDXGIDevice_QueryInterface(device,&IID_IUnknown,(void **)&identity)==S_OK,2);
    void *other=(void *)1;
    require(IDXGIDevice_QueryInterface(device,&d3d_device,&other)==E_NOINTERFACE && !other,3);
    IDXGISurface *surface;
    DXGI_SURFACE_DESC desc={.Width=3,.Height=2,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={1,0}};
    require(IDXGIDevice_CreateSurface(device,&desc,1,DXGI_USAGE_RENDER_TARGET_OUTPUT,NULL,&surface)==
            DXGI_ERROR_UNSUPPORTED && !surface,4);
    require(IDXGIDevice_CreateSurface(device,&desc,1,0,NULL,&surface)==S_OK,5);
    require(IDXGISurface_GetDevice(surface,&IID_IDXGIDevice,(void **)&origin)==S_OK && origin==device,6);
    IUnknown *from_surface;
    require(IDXGISurface_GetDevice(surface,&IID_IUnknown,(void **)&from_surface)==S_OK &&
            from_surface==identity,7);
    require(IDXGISurface_QueryInterface(surface,&IID_IUnknown,(void **)&texture_identity)==S_OK &&
            texture_identity!=identity,8);
    IDXGIDeviceSubObject *child;
    require(IDXGISurface_QueryInterface(surface,&IID_IDXGIDeviceSubObject,(void **)&child)==S_OK &&
            IDXGIDeviceSubObject_QueryInterface(child,&IID_IUnknown,(void **)&from_subobject)==S_OK &&
            from_subobject==texture_identity,9);
    require(IDXGISurface_QueryInterface(surface,&unrelated,&other)==E_NOINTERFACE && !other,10);
    DXGI_SURFACE_DESC actual;
    require(IDXGISurface_GetDesc(surface,&actual)==S_OK &&
            actual.Width==3 && actual.Height==2 && actual.Format==desc.Format &&
            actual.SampleDesc.Count==1 && !actual.SampleDesc.Quality,11);

    /* BGRA: transparent red, green, blue, with deliberately unequal row pitches. */
    const BYTE colors[32]={0,0,255,0, 0,255,0,255, 255,0,0,255, 0xff,0xff,0xff,0xff,
                          0,255,0,255, 255,0,0,255, 0,0,255,0, 0xff,0xff,0xff,0xff};
    require(upload_software_texture(surface,NULL,colors,27,16)==E_INVALIDARG,12);
    require(upload_software_texture(surface,NULL,colors,28,16)==S_OK,13);
    DXGI_MAPPED_RECT mapped,rejected;
    require(IDXGISurface_Map(surface,&mapped,DXGI_MAP_READ)==S_OK && mapped.Pitch==64,14);
    require(mapped.pBits[2]==255 && mapped.pBits[3]==0 && mapped.pBits[16]==0 &&
            mapped.pBits[mapped.Pitch+1]==255 && mapped.pBits[mapped.Pitch+8+2]==255,15);
    require(IDXGISurface_Map(surface,&rejected,DXGI_MAP_READ)==DXGI_ERROR_INVALID_CALL &&
            !rejected.pBits && !rejected.Pitch,16);
    require(upload_software_texture(surface,NULL,colors,sizeof(colors),16)==DXGI_ERROR_INVALID_CALL,17);
    BYTE frozen[40];
    for (unsigned i=0;i<sizeof(frozen);++i) frozen[i]=0xa5;
    require(snapshot_software_texture(surface,frozen,sizeof(frozen),20)==DXGI_ERROR_INVALID_CALL,18);
    require(IDXGISurface_Unmap(surface)==S_OK && IDXGISurface_Unmap(surface)==DXGI_ERROR_INVALID_CALL,19);
    require(snapshot_software_texture(surface,frozen,32,20)==S_OK &&
            frozen[0]==0 && frozen[2]==255 && frozen[3]==0 && frozen[12]==0xa5 &&
            frozen[21]==255 && frozen[24]==255 && frozen[30]==255 && frozen[32]==0xa5,20);

    const RECT sub={1,0,3,1}, outside={1,0,4,1};
    const BYTE replacement[8]={1,2,3,4, 5,6,7,8};
    require(upload_software_texture(surface,&outside,replacement,8,8)==E_INVALIDARG &&
            upload_software_texture(surface,&sub,replacement,8,7)==E_INVALIDARG,21);
    require(upload_software_texture(surface,&sub,replacement,8,8)==S_OK,22);
    require(IDXGISurface_Map(surface,&mapped,DXGI_MAP_READ|DXGI_MAP_WRITE)==S_OK,23);
    require(mapped.pBits[2]==255 && mapped.pBits[4]==1 && mapped.pBits[8]==5 &&
            mapped.pBits[11]==8 && mapped.pBits[mapped.Pitch+1]==255,24);
    mapped.pBits[mapped.Pitch+1]=77;
    require(IDXGISurface_Unmap(surface)==S_OK,25);
    require(frozen[4]==0 && frozen[5]==255 && frozen[21]==255,26);
    BYTE latest[24];
    require(snapshot_software_texture(surface,latest,sizeof(latest),12)==S_OK &&
            latest[4]==1 && latest[9]==6 && latest[13]==77,27);

    IUnknown_Release(from_surface);
    IUnknown_Release(identity);
    IDXGIDevice_Release(origin);
    require(IDXGIDevice_Release(device)==1,28); /* Surface owns remaining device ref. */
    require(IDXGISurface_GetDevice(surface,&IID_IDXGIDevice,(void **)&origin)==S_OK,29);
    require(IDXGIDevice_Release(origin)==1,30);
    IUnknown_Release(texture_identity);
    IUnknown_Release(from_subobject);
    IDXGIDeviceSubObject_Release(child);
    require(IDXGISurface_Release(surface)==0,31);
    ExitProcess(42);
}
