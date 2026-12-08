#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <limits.h>
#include <d3d9.h>
static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

unsigned GuiRequest(HWND,unsigned,unsigned,const void *);
static void require(BOOL ok,UINT code) { if (!ok) ExitProcess(code); }
static UINT resized;
static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_SIZE && LOWORD(l)==19 && HIWORD(l)==13) ++resized;
    return DefWindowProcW(hwnd,msg,w,l);
}
void start(void)
{
    if (GetCommandLineW()[0]=='#') {
        require(GuiRequest(NULL,0xffff0101u,3,(const void *)1)==0xc00000bb,50);
        ExitProcess(42);
    }
    require(!Direct3DCreate9(1),51);
    IDirect3D9 *d3d=Direct3DCreate9(D3D_SDK_VERSION);
    require(d3d!=NULL,52);
    IUnknown *identity=NULL;
    require(IDirect3D9_QueryInterface(d3d,&unknown_iid,(void **)&identity)==S_OK && (void *)identity==(void *)d3d,53);
    require(IUnknown_Release(identity)==1,54);
    WNDCLASSW wc={.lpfnWndProc=wndproc,.lpszClassName=L"LegacyWebGLProbe"};
    require(RegisterClassW(&wc)!=0,55);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Legacy WebGL2",WS_POPUP|WS_VISIBLE,20,20,11,7,NULL,NULL,NULL,NULL);
    require(hwnd!=NULL,56);
    HWND sibling=CreateWindowExW(0,wc.lpszClassName,L"Unrelated window",WS_POPUP|WS_VISIBLE,80,20,19,13,NULL,NULL,NULL,NULL);
    require(sibling!=NULL,90);
    D3DPRESENT_PARAMETERS pp={
        .BackBufferWidth=11,.BackBufferHeight=7,.BackBufferFormat=D3DFMT_X8R8G8B8,.BackBufferCount=1,
        .SwapEffect=D3DSWAPEFFECT_DISCARD,.Windowed=TRUE,.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE,
    };
    IDirect3DDevice9 *dev=(IDirect3DDevice9 *)1;
    require(IDirect3D9_CreateDevice(d3d,0,D3DDEVTYPE_REF,hwnd,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev)==
            D3DERR_NOTAVAILABLE && !dev,57);
    require(IDirect3D9_CreateDevice(d3d,0,D3DDEVTYPE_HAL,hwnd,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev)==D3D_OK && dev,58);
    require(IDirect3D9_Release(d3d)==1,59);
    IDirect3D9 *held=NULL;
    require(IDirect3DDevice9_GetDirect3D(dev,&held)==D3D_OK && held==d3d,60);
    require(IDirect3D9_Release(held)==1,61);
    identity=NULL;
    require(IDirect3DDevice9_QueryInterface(dev,&unknown_iid,(void **)&identity)==S_OK && (void *)identity==(void *)dev,62);
    require(IUnknown_Release(identity)==1,63);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3D_OK,64);
    struct legacy_request_early { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct legacy_request_early wrong={3,1,0,0,0,60,1};
    require(GuiRequest(sibling,0xffff0101u,3,&wrong)==0xc0000008,91);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_ZBUFFER,0,1,0)==D3DERR_INVALIDCALL,65);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3DERR_INVALIDCALL,66);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x000000ff,1,0)==D3D_OK,67);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,68);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3DERR_INVALIDCALL,69);
    MSG message;
    while (!resized) {
        require(GetMessageW(&message,NULL,0,0)>0,92);
        DispatchMessageW(&message);
    }
    RECT client;
    require(GetClientRect(hwnd,&client) && client.right==19 && client.bottom==13,93);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3D_OK,94);
    require(IDirect3DDevice9_SetFVF(dev,D3DFVF_XYZ)==D3DERR_INVALIDCALL,70);
    require(IDirect3DDevice9_SetFVF(dev,D3DFVF_XYZRHW|D3DFVF_DIFFUSE)==D3D_OK,71);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_CW)==D3DERR_INVALIDCALL,72);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==D3D_OK,73);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==D3D_OK,74);
    require(IDirect3DDevice9_BeginScene(dev)==D3D_OK,75);
    require(IDirect3DDevice9_BeginScene(dev)==D3DERR_INVALIDCALL,76);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3DERR_INVALIDCALL,77);
    struct vertex { float x,y,z,rhw; D3DCOLOR color; } verts[]={
        {0,0,0,1,0x0016d62c},{6,0,0,1,0x0016d62c},{0,5,0,1,0x0016d62c},
    };
    _Static_assert(sizeof(struct vertex)==20,"SDK XYZRHW|DIFFUSE packing");
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,16)==D3DERR_INVALIDCALL,78);
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,(void *)1,20)==D3DERR_INVALIDCALL,79);
    verts[0].rhw=0;
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3DERR_INVALIDCALL,80);
    verts[0].rhw=1;
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3D_OK,81);
    verts[0].color=0xffffffff;
    require(IDirect3DDevice9_EndScene(dev)==D3D_OK,82);
    require(IDirect3DDevice9_EndScene(dev)==D3DERR_INVALIDCALL,83);
    /* A changed geometry must reject the in-flight bitmap, but not lose the device. */
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3DERR_INVALIDCALL,95);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3D_OK,96);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,84);
    D3DPRESENT_PARAMETERS next=pp;
    next.BackBufferWidth=next.BackBufferHeight=next.BackBufferCount=0;
    next.BackBufferFormat=D3DFMT_UNKNOWN;
    require(IDirect3DDevice9_Reset(dev,&next)==D3DERR_INVALIDCALL,97);
    require(!next.BackBufferWidth && !next.BackBufferHeight && !next.BackBufferCount &&
            next.BackBufferFormat==D3DFMT_UNKNOWN,98);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3D_OK,99);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==D3D_OK,100);
    require(IDirect3DDevice9_BeginScene(dev)==D3D_OK,101);
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3D_OK,102);
    require(IDirect3DDevice9_EndScene(dev)==D3D_OK,103);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,104);
    require(IDirect3DDevice9_Reset(dev,&next)==D3D_OK,105);
    require(next.BackBufferWidth==19 && next.BackBufferHeight==13 && next.BackBufferCount==1 &&
            next.BackBufferFormat==D3DFMT_X8R8G8B8,106);
    require(IDirect3DDevice9_QueryInterface(dev,&unknown_iid,(void **)&identity)==S_OK &&
            (void *)identity==(void *)dev && IUnknown_Release(identity)==1,107);
    const struct legacy_request_early staleBeforePointer={3,1,0,0,0,60,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&staleBeforePointer)==0xc0000008,108);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3DERR_INVALIDCALL,109);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==D3D_OK,110);
    require(IDirect3DDevice9_BeginScene(dev)==D3D_OK,111);
    verts[0].color=0x0016d62c;
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3DERR_INVALIDCALL,112);
    require(IDirect3DDevice9_SetFVF(dev,D3DFVF_XYZRHW|D3DFVF_DIFFUSE)==D3D_OK,113);
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3DERR_INVALIDCALL,114);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==D3D_OK,115);
    verts[1].x=11;
    verts[2].y=9;
    require(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,verts,20)==D3D_OK,116);
    require(IDirect3DDevice9_EndScene(dev)==D3D_OK,117);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,118);
    const DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE;
    IDirect3DVertexBuffer9 *vb=(IDirect3DVertexBuffer9 *)1, *stream=NULL;
    require(IDirect3DDevice9_CreateVertexBuffer(dev,59,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vb,NULL)==
            D3DERR_INVALIDCALL && !vb,120);
    require(IDirect3DDevice9_CreateVertexBuffer(dev,88,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_MANAGED,&vb,NULL)==
            D3DERR_INVALIDCALL && !vb,121);
    require(IDirect3DDevice9_CreateVertexBuffer(dev,88,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vb,NULL)==S_OK && vb,122);
    IDirect3DDevice9 *owner=NULL;
    require(IDirect3DVertexBuffer9_GetDevice(vb,&owner)==S_OK && owner==dev && IDirect3DDevice9_Release(owner)==2,123);
    require(IDirect3DVertexBuffer9_QueryInterface(vb,&IID_IDirect3DResource9,(void **)&identity)==S_OK &&
            (void *)identity==(void *)vb && IUnknown_Release(identity)==1,124);
    D3DVERTEXBUFFER_DESC desc;
    require(IDirect3DVertexBuffer9_GetType(vb)==D3DRTYPE_VERTEXBUFFER &&
            IDirect3DVertexBuffer9_GetDesc(vb,&desc)==S_OK && desc.Format==D3DFMT_VERTEXDATA &&
            desc.Type==D3DRTYPE_VERTEXBUFFER && desc.Size==88 && desc.FVF==fvf &&
            desc.Usage==D3DUSAGE_WRITEONLY && desc.Pool==D3DPOOL_DEFAULT,125);
    D3DPRESENT_PARAMETERS rejected=next;
    rejected.BackBufferWidth=0;
    require(IDirect3DDevice9_Reset(dev,&rejected)==D3DERR_INVALIDCALL && rejected.BackBufferWidth==0,126);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3D_OK,127);
    void *staging=NULL, *bad=(void *)1;
    require(IDirect3DVertexBuffer9_Unlock(vb)==D3DERR_INVALIDCALL,128);
    require(IDirect3DVertexBuffer9_Lock(vb,4,0,&bad,0)==D3DERR_INVALIDCALL && !bad,129);
    require(IDirect3DVertexBuffer9_Lock(vb,0,0,&staging,0)==S_OK && staging,130);
    require(IDirect3DVertexBuffer9_Lock(vb,0,0,&bad,0)==D3DERR_INVALIDCALL,131);
    struct vertex *const typed=(struct vertex *)((BYTE *)staging+28);
    for (UINT i=0;i<3;++i) {
        typed[i]=verts[i];
        typed[i].color=0x00f47f1f;
    }
    require(IDirect3DVertexBuffer9_Unlock(vb)==S_OK,132);
    const struct legacy_request_early invalid_vb={8,2,88,0x40000001u,0,88,1};
    const struct legacy_request_early invalid_address={8,2,88,0x40000000u,0,88,1};
    const struct legacy_request_early invalid_first={9,2,0x40000000u,8,UINT_MAX,0,0};
    require(GuiRequest(hwnd,0xffff0101u,3,&invalid_vb)==0xc0000008,133);
    require(GuiRequest(sibling,0xffff0101u,3,&invalid_address)==0xc0000008,134);
    require(GuiRequest(hwnd,0xffff0101u,3,&invalid_address)==0xc0000005,135);
    require(GuiRequest(hwnd,0xffff0101u,3,&invalid_first)==0xc000000d,136);
    require(IDirect3DDevice9_SetStreamSource(dev,0,vb,8,20)==S_OK,137);
    require(IDirect3DDevice9_SetStreamSource(dev,0,vb,2,20)==D3DERR_INVALIDCALL,138);
    require(IDirect3DDevice9_SetStreamSource(dev,0,(void *)1,8,20)==D3DERR_INVALIDCALL,139);
    UINT offset=0,stride=0;
    require(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)==S_OK &&
            stream==vb && offset==8 && stride==20 && IDirect3DVertexBuffer9_Release(stream)==1,140);
    require(IDirect3DVertexBuffer9_Release(vb)==0,141);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==D3D_OK,142);
    require(IDirect3DDevice9_BeginScene(dev)==D3D_OK,143);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,UINT_MAX,1)==D3DERR_INVALIDCALL,144);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,0,1)==D3DERR_INVALIDCALL,145);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,1,1)==S_OK,146);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,1,1)==S_OK,147);
    require(IDirect3DDevice9_EndScene(dev)==D3D_OK,148);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,149);
    require(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)==S_OK &&
            stream==vb && offset==8 && stride==20,150);
    require(IDirect3DVertexBuffer9_Lock(stream,0,88,&staging,0)==S_OK,151);
    for (UINT i=0;i<3;++i) ((struct vertex *)((BYTE *)staging+28))[i].color=0x00f0289b;
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==D3D_OK,152);
    require(IDirect3DDevice9_BeginScene(dev)==D3D_OK,153);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,1,1)==D3DERR_INVALIDCALL,154);
    require(IDirect3DVertexBuffer9_Unlock(stream)==S_OK,155);
    require(IDirect3DDevice9_DrawPrimitive(dev,D3DPT_TRIANGLELIST,1,1)==S_OK,156);
    require(IDirect3DDevice9_EndScene(dev)==D3D_OK,157);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==D3D_OK,158);
    // Detach preserves offset/stride while the app still owns the resource.
    require(IDirect3DDevice9_SetStreamSource(dev,0,NULL,0,0)==S_OK,159);
    IDirect3DVertexBuffer9 *none=(void *)1;
    require(IDirect3DDevice9_GetStreamSource(dev,0,&none,&offset,&stride)==S_OK &&
            !none && offset==8 && stride==20,160);
    require(IDirect3DDevice9_SetStreamSource(dev,0,stream,8,20)==S_OK,161);
    require(IDirect3DVertexBuffer9_Release(stream)==0,162);
    /* A second uploaded but unbound resource is retired on final external
     * Release rather than surviving until the entire renderer closes. */
    IDirect3DVertexBuffer9 *independent=NULL;
    require(IDirect3DDevice9_CreateVertexBuffer(dev,60,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&independent,NULL)==S_OK,166);
    require(IDirect3DVertexBuffer9_Lock(independent,0,0,&staging,0)==S_OK,167);
    require(IDirect3DVertexBuffer9_Unlock(independent)==S_OK,168);
    require(IDirect3DVertexBuffer9_Release(independent)==0,169);
    const struct legacy_request_early unbound_retired={8,2,60,0x40000001u,0,60,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&unbound_retired)==0xc0000008,170);
    require(IDirect3DDevice9_Reset(dev,&next)==D3D_OK,163);
    require(IDirect3DDevice9_GetStreamSource(dev,0,&none,&offset,&stride)==S_OK &&
            !none && !offset && !stride,164);
    const struct legacy_request_early vertex_retired={8,3,88,0x40000000u,0,88,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&vertex_retired)==0xc0000008,165);
    require(IDirect3DDevice9_Reset(dev,&next)==D3DERR_DEVICELOST,119);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3DERR_DEVICELOST,85);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0,1,0)==D3DERR_DEVICELOST,86);
    require(IDirect3DDevice9_BeginScene(dev)==D3DERR_DEVICELOST,87);
    require(IDirect3DDevice9_Release(dev)==0,88);
    struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct legacy_request stale={3,3,0,0,0,60,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&stale)==0xc0000008,89);
    ExitProcess(42);
}
