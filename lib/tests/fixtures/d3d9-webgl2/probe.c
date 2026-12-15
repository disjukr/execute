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
static void wide_probe(IDirect3DDevice9 *dev,HWND hwnd,HWND sibling,D3DPRESENT_PARAMETERS pp)
{
    const DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE;
    struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    struct draw_fields { UINT offset; INT base; UINT min,count,start; };
    IDirect3DIndexBuffer9 *wide=NULL,*narrow=(void *)1,*bound=NULL;
    require(IDirect3DDevice9_CreateIndexBuffer(dev,14,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&narrow,NULL)==
            D3DERR_INVALIDCALL && !narrow,240);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,32,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&wide,NULL)==S_OK,241);
    D3DINDEXBUFFER_DESC desc;
    require(IDirect3DIndexBuffer9_GetDesc(wide,&desc)==S_OK && desc.Size==32 && desc.Format==D3DFMT_INDEX32 &&
            desc.Type==D3DRTYPE_INDEXBUFFER && desc.Pool==D3DPOOL_DEFAULT && desc.Usage==D3DUSAGE_WRITEONLY,242);
    IDirect3DDevice9 *owner=NULL;
    require(IDirect3DIndexBuffer9_GetDevice(wide,&owner)==S_OK && owner==dev && IDirect3DDevice9_Release(owner)==2,243);
    void *data=NULL;
    require(IDirect3DIndexBuffer9_Lock(wide,0,32,&data,0)==S_OK,244);
    const UINT input[]={0x10000,2,0,1,5,2,4,0xffffffff};
    for (UINT i=0;i<8;++i) ((UINT *)data)[i]=input[i];
    require(IDirect3DIndexBuffer9_Unlock(wide)==S_OK,245);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,32,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&narrow,NULL)==S_OK,246);
    require(IDirect3DIndexBuffer9_Lock(narrow,0,0,&data,0)==S_OK,247);
    require(IDirect3DIndexBuffer9_Unlock(narrow)==S_OK,248);
    const struct legacy_request cannot_narrow={11,1,32,0x60000000u,0,32,1};
    const struct legacy_request cannot_widen={14,1,32,0x60000001u,0,32,1};
    const struct legacy_request foreign={14,1,32,0x60000000u,0,32,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&cannot_narrow)==0xc0000008,249);
    require(GuiRequest(hwnd,0xffff0101u,3,&cannot_widen)==0xc0000008,250);
    require(GuiRequest(sibling,0xffff0101u,3,&foreign)==0xc0000008,251);
    require(GuiRequest(hwnd,0xffff0101u,3,&foreign)==0xc0000005,252);
    require(IDirect3DIndexBuffer9_Release(narrow)==0,253);

    IDirect3DVertexBuffer9 *vb=NULL,*stream=NULL;
    require(IDirect3DDevice9_CreateVertexBuffer(dev,128,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vb,NULL)==S_OK,254);
    require(IDirect3DVertexBuffer9_Lock(vb,0,0,&data,0)==S_OK,255);
    struct vertex { float x,y,z,rhw; D3DCOLOR color; };
    _Static_assert(sizeof(struct vertex)==20,"legacy SDK vertex");
    const struct vertex shape[]={
        {10,6,0,1,0x00ffe500},  // decoy: a DrawUP fallback would not match
        {0,0,0,1,0x0018e1ec},{5,0,0,1,0x0018e1ec},{0,5,0,1,0x0018e1ec},
        {10,0,0,1,0x0018e1ec},{10,6,0,1,0x0018e1ec},
    };
    for (UINT i=0;i<6;++i) ((struct vertex *)((BYTE *)data+8))[i]=shape[i];
    require(IDirect3DVertexBuffer9_Unlock(vb)==S_OK,256);
    require(IDirect3DDevice9_SetStreamSource(dev,0,vb,8,20)==S_OK && IDirect3DVertexBuffer9_Release(vb)==0,257);
    require(IDirect3DDevice9_SetIndices(dev,wide)==S_OK,258);
    require(IDirect3DDevice9_Reset(dev,&pp)==D3DERR_INVALIDCALL,259); // only the index has an external ref
    require(IDirect3DIndexBuffer9_Release(wide)==0,260);
    require(IDirect3DDevice9_SetFVF(dev,fvf)==S_OK && IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK,261);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,262);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK,263);
    const struct draw_fields outside={8,1,0,3,0xffffffffu};
    const struct legacy_request outside_payload={12,1,0x40000000u,0x60000000u,0,20,(UINT64)(UINT_PTR)&outside};
    require(GuiRequest(hwnd,0xffff0101u,3,&outside_payload)==0xc000000d,264);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,0,1)==D3DERR_INVALIDCALL,265);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,INT_MIN,0,3,1,1)==D3DERR_INVALIDCALL,266);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,1,1)==S_OK,267);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,1,1)==S_OK,268);
    require(IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,269);

    UINT offset=0,stride=0;
    require(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)==S_OK && stream==vb && offset==8 && stride==20,270);
    require(IDirect3DDevice9_SetStreamSource(dev,0,stream,28,20)==S_OK && IDirect3DVertexBuffer9_Release(stream)==0,271);
    require(IDirect3DDevice9_GetIndices(dev,&bound)==S_OK && bound==wide,272);
    require(IDirect3DIndexBuffer9_Lock(bound,0,0,&data,0)==S_OK,273);
    // A second full-width upload keeps the same public identity. The
    // additional sentinel is selected on one rejected GPU command only.
    ((UINT *)data)[3]=0xffffffffu;
    require(IDirect3DIndexBuffer9_Unlock(bound)==S_OK && IDirect3DIndexBuffer9_Release(bound)==0,274);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK &&
            IDirect3DDevice9_BeginScene(dev)==S_OK,275);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,2,4,3,1)==D3DERR_INVALIDCALL,276);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,2,4,4,1)==S_OK,277);
    require(IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,278);
    require(IDirect3DDevice9_Reset(dev,&pp)==S_OK,279);
    require(IDirect3DDevice9_GetIndices(dev,&bound)==S_OK && !bound,280);
    const struct legacy_request stale_wide={14,2,32,0x60000000u,0,32,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&stale_wide)==0xc0000008,281);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3DERR_DEVICELOST,282);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,32,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&bound,NULL)==
            D3DERR_DEVICELOST && !bound,283);
    require(IDirect3DDevice9_Release(dev)==0,284);
    ExitProcess(42);
}
static void strip_probe(IDirect3DDevice9 *dev,HWND hwnd,HWND sibling,D3DPRESENT_PARAMETERS pp,WCHAR mode)
{
    const DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE;
    const BOOL wide=mode=='S', enabled=mode!='t';
    const UINT index_width=wide ? 4 : 2, sentinel=wide ? 0xffffffffu : 0xffffu;
    struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    struct draw_fields { UINT offset; INT base; UINT min,count,start,primitives; };
    IDirect3DIndexBuffer9 *indices=NULL,*bound=NULL;
    IDirect3DVertexBuffer9 *vertices=NULL,*bound_vertices=NULL;
    require(IDirect3DDevice9_CreateIndexBuffer(dev,6*index_width,D3DUSAGE_WRITEONLY,
            wide ? D3DFMT_INDEX32 : D3DFMT_INDEX16,D3DPOOL_DEFAULT,&indices,NULL)==S_OK && indices,300);
    void *data=NULL;
    require(IDirect3DIndexBuffer9_Lock(indices,0,0,&data,0)==S_OK,301);
    const UINT input[]={sentinel,1,2,3,4,sentinel};
    for (UINT i=0;i<6;++i) {
        if (wide) ((UINT *)data)[i]=input[i];
        else ((WORD *)data)[i]=(WORD)input[i];
    }
    require(IDirect3DIndexBuffer9_Unlock(indices)==S_OK,302);
    require(IDirect3DDevice9_CreateVertexBuffer(dev,128,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vertices,NULL)==S_OK,303);
    require(IDirect3DVertexBuffer9_Lock(vertices,0,0,&data,0)==S_OK,304);
    struct vertex { float x,y,z,rhw; D3DCOLOR color; };
    _Static_assert(sizeof(struct vertex)==20,"legacy SDK vertex");
    const struct vertex shape[]={
        {10,0,0,1,0x00ff66cc}, /* decoy first and last slots prove signed base */
        {0,0,0,1,0x0018e1ec},{9,0,0,1,0x0018e1ec},{0,6,0,1,0x0018e1ec},{9,6,0,1,0x0018e1ec},
        {10,6,0,1,0x00ff66cc},
    };
    for (UINT i=0;i<6;++i) ((struct vertex *)((BYTE *)data+8))[i]=shape[i];
    require(IDirect3DVertexBuffer9_Unlock(vertices)==S_OK,305);
    require(IDirect3DDevice9_SetStreamSource(dev,0,vertices,28,20)==S_OK,306);
    require(IDirect3DDevice9_SetIndices(dev,indices)==S_OK,307);
    require(IDirect3DVertexBuffer9_Release(vertices)==0,308);
    require(IDirect3DDevice9_Reset(dev,&pp)==D3DERR_INVALIDCALL,309);
    require(IDirect3DIndexBuffer9_Release(indices)==0,310);
    require(IDirect3DDevice9_SetFVF(dev,fvf)==S_OK && IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK,311);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK &&
            IDirect3DDevice9_BeginScene(dev)==S_OK,312);
    const struct legacy_request protected_span={15,1,0x40000000u,0x60000000u,0,24,1};
    if (!enabled) {
        require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,1,2)==D3DERR_NOTAVAILABLE,313);
        require(GuiRequest(hwnd,0xffff0101u,3,&protected_span)==0xc00000bb,314);
        require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,1,4,1,1)==S_OK,315);
        require(IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Release(dev)==0,316);
        ExitProcess(42);
    }
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,3,2)==D3DERR_INVALIDCALL,317);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,1,0)==D3DERR_INVALIDCALL,318);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,1,UINT_MAX)==D3DERR_INVALIDCALL,319);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,INT_MIN,1,4,1,2)==D3DERR_INVALIDCALL,320);
    // A complete span with a restart sentinel in its final element must
    // fail before WebGL2 can silently terminate the strip.
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,2,2)==D3DERR_INVALIDCALL,321);
    require(GuiRequest(hwnd,0xffff0101u,3,&protected_span)==0xc0000005,322);
    require(GuiRequest(sibling,0xffff0101u,3,&protected_span)==0xc0000008,323);
    const struct legacy_request stale_ib={15,1,0x40000000u,0x60000001u,0,24,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&stale_ib)==0xc0000008,324);
    const struct draw_fields huge={28,-1,1,4,1,17};
    const struct legacy_request huge_count={15,1,0x40000000u,0x60000000u,0,24,(UINT64)(UINT_PTR)&huge};
    require(GuiRequest(hwnd,0xffff0101u,3,&huge_count)==0xc000000d,325);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,1,2)==S_OK,326);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,-1,1,4,1,2)==S_OK,327);
    require(IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,328);
    UINT offset=0,stride=0;
    require(IDirect3DDevice9_GetStreamSource(dev,0,&bound_vertices,&offset,&stride)==S_OK && bound_vertices==vertices &&
            offset==28 && stride==20 && IDirect3DVertexBuffer9_Release(bound_vertices)==0,329);
    require(IDirect3DDevice9_GetIndices(dev,&bound)==S_OK && bound==indices && IDirect3DIndexBuffer9_Release(bound)==0,330);
    require(IDirect3DDevice9_Reset(dev,&pp)==S_OK,331);
    const struct legacy_request retired={15,2,0x40000000u,0x60000000u,0,24,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&retired)==0xc0000008,332);
    require(IDirect3DDevice9_GetIndices(dev,&bound)==S_OK && !bound,333);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3DERR_DEVICELOST,334);
    require(IDirect3DDevice9_Reset(dev,&pp)==D3DERR_DEVICELOST && IDirect3DDevice9_Release(dev)==0,335);
    ExitProcess(42);
}
static void scissor_probe(IDirect3DDevice9 *dev,HWND hwnd,HWND sibling,D3DPRESENT_PARAMETERS pp,BOOL enabled)
{
    struct request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct request denied={16,1,20,0,0,20,1};
    RECT actual={1,2,3,4};
    const RECT upper={INT_MIN,0,4,3}, lower={5,3,INT_MAX,INT_MAX}, inside={2,1,8,5}, empty={8,2,3,5};
    DWORD state=99;
    if (!enabled) {
        require(IDirect3DDevice9_GetScissorRect(dev,&actual)==D3DERR_NOTAVAILABLE && actual.left==1,340);
        require(IDirect3DDevice9_SetScissorRect(dev,&upper)==D3DERR_NOTAVAILABLE,341);
        require(IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,TRUE)==D3DERR_NOTAVAILABLE,342);
        require(IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&state)==D3DERR_NOTAVAILABLE && state==99,343);
        require(GuiRequest(hwnd,0xffff0101u,3,&denied)==0xc00000bb,344);
        require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x000000ff,1,0)==S_OK &&
                IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,345);
        require(IDirect3DDevice9_Release(dev)==0,346);
        ExitProcess(42);
    }
    require(IDirect3DDevice9_GetScissorRect(dev,NULL)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_SetScissorRect(dev,NULL)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,NULL)==D3DERR_INVALIDCALL,347);
    require(IDirect3DDevice9_GetScissorRect(dev,&actual)==S_OK && !actual.left && !actual.top &&
            actual.right==11 && actual.bottom==7,348);
    require(IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&state)==S_OK && !state,349);
    require(GuiRequest(sibling,0xffff0101u,3,&denied)==0xc0000008,350);
    require(GuiRequest(hwnd,0xffff0101u,3,&denied)==0xc0000005,351);
    const struct { UINT enabled; RECT rect; } bad_bool={2,upper};
    const struct request invalid={16,1,20,0,0,20,(UINT64)(UINT_PTR)&bad_bool};
    require(GuiRequest(hwnd,0xffff0101u,3,&invalid)==0xc000000d,352);

    const DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE;
    IDirect3DVertexBuffer9 *vertices=NULL;
    IDirect3DIndexBuffer9 *indices=NULL;
    void *data=NULL;
    struct vertex { float x,y,z,rhw; D3DCOLOR color; };
    const struct vertex shape[]={
        {0,0,0,1,0x0018e1ec},{9,0,0,1,0x0018e1ec},{0,6,0,1,0x0018e1ec},{9,6,0,1,0x0018e1ec},
    };
    require(IDirect3DDevice9_CreateVertexBuffer(dev,sizeof(shape),D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vertices,NULL)==S_OK &&
            IDirect3DVertexBuffer9_Lock(vertices,0,0,&data,0)==S_OK,353);
    for (UINT i=0;i<4;++i) ((struct vertex *)data)[i]=shape[i];
    require(IDirect3DVertexBuffer9_Unlock(vertices)==S_OK &&
            IDirect3DDevice9_SetStreamSource(dev,0,vertices,0,20)==S_OK,354);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,8,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&indices,NULL)==S_OK &&
            IDirect3DIndexBuffer9_Lock(indices,0,0,&data,0)==S_OK,355);
    for (WORD i=0;i<4;++i) ((WORD *)data)[i]=i;
    require(IDirect3DIndexBuffer9_Unlock(indices)==S_OK && IDirect3DDevice9_SetIndices(dev,indices)==S_OK,356);
    require(IDirect3DDevice9_SetFVF(dev,fvf)==S_OK && IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK,357);
    require(IDirect3DDevice9_SetScissorRect(dev,&upper)==S_OK && IDirect3DDevice9_GetScissorRect(dev,&actual)==S_OK &&
            actual.left==INT_MIN && !actual.top && actual.right==4 && actual.bottom==3,358);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,359);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,17)==S_OK &&
            IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&state)==S_OK && state==17,360);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,3,0,1)==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,361);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,FALSE)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,362);
    require(IDirect3DDevice9_SetScissorRect(dev,&lower)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,TRUE)==S_OK,363);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,0,0,4,0,2)==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,364);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,FALSE)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,365);
    require(IDirect3DDevice9_SetScissorRect(dev,&inside)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,TRUE)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x000000ff,1,0)==S_OK,366);
    require(IDirect3DDevice9_SetScissorRect(dev,&empty)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ffffff,1,0)==S_OK &&
            IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,367);
    require(IDirect3DDevice9_Reset(dev,&pp)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetScissorRect(dev,&actual)==S_OK && actual.left==8 && actual.right==3,368);
    require(IDirect3DVertexBuffer9_Release(vertices)==0 && IDirect3DIndexBuffer9_Release(indices)==0,369);
    pp.BackBufferWidth=13; pp.BackBufferHeight=9;
    require(IDirect3DDevice9_Reset(dev,&pp)==S_OK,370);
    require(IDirect3DDevice9_GetScissorRect(dev,&actual)==S_OK && !actual.left && !actual.top &&
            actual.right==13 && actual.bottom==9 &&
            IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&state)==S_OK && !state,371);
    require(GuiRequest(hwnd,0xffff0101u,3,&denied)==0xc0000008,372); // stale backbuffer
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x0018e1ec,1,0)==S_OK &&
            IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,373);
    require(IDirect3DDevice9_SetScissorRect(dev,&inside)==D3DERR_DEVICELOST,374);
    require(IDirect3DDevice9_Release(dev)==0,375);
    ExitProcess(42);
}
static BOOL viewport_matches(const D3DVIEWPORT9 *a,const D3DVIEWPORT9 *b)
{
    return a->X==b->X && a->Y==b->Y && a->Width==b->Width && a->Height==b->Height &&
        a->MinZ==b->MinZ && a->MaxZ==b->MaxZ;
}
static void viewport_probe(IDirect3DDevice9 *dev,HWND hwnd,HWND sibling,D3DPRESENT_PARAMETERS pp,BOOL enabled)
{
    const D3DVIEWPORT9 full={0,0,11,7,0,1}, clip={4,1,4,4,0,1}, reset={0,0,19,13,0,1};
    struct request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct request protect={17,1,16,0,0,16,1};
    D3DVIEWPORT9 result={1,2,3,4,0,1};
    if (!enabled) {
        require(IDirect3DDevice9_GetViewport(dev,&result)==D3DERR_NOTAVAILABLE && result.X==1,380);
        require(IDirect3DDevice9_SetViewport(dev,&clip)==D3DERR_NOTAVAILABLE,381);
        require(GuiRequest(hwnd,0xffff0101u,3,&protect)==0xc00000bb,382);
        require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x000000ff,1,0)==S_OK &&
                IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,383);
        require(IDirect3DDevice9_Release(dev)==0,384);
        ExitProcess(42);
    }
    require(IDirect3DDevice9_SetViewport(dev,NULL)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetViewport(dev,NULL)==D3DERR_INVALIDCALL,385);
    require(IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&full),386);
    const D3DVIEWPORT9 zero={4,1,0,4,0,1}, unrepresentable={UINT_MAX,0,1,7,0,1},
        outside={4,1,8,4,0,1}, depth={4,1,4,4,0.25f,0.75f};
    require(IDirect3DDevice9_SetViewport(dev,&zero)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_SetViewport(dev,&unrepresentable)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_SetViewport(dev,&outside)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_SetViewport(dev,&depth)==D3DERR_NOTAVAILABLE,387);
    require(GuiRequest(sibling,0xffff0101u,3,&protect)==0xc0000008,388);
    require(GuiRequest(hwnd,0xffff0101u,3,&protect)==0xc0000005,389);
    const UINT out_of_bounds[]={UINT_MAX-1u,1,8,4};
    const struct request invalid={17,1,16,0,0,16,(UINT64)(UINT_PTR)out_of_bounds};
    require(GuiRequest(hwnd,0xffff0101u,3,&invalid)==0xc000000d,390);
    require(IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&full),391);
    const DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE;
    IDirect3DVertexBuffer9 *vertices=NULL;
    IDirect3DIndexBuffer9 *indices=NULL;
    void *data=NULL;
    struct vertex { float x,y,z,rhw; D3DCOLOR color; };
    const struct vertex shape[]={
        {0,0,0,1,0x0018e1ec},{10,0,0,1,0x0018e1ec},{0,6,0,1,0x0018e1ec},{10,6,0,1,0x0018e1ec},
        {0,0,0,1,0x0000ff00},{10,0,0,1,0x0000ff00},{0,6,0,1,0x0000ff00},{10,6,0,1,0x0000ff00},
    };
    require(IDirect3DDevice9_CreateVertexBuffer(dev,sizeof(shape),D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vertices,NULL)==S_OK &&
            IDirect3DVertexBuffer9_Lock(vertices,0,0,&data,0)==S_OK,392);
    for (UINT i=0;i<sizeof(shape)/sizeof(shape[0]);++i) ((struct vertex *)data)[i]=shape[i];
    require(IDirect3DVertexBuffer9_Unlock(vertices)==S_OK &&
            IDirect3DDevice9_SetStreamSource(dev,0,vertices,0,20)==S_OK,393);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,8,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&indices,NULL)==S_OK &&
            IDirect3DIndexBuffer9_Lock(indices,0,0,&data,0)==S_OK,394);
    for (WORD i=0;i<4;++i) ((WORD *)data)[i]=i;
    require(IDirect3DIndexBuffer9_Unlock(indices)==S_OK && IDirect3DDevice9_SetIndices(dev,indices)==S_OK,395);
    require(IDirect3DDevice9_SetFVF(dev,fvf)==S_OK && IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK,396);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK &&
            IDirect3DDevice9_SetViewport(dev,&clip)==S_OK &&
            IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&clip),397);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,3,0,1)==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,398);

    const RECT blue_rect={6,0,10,3}, strip_rect={4,3,6,7};
    require(IDirect3DDevice9_SetViewport(dev,&full)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK &&
            IDirect3DDevice9_SetViewport(dev,&clip)==S_OK,399);
    require(IDirect3DDevice9_SetScissorRect(dev,&blue_rect)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,D3DRS_SCISSORTESTENABLE,TRUE)==S_OK &&
            IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x000000ff,1,0)==S_OK &&
            IDirect3DDevice9_SetScissorRect(dev,&strip_rect)==S_OK,400);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,0,0,4,0,2)==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,401);
    // Browser dispatches genuine WM_SIZE (not a device Reset). Existing
    // backbuffer dimensions and current viewport are retained until Reset.
    MSG msg;
    while (!resized) {
        require(GetMessageW(&msg,NULL,0,0)>0,402);
        DispatchMessageW(&msg);
    }
    RECT client;
    require(GetClientRect(hwnd,&client) && client.right==19 && client.bottom==13 &&
            IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&clip),403);
    RECT retained_scissor;
    DWORD scissor_enabled=0;
    require(IDirect3DDevice9_GetScissorRect(dev,&retained_scissor)==S_OK &&
            retained_scissor.left==strip_rect.left && retained_scissor.top==strip_rect.top &&
            retained_scissor.right==strip_rect.right && retained_scissor.bottom==strip_rect.bottom &&
            IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&scissor_enabled)==S_OK &&
            scissor_enabled==TRUE,410);
    /* Present uses DISCARD, so reinitialize under the same retained clip
     * before drawing. Clear to cyan again: only the draw can make it green. */
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x0018e1ec,1,0)==S_OK &&
            IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLESTRIP,4,0,4,0,2)==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,411);
    require(IDirect3DDevice9_SetViewport(dev,&reset)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_Reset(dev,&pp)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&clip),404);
    require(IDirect3DVertexBuffer9_Release(vertices)==0 && IDirect3DIndexBuffer9_Release(indices)==0,405);
    pp.BackBufferWidth=pp.BackBufferHeight=0;
    require(IDirect3DDevice9_Reset(dev,&pp)==S_OK && pp.BackBufferWidth==19 && pp.BackBufferHeight==13 &&
            IDirect3DDevice9_GetViewport(dev,&result)==S_OK && viewport_matches(&result,&reset),406);
    require(GuiRequest(hwnd,0xffff0101u,3,&protect)==0xc0000008,407);
    require(IDirect3DDevice9_GetScissorRect(dev,&retained_scissor)==S_OK &&
            !retained_scissor.left && !retained_scissor.top && retained_scissor.right==19 &&
            retained_scissor.bottom==13 &&
            IDirect3DDevice9_GetRenderState(dev,D3DRS_SCISSORTESTENABLE,&scissor_enabled)==S_OK &&
            !scissor_enabled,412);
    /* Force the new viewport to do work: this triangle is entirely beyond
     * the old 11x7 target horizontally and outside either old clip. */
    const struct vertex newly_exposed[]={
        {11,6,0,1,0x00ff00ff},{18,6,0,1,0x00ff00ff},{18,12,0,1,0x00ff00ff},
    };
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x0018e1ec,1,0)==S_OK &&
            IDirect3DDevice9_SetFVF(dev,fvf)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK &&
            IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,newly_exposed,sizeof(newly_exposed[0]))==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK && IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,408);
    require(IDirect3DDevice9_SetViewport(dev,&clip)==D3DERR_DEVICELOST &&
            IDirect3DDevice9_Release(dev)==0,409);
    ExitProcess(42);
}
static void color_write_draw(IDirect3DDevice9 *dev,D3DCOLOR color)
{
    const struct { float x,y,z,rhw; DWORD color; } triangle[]={{0,0,0,1,color},{8,0,0,1,color},{0,6,0,1,color}};
    require(IDirect3DDevice9_SetFVF(dev,D3DFVF_XYZRHW|D3DFVF_DIFFUSE)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK &&
            IDirect3DDevice9_BeginScene(dev)==S_OK &&
            IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLELIST,1,triangle,sizeof(triangle[0]))==S_OK &&
            IDirect3DDevice9_EndScene(dev)==S_OK,410);
}
static void color_write_present(IDirect3DDevice9 *dev)
{
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,411);
}
static void color_write_clear(IDirect3DDevice9 *dev,D3DCOLOR color)
{
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,color,1,0)==S_OK,412);
}
static void color_write_probe(IDirect3DDevice9 *dev,HWND hwnd,D3DPRESENT_PARAMETERS pp,BOOL enabled)
{
    const D3DRENDERSTATETYPE state=D3DRS_COLORWRITEENABLE;
    const DWORD rb=D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_BLUE;
    DWORD mask=99;
    if (!enabled) {
        require(IDirect3DDevice9_GetRenderState(dev,state,&mask)==D3DERR_NOTAVAILABLE && mask==99 &&
                IDirect3DDevice9_SetRenderState(dev,state,rb)==D3DERR_NOTAVAILABLE,413);
        color_write_clear(dev,0x000a141e);
        color_write_draw(dev,0x20be8c5a);
        color_write_present(dev);
        require(IDirect3DDevice9_Release(dev)==0,414);
        ExitProcess(42);
    }
    require(IDirect3DDevice9_GetRenderState(dev,state,&mask)==S_OK && mask==15,415);
    require(IDirect3DDevice9_SetRenderState(dev,state,rb)==S_OK &&
            IDirect3DDevice9_SetRenderState(dev,state,0x10)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetRenderState(dev,state,&mask)==S_OK && mask==rb,416);
    color_write_clear(dev,0x000a141e);
    color_write_draw(dev,0x20be8c5a);
    color_write_present(dev);
    const DWORD alpha=D3DCOLORWRITEENABLE_ALPHA;
    require(IDirect3DDevice9_SetRenderState(dev,state,alpha)==S_OK,417);
    D3DPRESENT_PARAMETERS invalid=pp;
    invalid.BackBufferCount=2;
    require(IDirect3DDevice9_Reset(dev,&invalid)==D3DERR_INVALIDCALL &&
            IDirect3DDevice9_GetRenderState(dev,state,&mask)==S_OK && mask==alpha,418);
    color_write_clear(dev,0x000a141e);
    color_write_draw(dev,0xfaff00ff);
    color_write_present(dev);
    require(IDirect3DDevice9_SetRenderState(dev,state,0)==S_OK,419);
    color_write_clear(dev,0x40112233);
    color_write_draw(dev,0xffa4b5c6);
    require(IDirect3DDevice9_GetRenderState(dev,state,&mask)==S_OK && !mask,420);
    color_write_present(dev);
    require(IDirect3DDevice9_Reset(dev,&pp)==S_OK &&
            IDirect3DDevice9_GetRenderState(dev,state,&mask)==S_OK && mask==15,421);
    const struct { UINT mode,target,mask,reserved; } old_target={1,1,0,0};
    require(GuiRequest(hwnd,0xffff0101u,4,&old_target)==0xc0000008,422);
    color_write_clear(dev,0x000a141e);
    color_write_draw(dev,0x20be8c5a);
    color_write_present(dev);
    mask=99;
    require(IDirect3DDevice9_GetRenderState(dev,state,&mask)==D3DERR_DEVICELOST && mask==99,423);
    require(IDirect3DDevice9_GetRenderState(dev,state,&mask)==D3DERR_DEVICELOST && mask==99 &&
            IDirect3DDevice9_SetRenderState(dev,state,rb)==D3DERR_DEVICELOST &&
            IDirect3DDevice9_Release(dev)==0,424);
    ExitProcess(42);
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
    require(IDirect3DDevice9_GetSoftwareVertexProcessing(dev),58);
    require(IDirect3DDevice9_SetSoftwareVertexProcessing(dev,FALSE)==D3D_OK &&
            !IDirect3DDevice9_GetSoftwareVertexProcessing(dev),58);
    require(IDirect3DDevice9_SetSoftwareVertexProcessing(dev,TRUE)==D3D_OK,58);
    require(IDirect3D9_Release(d3d)==1,59);
    if (GetCommandLineW()[0]=='w') wide_probe(dev,hwnd,sibling,pp);
    const WCHAR mode=GetCommandLineW()[0];
    if (mode=='m' || mode=='M') color_write_probe(dev,hwnd,pp,mode=='m');
    if (mode=='v' || mode=='V') viewport_probe(dev,hwnd,sibling,pp,mode=='v');
    if (mode=='c' || mode=='d') scissor_probe(dev,hwnd,sibling,pp,mode=='c');
    if (mode=='s' || mode=='S' || mode=='t') strip_probe(dev,hwnd,sibling,pp,mode);
    if (GetCommandLineW()[0]=='?') {
        IDirect3DIndexBuffer9 *buffer=(void *)1;
        require(IDirect3DDevice9_CreateIndexBuffer(dev,12,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&buffer,NULL)==
                D3DERR_NOTAVAILABLE && !buffer,285);
        struct { UINT command,resource,width,height,color,bytes; UINT64 address; }
                missing_provider={14,1,12,0,0,12,1};
        require(GuiRequest(hwnd,0xffff0101u,3,&missing_provider)==0xc00000bb,288);
        require(IDirect3DDevice9_CreateIndexBuffer(dev,6,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&buffer,NULL)==
                S_OK && buffer && IDirect3DIndexBuffer9_Release(buffer)==0,286);
        require(IDirect3DDevice9_Release(dev)==0,287);
        ExitProcess(42);
    }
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
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,0)==D3DERR_INVALIDCALL,72);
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
            S_OK && vb && IDirect3DVertexBuffer9_Release(vb)==0,121);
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
    require(IDirect3DVertexBuffer9_Lock(vb,4,85,&bad,0)==D3DERR_INVALIDCALL && !bad,129);
    require(IDirect3DVertexBuffer9_Lock(vb,0,0,&staging,0)==S_OK && staging,130);
    require(IDirect3DVertexBuffer9_Lock(vb,4,4,&bad,0)==S_OK && bad==(BYTE *)staging+4 &&
            IDirect3DVertexBuffer9_Unlock(vb)==S_OK,131);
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
    // The active device generation is now 3. Reuse the same HWND for
    // a real INDEX16 drawing path, independent of the DrawPrimitiveUP probe.
    IDirect3DIndexBuffer9 *ib=(void *)1, *bound_indices=NULL;
    require(IDirect3DDevice9_CreateIndexBuffer(dev,14,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&ib,NULL)==
            D3DERR_INVALIDCALL && !ib,171);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,13,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&ib,NULL)==
            D3DERR_INVALIDCALL && !ib,172);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,14,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&ib,NULL)==S_OK && ib,173);
    require(IDirect3DIndexBuffer9_QueryInterface(ib,&IID_IDirect3DVertexBuffer9,(void **)&identity)==E_NOINTERFACE && !identity,174);
    require(IDirect3DIndexBuffer9_QueryInterface(ib,&IID_IDirect3DResource9,(void **)&identity)==S_OK &&
            (void *)identity==(void *)ib && IUnknown_Release(identity)==1,175);
    D3DINDEXBUFFER_DESC index_desc;
    require(IDirect3DIndexBuffer9_GetType(ib)==D3DRTYPE_INDEXBUFFER &&
            IDirect3DIndexBuffer9_GetDesc(ib,&index_desc)==S_OK && index_desc.Format==D3DFMT_INDEX16 &&
            index_desc.Type==D3DRTYPE_INDEXBUFFER && index_desc.Size==14 && index_desc.Pool==D3DPOOL_DEFAULT &&
            index_desc.Usage==D3DUSAGE_WRITEONLY,176);
    require(IDirect3DIndexBuffer9_GetDevice(ib,&owner)==S_OK && owner==dev && IDirect3DDevice9_Release(owner)==2,177);
    require(IDirect3DIndexBuffer9_Lock(ib,0,0,&staging,0)==S_OK,178);
    const WORD first_indices[]={0xffff,2,0,1,3,1,2};
    for (UINT i=0;i<7;++i) ((WORD *)staging)[i]=first_indices[i];
    require(IDirect3DIndexBuffer9_Unlock(ib)==S_OK,179);
    require(IDirect3DDevice9_CreateVertexBuffer(dev,128,D3DUSAGE_WRITEONLY,fvf,D3DPOOL_DEFAULT,&vb,NULL)==S_OK,180);
    require(IDirect3DVertexBuffer9_Lock(vb,0,0,&staging,0)==S_OK,181);
    struct vertex *indexed_vertices=(struct vertex *)((BYTE *)staging+8);
    const struct vertex shape[]={
        {18,10,0,1,0x00ffe500},  // decoy: a non-indexed fallback would draw it
        {0,0,0,1,0x0018e1ec},{11,0,0,1,0x0018e1ec},{0,9,0,1,0x0018e1ec},
        {18,0,0,1,0x0018e1ec},{18,10,0,1,0x0018e1ec},
    };
    for (UINT i=0;i<6;++i) indexed_vertices[i]=shape[i];
    require(IDirect3DVertexBuffer9_Unlock(vb)==S_OK,182);
    require(IDirect3DDevice9_SetStreamSource(dev,0,vb,8,20)==S_OK,183);
    require(IDirect3DDevice9_SetIndices(dev,(void *)vb)==D3DERR_INVALIDCALL,184);
    require(IDirect3DDevice9_SetIndices(dev,ib)==S_OK,185);
    require(IDirect3DVertexBuffer9_Release(vb)==0,186);
    rejected=next;
    rejected.BackBufferHeight=0;
    // At this point the only COM buffer ref is the index buffer, so this
    // independently checks that it prevents Reset. The stream pin alone doesn't.
    require(IDirect3DDevice9_Reset(dev,&rejected)==D3DERR_INVALIDCALL && !rejected.BackBufferHeight,187);
    require(IDirect3DIndexBuffer9_Release(ib)==0,188);

    const struct legacy_request_early forged_index={12,3,0x40000002u,0x60000001u,0,20,1};
    const struct legacy_request_early protected_range={12,3,0x40000002u,0x60000000u,0,20,1};
    const struct legacy_request_early swapped_types={12,3,0x60000000u,0x40000002u,0,20,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&forged_index)==0xc0000008,189);
    require(GuiRequest(sibling,0xffff0101u,3,&protected_range)==0xc0000008,190);
    require(GuiRequest(hwnd,0xffff0101u,3,&protected_range)==0xc0000005,191);
    require(GuiRequest(hwnd,0xffff0101u,3,&swapped_types)==0xc000000d,192);
    const struct { UINT offset; INT base; UINT min,count,start; } invalid_metadata={8,1,0,3,UINT_MAX};
    const struct legacy_request_early huge_start={12,3,0x40000002u,0x60000000u,0,20,(UINT64)(UINT_PTR)&invalid_metadata};
    require(GuiRequest(hwnd,0xffff0101u,3,&huge_start)==0xc000000d,230);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,193);
    require(IDirect3DDevice9_SetFVF(dev,fvf)==S_OK,194);
    require(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)==S_OK,195);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK,196);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,UINT_MAX,1)==D3DERR_INVALIDCALL,197);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,INT_MIN,0,3,1,1)==D3DERR_INVALIDCALL,198);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,0,1)==D3DERR_INVALIDCALL,199);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,1,1)==S_OK,200);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,1,0,3,1,1)==S_OK,201);
    require(IDirect3DDevice9_EndScene(dev)==S_OK,202);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,203);

    require(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)==S_OK && stream==vb && offset==8 && stride==20,204);
    require(IDirect3DDevice9_SetStreamSource(dev,0,stream,28,20)==S_OK,205);
    require(IDirect3DVertexBuffer9_Release(stream)==0,206);
    require(IDirect3DDevice9_GetIndices(dev,&bound_indices)==S_OK && bound_indices==ib,207);
    require(IDirect3DIndexBuffer9_Lock(bound_indices,0,14,&staging,0)==S_OK,208);
    ((WORD *)staging)[4]=5;
    ((WORD *)staging)[5]=2;
    ((WORD *)staging)[6]=4;
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x00ff0000,1,0)==S_OK,209);
    require(IDirect3DDevice9_BeginScene(dev)==S_OK,210);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,2,4,4,1)==D3DERR_INVALIDCALL,211);
    require(IDirect3DIndexBuffer9_Unlock(bound_indices)==S_OK,212);
    require(IDirect3DDevice9_SetIndices(dev,NULL)==S_OK,213);
    require(IDirect3DDevice9_GetIndices(dev,&ib)==S_OK && !ib,214);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,2,4,4,1)==D3DERR_INVALIDCALL,215);
    require(IDirect3DDevice9_SetIndices(dev,bound_indices)==S_OK,216);
    require(IDirect3DIndexBuffer9_Release(bound_indices)==0,217);
    require(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,-1,2,4,4,1)==S_OK,218);
    require(IDirect3DDevice9_EndScene(dev)==S_OK,219);
    require(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)==S_OK,220);

    IDirect3DIndexBuffer9 *temporary=NULL;
    require(IDirect3DDevice9_CreateIndexBuffer(dev,6,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&temporary,NULL)==S_OK,221);
    require(IDirect3DIndexBuffer9_Lock(temporary,0,0,&staging,0)==S_OK,222);
    require(IDirect3DIndexBuffer9_Unlock(temporary)==S_OK,223);
    require(IDirect3DIndexBuffer9_Release(temporary)==0,224);
    const struct legacy_request_early retired_index={11,3,6,0x60000001u,0,6,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&retired_index)==0xc0000008,225);
    require(IDirect3DDevice9_Reset(dev,&next)==D3D_OK,226);
    require(IDirect3DDevice9_GetIndices(dev,&ib)==S_OK && !ib,227);
    const struct legacy_request_early retired_pair={12,4,0x40000002u,0x60000000u,0,20,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&retired_pair)==0xc0000008,228);
    require(IDirect3DDevice9_Reset(dev,&next)==D3DERR_DEVICELOST,119);
    require(IDirect3DDevice9_CreateIndexBuffer(dev,14,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&ib,NULL)==
            D3DERR_DEVICELOST && !ib,229);
    require(IDirect3DDevice9_TestCooperativeLevel(dev)==D3DERR_DEVICELOST,85);
    require(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0,1,0)==D3DERR_DEVICELOST,86);
    require(IDirect3DDevice9_BeginScene(dev)==D3DERR_DEVICELOST,87);
    require(IDirect3DDevice9_Release(dev)==0,88);
    struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
    const struct legacy_request stale={3,4,0,0,0,60,1};
    require(GuiRequest(hwnd,0xffff0101u,3,&stale)==0xc0000008,89);
    ExitProcess(42);
}
