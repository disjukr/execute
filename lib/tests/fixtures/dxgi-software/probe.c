#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include "texture.h"

static void require(BOOL condition, UINT code) { if (!condition) ExitProcess(code); }
static const IID unrelated={0xdeadbeef};
static const IID d3d_device={0xdb6f6ddb,0xac77,0x4e88,{0x82,0x53,0x81,0x9d,0xf9,0xbb,0xf1,0x40}};

static void check_typed_clear(void)
{
    IDXGIDevice *owner,*foreign;
    require(create_software_texture_device(&owner)==S_OK && create_software_texture_device(&foreign)==S_OK,32);
    IDXGISurface *texture,*staging,*alias;
    require(create_software_render_texture(owner,3,2,&texture)==S_OK &&
            create_software_texture(owner,3,2,&staging)==S_OK,33);
    software_texture_view *view=NULL;
    require(create_software_texture_view(owner,staging,DXGI_FORMAT_B8G8R8A8_UNORM,&view)==
            DXGI_ERROR_UNSUPPORTED && !view && IDXGISurface_Release(staging)==0,34);
    require(create_software_texture_view(owner,texture,DXGI_FORMAT_R8G8B8A8_UNORM,&view)==
            DXGI_ERROR_UNSUPPORTED && !view,35);
    require(create_software_texture_view(foreign,texture,DXGI_FORMAT_B8G8R8A8_UNORM,&view)==
            E_INVALIDARG && !view,36);
    require(create_software_texture_view(owner,texture,DXGI_FORMAT_B8G8R8A8_UNORM,&view)==S_OK,37);
    require(IDXGISurface_QueryInterface(texture,&IID_IDXGISurface,(void **)&alias)==S_OK && alias==texture &&
            IDXGISurface_Release(texture)==2,38);
    const FLOAT color[4]={1.25f,-0.25f,0.5f,0.25f};
    require(clear_software_texture_view(foreign,view,color)==E_INVALIDARG &&
            clear_software_texture_view(owner,view,NULL)==E_INVALIDARG,39);
    DXGI_MAPPED_RECT map;
    require(IDXGISurface_Map(alias,&map,DXGI_MAP_WRITE)==S_OK && map.Pitch==64,40);
    map.pBits[12]=0x7b;
    map.pBits[map.Pitch+12]=0x7c;
    require(clear_software_texture_view(owner,view,color)==DXGI_ERROR_INVALID_CALL &&
            IDXGISurface_Unmap(alias)==S_OK,41);
    require(clear_software_texture_view(owner,view,color)==S_OK,50);
    require(IDXGISurface_Map(alias,&map,DXGI_MAP_READ)==S_OK,43);
    for (UINT y=0;y<2;++y) for (UINT x=0;x<3;++x) {
        const BYTE *pixel=map.pBits+y*map.Pitch+x*4;
        require(pixel[0]==128 && pixel[1]==0 && pixel[2]==255 && pixel[3]==64,44);
    }
    require(map.pBits[12]==0x7b && map.pBits[map.Pitch+12]==0x7c && IDXGISurface_Unmap(alias)==S_OK,45);
    const union {UINT32 bits; FLOAT value;} nan={0x7fc00000}, pos_inf={0x7f800000}, neg_inf={0xff800000};
    const FLOAT endpoints[4]={nan.value,pos_inf.value,neg_inf.value,1.0f};
    require(clear_software_texture_view(owner,view,endpoints)==S_OK &&
            IDXGISurface_Map(alias,&map,DXGI_MAP_READ)==S_OK,46);
    require(map.pBits[0]==0 && map.pBits[1]==255 && map.pBits[2]==0 && map.pBits[3]==255 &&
            IDXGISurface_Unmap(alias)==S_OK,47);
    require(IDXGISurface_Release(alias)==1 && IDXGIDevice_Release(owner)==1 &&
            IDXGIDevice_Release(foreign)==0,48);
    /* View owns the texture and its device transitively, even with no caller reference. */
    require(clear_software_texture_view(owner,view,color)==S_OK,49);
    release_software_texture_view(view);
}

void start(void)
{
    check_typed_clear();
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
