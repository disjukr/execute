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

static void check_resource_device(void)
{
    IDXGIDevice *dxgi,*other;
    require(create_software_texture_device(&dxgi)==S_OK && create_software_texture_device(&other)==S_OK,51);
    software_resource_device *device,*foreign,*owner,*through_dxgi;
    require(IDXGIDevice_QueryInterface(dxgi,&IID_ExecuteSoftwareResourceDevice,(void **)&device)==S_OK &&
            IDXGIDevice_QueryInterface(other,&IID_ExecuteSoftwareResourceDevice,(void **)&foreign)==S_OK,52);
    IUnknown *device_id,*device_from_dxgi;
    require(device->lpVtbl->QueryInterface(device,&IID_IUnknown,(void **)&device_id)==S_OK &&
            IDXGIDevice_QueryInterface(dxgi,&IID_IUnknown,(void **)&device_from_dxgi)==S_OK &&
            device_id==device_from_dxgi,53);
    IUnknown_Release(device_id);
    IUnknown_Release(device_from_dxgi);
    D3D11_TEXTURE2D_DESC desc={.Width=3,.Height=2,.MipLevels=1,.ArraySize=1,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,
        .SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,.BindFlags=D3D11_BIND_RENDER_TARGET};
    const BYTE bgra[28]={3,7,9,255, 0,0,0,0, 0,0,0,0, 0xaa,0xaa,0xaa,0xaa,
                        1,2,4,128, 0,0,0,0, 0,0,0,0};
    const D3D11_SUBRESOURCE_DATA pixels={.pSysMem=bgra,.SysMemPitch=16};
    software_resource_texture *texture=(software_resource_texture *)1;
    require(device->lpVtbl->CreateTexture2D(device,&desc,&pixels,27,&texture)==E_INVALIDARG && !texture,54);
    desc.MipLevels=2;
    require(device->lpVtbl->CreateTexture2D(device,&desc,&pixels,28,&texture)==DXGI_ERROR_UNSUPPORTED &&
            !texture,55);
    desc.MipLevels=1;
    require(device->lpVtbl->CreateTexture2D(device,&desc,&pixels,28,&texture)==S_OK,56);
    D3D11_TEXTURE2D_DESC actual;
    require(texture->lpVtbl->GetDesc(texture,&actual)==S_OK &&
            actual.Width==3 && actual.Height==2 && actual.MipLevels==1 && actual.ArraySize==1 &&
            actual.Format==desc.Format && actual.SampleDesc.Count==1 && !actual.SampleDesc.Quality &&
            actual.Usage==D3D11_USAGE_DEFAULT && actual.BindFlags==D3D11_BIND_RENDER_TARGET &&
            !actual.CPUAccessFlags && !actual.MiscFlags,57);
    require(texture->lpVtbl->GetDevice(texture,&owner)==S_OK && owner==device,58);
    IDXGISurface *surface;
    require(texture->lpVtbl->QueryInterface(texture,&IID_IDXGISurface,(void **)&surface)==S_OK &&
            IDXGISurface_GetDevice(surface,&IID_ExecuteSoftwareResourceDevice,(void **)&through_dxgi)==S_OK &&
            through_dxgi==owner,59);
    IUnknown *texture_id,*surface_id;
    require(texture->lpVtbl->QueryInterface(texture,&IID_IUnknown,(void **)&texture_id)==S_OK &&
            IDXGISurface_QueryInterface(surface,&IID_IUnknown,(void **)&surface_id)==S_OK &&
            texture_id==surface_id,60);
    void *unsupported=(void *)1;
    require(texture->lpVtbl->QueryInterface(texture,&IID_ID3D11Texture2D,&unsupported)==E_NOINTERFACE &&
            !unsupported && device->lpVtbl->QueryInterface(device,&IID_ID3D11Device,&unsupported)==E_NOINTERFACE &&
            !unsupported,61);
    IUnknown_Release(texture_id);
    IUnknown_Release(surface_id);
    DXGI_MAPPED_RECT map;
    require(IDXGISurface_Map(surface,&map,DXGI_MAP_READ)==S_OK && map.pBits[0]==3 && map.pBits[2]==9 &&
            map.pBits[12]==0 && map.pBits[map.Pitch+2]==4 && IDXGISurface_Unmap(surface)==S_OK,62);
    const FLOAT color[4]={0.125f,0.25f,0.5f,1.0f};
    require(foreign->lpVtbl->ClearRenderTarget(foreign,texture,color)==E_INVALIDARG &&
            owner->lpVtbl->ClearRenderTarget(owner,texture,color)==S_OK,63);
    require(IDXGISurface_Map(surface,&map,DXGI_MAP_READ)==S_OK && map.pBits[0]==128 &&
            map.pBits[1]==64 && map.pBits[2]==32 && map.pBits[3]==255 && IDXGISurface_Unmap(surface)==S_OK,64);
    foreign->lpVtbl->Release(foreign);
    IDXGIDevice_Release(other);
    owner->lpVtbl->Release(owner);
    through_dxgi->lpVtbl->Release(through_dxgi);
    device->lpVtbl->Release(device);
    require(IDXGIDevice_Release(dxgi)==1 && IDXGISurface_Release(surface)==1,65);
    require(texture->lpVtbl->GetDevice(texture,&owner)==S_OK &&
            owner->lpVtbl->ClearRenderTarget(owner,texture,color)==S_OK &&
            owner->lpVtbl->Release(owner)==1 && texture->lpVtbl->Release(texture)==0,66);
}

