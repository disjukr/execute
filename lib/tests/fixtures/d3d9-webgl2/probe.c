#define COBJMACROS
#include <windows.h>
#include <initguid.h>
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
    require(IDirect3DDevice9_Reset(dev,&next)==D3DERR_DEVICELOST,119);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3DERR_DEVICELOST,85);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0,1,0)==D3DERR_DEVICELOST,86);
    require(IDirect3DDevice9_BeginScene(dev)==D3DERR_DEVICELOST,87);
    require(IDirect3DDevice9_Release(dev)==0,88);
    struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct legacy_request stale={3,2,0,0,0,60,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&stale)==0xc0000008,89);
    ExitProcess(42);
}