static void check_resource_context(void)
{
    IDXGIDevice *dxgi,*foreign_dxgi;
    require(create_software_texture_device(&dxgi)==S_OK &&
            create_software_texture_device(&foreign_dxgi)==S_OK,70);
    software_resource_device *device,*foreign,*owner;
    require(IDXGIDevice_QueryInterface(dxgi,&IID_ExecuteSoftwareResourceDevice,(void **)&device)==S_OK &&
            IDXGIDevice_QueryInterface(foreign_dxgi,&IID_ExecuteSoftwareResourceDevice,(void **)&foreign)==S_OK,71);
    software_resource_context *context,*again,*foreign_context;
    require(device->lpVtbl->GetImmediateContext(device,&context)==S_OK &&
            device->lpVtbl->GetImmediateContext(device,&again)==S_OK && context==again &&
            foreign->lpVtbl->GetImmediateContext(foreign,&foreign_context)==S_OK && context!=foreign_context,72);
    IUnknown *id,*device_id;
    require(context->lpVtbl->QueryInterface(context,&IID_IUnknown,(void **)&id)==S_OK &&
            device->lpVtbl->QueryInterface(device,&IID_IUnknown,(void **)&device_id)==S_OK &&
            id!=device_id && context->lpVtbl->GetDevice(context,&owner)==S_OK && owner==device,73);
    IUnknown_Release(id);
    IUnknown_Release(device_id);
    owner->lpVtbl->Release(owner);
    again->lpVtbl->Release(again);
    void *failed=(void *)1;
    require(context->lpVtbl->QueryInterface(context,&IID_ID3D11DeviceContext,&failed)==E_NOINTERFACE && !failed,74);

    D3D11_TEXTURE2D_DESC desc={.Width=3,.Height=2,.MipLevels=1,.ArraySize=1,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,
        .SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,.BindFlags=D3D11_BIND_RENDER_TARGET};
    software_resource_texture *draw,*foreign_draw,*stage;
    require(device->lpVtbl->CreateTexture2D(device,&desc,NULL,0,&draw)==S_OK &&
            foreign->lpVtbl->CreateTexture2D(foreign,&desc,NULL,0,&foreign_draw)==S_OK,75);
    desc.Width=4;
    desc.Height=3;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE;
    require(device->lpVtbl->CreateTexture2D(device,&desc,NULL,0,&stage)==DXGI_ERROR_UNSUPPORTED && !stage,76);
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    require(device->lpVtbl->CreateTexture2D(device,&desc,NULL,0,&stage)==S_OK &&
            stage->lpVtbl->GetDesc(stage,&desc)==S_OK && desc.Usage==D3D11_USAGE_STAGING &&
            !desc.BindFlags && desc.CPUAccessFlags==D3D11_CPU_ACCESS_READ,77);

    /* Two four-byte BGRA texels per source row and an unused four-byte pad. */
    const BYTE pixels[20]={3,1,5,255, 6,7,8,128, 0x7d,0x7d,0x7d,0x7d, 10,11,12,255, 13,14,15,255};
    const D3D11_SUBRESOURCE_DATA source={.pSysMem=pixels,.SysMemPitch=12};
    const RECT rect={1,0,3,2};
    require(context->lpVtbl->UpdateSubresource(context,draw,&rect,&source,19)==E_INVALIDARG &&
            context->lpVtbl->UpdateSubresource(context,stage,NULL,&source,20)==DXGI_ERROR_UNSUPPORTED &&
            foreign_context->lpVtbl->UpdateSubresource(foreign_context,draw,&rect,&source,20)==E_INVALIDARG &&
            context->lpVtbl->UpdateSubresource(context,draw,&rect,&source,20)==S_OK,78);
    require(context->lpVtbl->CopyTextureRegion(context,stage,3,0,draw,&rect)==E_INVALIDARG &&
            context->lpVtbl->CopyTextureRegion(context,stage,1,1,foreign_draw,&rect)==E_INVALIDARG &&
            context->lpVtbl->CopyTextureRegion(context,draw,0,0,draw,&rect)==E_INVALIDARG,79);
    const RECT outside={1,0,4,1};
    require(context->lpVtbl->CopyTextureRegion(context,stage,1,1,draw,&outside)==E_INVALIDARG,80);

    BYTE result[60];
    for (UINT i=0;i<sizeof(result);++i) result[i]=0xa5;
    IDXGISurface *projection;
    DXGI_MAPPED_RECT map;
    require(stage->lpVtbl->QueryInterface(stage,&IID_IDXGISurface,(void **)&projection)==S_OK &&
            IDXGISurface_Map(projection,&map,DXGI_MAP_WRITE)==DXGI_ERROR_INVALID_CALL && !map.pBits &&
            IDXGISurface_Map(projection,&map,DXGI_MAP_READ)==S_OK,81);
    require(context->lpVtbl->CopyTextureRegion(context,stage,1,1,draw,&rect)==DXGI_ERROR_INVALID_CALL &&
            context->lpVtbl->Readback(context,stage,result,sizeof(result),20)==DXGI_ERROR_INVALID_CALL &&
            result[0]==0xa5 && IDXGISurface_Unmap(projection)==S_OK,82);
    IDXGISurface_Release(projection);
    require(context->lpVtbl->Readback(context,draw,result,sizeof(result),20)==DXGI_ERROR_UNSUPPORTED &&
            context->lpVtbl->Readback(context,stage,result,55,20)==E_INVALIDARG &&
            context->lpVtbl->Readback(context,stage,result,sizeof(result),15)==E_INVALIDARG &&
            foreign_context->lpVtbl->Readback(foreign_context,stage,result,sizeof(result),20)==E_INVALIDARG &&
            result[0]==0xa5,83);
    require(context->lpVtbl->CopyTextureRegion(context,stage,1,1,draw,&rect)==S_OK &&
            context->lpVtbl->Readback(context,stage,result,56,20)==S_OK,84);
    require(result[0]==0 && result[15]==0 && result[16]==0xa5 &&
            result[20]==0 && result[24]==3 && result[26]==5 && result[28]==6 && result[31]==128 &&
            result[32]==0 && result[36]==0xa5 && result[44]==10 && result[48]==13 &&
            result[52]==0 && result[56]==0xa5,85);

    foreign_draw->lpVtbl->Release(foreign_draw);
    foreign_context->lpVtbl->Release(foreign_context);
    foreign->lpVtbl->Release(foreign);
    require(IDXGIDevice_Release(foreign_dxgi)==0,86);
    stage->lpVtbl->Release(stage);
    draw->lpVtbl->Release(draw);
    device->lpVtbl->Release(device);
    require(IDXGIDevice_Release(dxgi)==1 && context->lpVtbl->GetDevice(context,&owner)==S_OK &&
            owner->lpVtbl->Release(owner)==1 && context->lpVtbl->Release(context)==0,87);
}

void start(void)
{
    check_typed_clear();
    check_resource_device();
    check_resource_context();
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
