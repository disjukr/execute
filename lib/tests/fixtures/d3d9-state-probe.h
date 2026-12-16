static void check_d3d9_diagnostics(HMODULE module)
{
    int (WINAPI *begin)(D3DCOLOR,LPCWSTR)=(void *)GetProcAddress(module,"D3DPERF_BeginEvent");
    int (WINAPI *end)(void)=(void *)GetProcAddress(module,"D3DPERF_EndEvent");
    void (WINAPI *mute)(void)=(void *)GetProcAddress(module,"DebugSetMute");
    IUnknown *(WINAPI *validator)(void)=(void *)GetProcAddress(module,"Direct3DShaderValidatorCreate9");
    if (!begin || !end || !mute || !validator || !GetProcAddress(module,"D3DPERF_SetOptions") ||
        !GetProcAddress(module,"D3DPERF_SetRegion") || !GetProcAddress(module,"D3DPERF_SetMarker") ||
        !GetProcAddress(module,"D3DPERF_GetStatus") || !GetProcAddress(module,"D3DPERF_QueryRepeatFrame"))
        ExitProcess(1013);
    mute();
    if (begin(0,L"scene")!=0 || begin(0,L"draw")!=1 || end()!=1 || end()!=0) ExitProcess(1014);
    IUnknown *object=validator();
    if (!object || !IUnknown_AddRef(object)) ExitProcess(1015);
    IUnknown_Release(object);
    IUnknown_Release(object);
}

static void check_d3d9_buffer_identity(IDirect3DDevice9 *dev)
{
    IDirect3DVertexBuffer9 *buffers[273];
    for (UINT i=0;i<ARRAYSIZE(buffers);++i)
        if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,32,0,0,D3DPOOL_MANAGED,&buffers[i],NULL)))
            ExitProcess(1010);
    /* Force bucket collisions and remove both older and newer objects. */
    for (UINT i=0;i<ARRAYSIZE(buffers);++i) {
        UINT j=(i*83)%ARRAYSIZE(buffers);
        if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,buffers[j],0,16)) ||
            IDirect3DDevice9_SetIndices(dev,(IDirect3DIndexBuffer9 *)buffers[j])!=D3DERR_INVALIDCALL ||
            IDirect3DVertexBuffer9_Release(buffers[j]) ||
            IDirect3DDevice9_SetStreamSource(dev,0,buffers[j],0,16)!=D3DERR_INVALIDCALL)
            ExitProcess(1011);
    }
    if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,NULL,0,0)) ||
        IDirect3DDevice9_SetIndices(dev,(IDirect3DIndexBuffer9 *)(UINT_PTR)1)!=D3DERR_INVALIDCALL)
        ExitProcess(1012);
}

static void check_d3d9_state(IDirect3DDevice9 *dev)
{
    DWORD value;
    D3DMATRIX matrix;
    D3DMATERIAL9 input={.Diffuse={.r=0.25f,.a=1.0f},.Power=7.0f},output;
    if (FAILED(IDirect3DDevice9_GetTextureStageState(dev,0,D3DTSS_COLOROP,&value)) || value!=D3DTOP_MODULATE ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,2,D3DTSS_COLOROP,&value)) || value!=D3DTOP_DISABLE ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,6,D3DTSS_TEXCOORDINDEX,&value)) || value!=6 ||
        FAILED(IDirect3DDevice9_GetTransform(dev,D3DTS_TEXTURE1,&matrix)) || matrix._11!=1 || matrix._42!=0 ||
        FAILED(IDirect3DDevice9_GetSamplerState(dev,0,D3DSAMP_MAGFILTER,&value)) || value!=D3DTEXF_POINT ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZFUNC,&value)) || value!=D3DCMP_LESSEQUAL ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CCW)
        ExitProcess(960);
    if (FAILED(IDirect3DDevice9_SetSamplerState(dev,D3DVERTEXTEXTURESAMPLER0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) ||
        FAILED(IDirect3DDevice9_GetSamplerState(dev,D3DVERTEXTEXTURESAMPLER0,D3DSAMP_MAGFILTER,&value)) ||
        value!=D3DTEXF_LINEAR || FAILED(IDirect3DDevice9_GetSamplerState(dev,0,D3DSAMP_MAGFILTER,&value)) ||
        value!=D3DTEXF_POINT || SUCCEEDED(IDirect3DDevice9_GetSamplerState(dev,40,D3DSAMP_MAGFILTER,&value)) ||
        FAILED(IDirect3DDevice9_SetTextureStageState(dev,0,D3DTSS_COLOROP,D3DTOP_MODULATE2X)) ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,0,D3DTSS_COLOROP,&value)) || value!=D3DTOP_MODULATE2X ||
        FAILED(IDirect3DDevice9_SetMaterial(dev,&input)) || FAILED(IDirect3DDevice9_GetMaterial(dev,&output)) ||
        output.Power!=7.0f || output.Diffuse.r!=0.25f ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_CW)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CW)
        ExitProcess(961);
}

static void check_d3d9_blocks(IDirect3DDevice9 *dev)
{
    D3DLIGHT9 light={.Type=D3DLIGHT_POINT,.Attenuation0=-1};
    BOOL enabled;
    IDirect3DStateBlock9 *lights;
    if (IDirect3DDevice9_SetLight(dev,37,&light)!=D3DERR_INVALIDCALL ||
        IDirect3DDevice9_GetLight(dev,37,&light)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_LightEnable(dev,37,TRUE)) ||
        FAILED(IDirect3DDevice9_GetLight(dev,37,&light)) || light.Type!=D3DLIGHT_DIRECTIONAL ||
        light.Direction.z!=1.f || light.Diffuse.r!=1.f ||
        FAILED(IDirect3DDevice9_GetLightEnable(dev,37,&enabled)) || enabled!=128 ||
        FAILED(IDirect3DDevice9_BeginStateBlock(dev)) ||
        FAILED(IDirect3DDevice9_LightEnable(dev,37,FALSE)) ||
        FAILED(IDirect3DDevice9_EndStateBlock(dev,&lights))) ExitProcess(975);
    light.Diffuse.r=0.25f;
    if (FAILED(IDirect3DDevice9_SetLight(dev,37,&light)) ||
        FAILED(IDirect3DStateBlock9_Apply(lights)) ||
        FAILED(IDirect3DDevice9_GetLightEnable(dev,37,&enabled)) || enabled ||
        FAILED(IDirect3DDevice9_GetLight(dev,37,&light)) || light.Diffuse.r!=0.25f ||
        IDirect3DStateBlock9_Release(lights)) ExitProcess(976);
    IDirect3DStateBlock9 *all,*pixel,*vertex,*recorded;
    IDirect3DDevice9 *owner;
    IDirect3DVertexBuffer9 *vb,*stream;
    DWORD value;
    UINT offset,stride;
    if (FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_ALL,&all)) ||
        FAILED(IDirect3DStateBlock9_GetDevice(all,&owner)) || owner!=dev ||
        FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_PIXELSTATE,&pixel)) ||
        FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_VERTEXSTATE,&vertex))) ExitProcess(962);
    IDirect3DDevice9_Release(owner);
    if (FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)) ||
        FAILED(IDirect3DStateBlock9_Apply(pixel)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_NONE ||
        FAILED(IDirect3DStateBlock9_Apply(vertex)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CW)
        ExitProcess(963);
    IDirect3DStateBlock9_Release(pixel);
    IDirect3DStateBlock9_Release(vertex);
    if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,128,0,0,D3DPOOL_MANAGED,&vb,NULL)) ||
        FAILED(IDirect3DDevice9_BeginStateBlock(dev)) ||
        IDirect3DDevice9_BeginStateBlock(dev)!=D3DERR_INVALIDCALL ||
        IDirect3DStateBlock9_Capture(all)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,0,vb,4,32)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,15,vb,8,4)) ||
        IDirect3DDevice9_SetStreamSource(dev,16,vb,0,4)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_EndStateBlock(dev,&recorded))) ExitProcess(964);
    IDirect3DVertexBuffer9_Release(vb);
    if (FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_CCW)) ||
        FAILED(IDirect3DStateBlock9_Apply(recorded)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || value ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CCW ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)) ||
        stream!=vb || offset!=4 || stride!=32) ExitProcess(965);
    IDirect3DVertexBuffer9_Release(stream);
    if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,NULL,0,0)) ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,15,&stream,&offset,&stride)) ||
        stream!=vb || offset!=8 || stride!=4) ExitProcess(988);
    IDirect3DVertexBuffer9_Release(stream);
    if (FAILED(IDirect3DStateBlock9_Apply(all)) || FAILED(IDirect3DStateBlock9_Capture(recorded)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DStateBlock9_Apply(recorded)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)) || stream ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,15,&stream,&offset,&stride)) || stream ||
        IDirect3DStateBlock9_Release(recorded) || IDirect3DStateBlock9_Release(all)) ExitProcess(966);
}

static void check_d3d9_mesh(IDirect3DDevice9 *dev)
{
    IDirect3DTexture9 *tex;
    IDirect3DVertexBuffer9 *vb;
    IDirect3DIndexBuffer9 *ib;
    D3DLOCKED_RECT lock;
    IDirect3DStateBlock9 *saved;
    struct vertex { FLOAT x,y,z,nx,ny,nz,u,v; };
    const DWORD layout=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX1;
    struct vertex *v;
    WORD *idx;
    if (FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_ALL,&saved)) ||
        FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,128*1024,0,layout,D3DPOOL_MANAGED,&vb,NULL)) ||
        FAILED(IDirect3DDevice9_CreateIndexBuffer(dev,12,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&ib,NULL)) ||
        FAILED(IDirect3DDevice9_CreateTexture(dev,2,2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&tex,NULL)) ||
        FAILED(IDirect3DVertexBuffer9_Lock(vb,65536,128,(void **)&v,0)) ||
        FAILED(IDirect3DIndexBuffer9_Lock(ib,0,0,(void **)&idx,0)) ||
        FAILED(IDirect3DTexture9_LockRect(tex,0,&lock,NULL,0))) ExitProcess(977);
    for (UINT i=0;i<4;i++) {
        ((DWORD *)lock.pBits)[i]=0xff2288ff;
        v[i]=(struct vertex){i&1 ? 1 : -1,i&2 ? 1 : -1,0.5f,0,0,-1,i&1,i>>1};
    }
    idx[0]=0; idx[1]=1; idx[2]=2; idx[3]=2; idx[4]=1; idx[5]=3;
    if (FAILED(IDirect3DVertexBuffer9_Unlock(vb)) || FAILED(IDirect3DIndexBuffer9_Unlock(ib)) ||
        FAILED(IDirect3DTexture9_UnlockRect(tex,0)) ||
        FAILED(IDirect3DDevice9_SetFVF(dev,layout)) ||
        FAILED(IDirect3DDevice9_SetIndices(dev,ib)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,0,vb,65536,32)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_LIGHTING,FALSE)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)) ||
        FAILED(IDirect3DDevice9_SetTexture(dev,0,(IDirect3DBaseTexture9 *)tex)) ||
        FAILED(IDirect3DDevice9_SetTexture(dev,1,(IDirect3DBaseTexture9 *)tex)) ||
        FAILED(IDirect3DDevice9_SetTextureStageState(dev,1,D3DTSS_COLOROP,D3DTOP_MODULATE)) ||
        FAILED(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0)) ||
        FAILED(IDirect3DDevice9_BeginScene(dev))) ExitProcess(978);
    const struct vertex quad[]={{-1,-1,0,0,0,-1,0,0},{1,-1,0,0,0,-1,1,0},
        {-1,1,0,0,0,-1,0,1},{1,1,0,0,0,-1,1,1}};
    const WORD elements[]={0,1,2,2,1,3};
    IDirect3DVertexBuffer9 *stream;
    IDirect3DIndexBuffer9 *current;
    UINT offset,stride;
    if (IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,3,0,2)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)) ||
        FAILED(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLESTRIP,2,quad,sizeof(*quad))) ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)) || stream ||
        FAILED(IDirect3DDevice9_GetIndices(dev,&current)) || current!=ib) ExitProcess(982);
    IDirect3DIndexBuffer9_Release(current);
    /* Reuse the same mesh, coalesce nested writes and round a single
     * byte outwards for the renderer's 16-bit index copy. */
    void *second;
    BYTE *element;
    if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,vb,65536,32)) ||
        FAILED(IDirect3DVertexBuffer9_Lock(vb,65536,4,(void **)&v,0)) ||
        FAILED(IDirect3DVertexBuffer9_Lock(vb,65632,4,&second,0))) ExitProcess(991);
    v->x=-0.9f;
    *(FLOAT *)second=0.9f;
    if (FAILED(IDirect3DVertexBuffer9_Unlock(vb)) || FAILED(IDirect3DVertexBuffer9_Unlock(vb)) ||
        FAILED(IDirect3DIndexBuffer9_Lock(ib,2,1,(void **)&element,0))) ExitProcess(992);
    *element=5;
    if (FAILED(IDirect3DIndexBuffer9_Unlock(ib)) ||
        IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DIndexBuffer9_Lock(ib,2,1,(void **)&element,0))) ExitProcess(993);
    *element=1;
    if (FAILED(IDirect3DIndexBuffer9_Unlock(ib)) ||
        FAILED(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,0,NULL,0,0))) ExitProcess(994);
    const D3DVERTEXELEMENT9 split[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,24,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},
        {1,0,D3DDECLTYPE_D3DCOLOR,0,D3DDECLUSAGE_COLOR,0},
        D3DDECL_END()
    };
    IDirect3DVertexDeclaration9 *decl;
    IDirect3DVertexBuffer9 *diffuse;
    DWORD *colors;
    if (FAILED(IDirect3DDevice9_CreateVertexDeclaration(dev,split,&decl)) ||
        FAILED(IDirect3DDevice9_SetVertexDeclaration(dev,decl)) ||
        FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,16,0,0,D3DPOOL_MANAGED,&diffuse,NULL)) ||
        FAILED(IDirect3DVertexBuffer9_Lock(diffuse,0,16,(void **)&colors,0))) ExitProcess(989);
    for (UINT i=0;i<4;++i) colors[i]=0xff10ffff;
    if (FAILED(IDirect3DVertexBuffer9_Unlock(diffuse)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,0,vb,65536,32)) ||
        IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,1,diffuse,4,4)) ||
        IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,1,diffuse,0,4)) ||
        FAILED(IDirect3DDevice9_DrawIndexedPrimitive(dev,D3DPT_TRIANGLELIST,0,0,4,0,2)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,1,NULL,0,0)) ||
        FAILED(IDirect3DDevice9_SetFVF(dev,layout)) ||
        IDirect3DVertexBuffer9_Release(diffuse) || IDirect3DVertexDeclaration9_Release(decl)) ExitProcess(990);
    IDirect3DTexture9 *bc;
    RECT unaligned={1,0,8,4},block={4,0,8,4};
    if (FAILED(IDirect3DDevice9_CreateTexture(dev,8,4,0,0,D3DFMT_DXT1,D3DPOOL_MANAGED,&bc,NULL)) ||
        IDirect3DTexture9_GetLevelCount(bc)!=4 ||
        IDirect3DTexture9_LockRect(bc,0,&lock,&unaligned,0)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DTexture9_LockRect(bc,0,&lock,&block,0)) || lock.Pitch!=16) ExitProcess(983);
    ((DWORD *)lock.pBits)[0]=0xf800;
    if (FAILED(IDirect3DTexture9_UnlockRect(bc,0)) ||
        FAILED(IDirect3DTexture9_LockRect(bc,0,&lock,NULL,D3DLOCK_READONLY)) ||
        ((DWORD *)lock.pBits)[2]!=0xf800 || FAILED(IDirect3DTexture9_UnlockRect(bc,0)))
        ExitProcess(984);
    for (UINT i=1;i<4;i++) {
        if (FAILED(IDirect3DTexture9_LockRect(bc,i,&lock,NULL,0)) || lock.Pitch!=8) ExitProcess(985);
        ((DWORD *)lock.pBits)[0]=0x07e0;
        if (FAILED(IDirect3DTexture9_UnlockRect(bc,i))) ExitProcess(986);
    }
    if (FAILED(IDirect3DDevice9_SetTexture(dev,0,(IDirect3DBaseTexture9 *)bc)) ||
        FAILED(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLESTRIP,2,quad,sizeof(*quad))) ||
        IDirect3DTexture9_SetLOD(bc,2)!=0 ||
        FAILED(IDirect3DDevice9_DrawPrimitiveUP(dev,D3DPT_TRIANGLESTRIP,2,quad,sizeof(*quad))) ||
        FAILED(IDirect3DDevice9_SetTexture(dev,0,(IDirect3DBaseTexture9 *)tex)) ||
        IDirect3DTexture9_Release(bc)) ExitProcess(987);
    if (FAILED(IDirect3DDevice9_DrawIndexedPrimitiveUP(dev,D3DPT_TRIANGLELIST,0,4,2,
                elements,D3DFMT_INDEX16,quad,sizeof(*quad))) ||
        FAILED(IDirect3DDevice9_GetIndices(dev,&current)) || current ||
        FAILED(IDirect3DDevice9_EndScene(dev)) ||
        FAILED(IDirect3DDevice9_Present(dev,NULL,NULL,NULL,NULL)) ||
        FAILED(IDirect3DStateBlock9_Apply(saved)) || IDirect3DStateBlock9_Release(saved) ||
        IDirect3DTexture9_Release(tex) || IDirect3DIndexBuffer9_Release(ib) ||
        IDirect3DVertexBuffer9_Release(vb)) ExitProcess(979);
}

static void check_d3d9_fullscreen(IDirect3DDevice9 *dev,HWND hwnd,D3DDISPLAYMODE display,
        D3DPRESENT_PARAMETERS original)
{
    D3DPRESENT_PARAMETERS mode=original;
    mode.Windowed=FALSE;
    mode.BackBufferWidth=display.Width;
    mode.BackBufferHeight=display.Height;
    mode.BackBufferCount=1;
    mode.FullScreen_RefreshRateInHz=display.RefreshRate;
    RECT before,client;
    D3DVIEWPORT9 vp;
    if (!GetWindowRect(hwnd,&before) || FAILED(IDirect3DDevice9_Reset(dev,&mode)) ||
        FAILED(IDirect3DDevice9_GetViewport(dev,&vp)) ||
        vp.Width!=display.Width || vp.Height!=display.Height ||
        !GetClientRect(hwnd,&client) || client.right!=display.Width || client.bottom!=display.Height)
        ExitProcess(988);
    mode.BackBufferWidth++;
    if (IDirect3DDevice9_Reset(dev,&mode)!=D3DERR_INVALIDCALL) ExitProcess(989);
    if (FAILED(IDirect3DDevice9_GetViewport(dev,&vp)) || vp.Width!=display.Width) ExitProcess(990);
    if (FAILED(IDirect3DDevice9_Reset(dev,&original)) || !GetWindowRect(hwnd,&client)) ExitProcess(991);
    if (client.left!=before.left || client.top!=before.top) ExitProcess(992);
    if (client.right!=before.right || client.bottom!=before.bottom) ExitProcess(993);
}

static void check_d3d9_events(IDirect3DDevice9 *dev)
{
    IDirect3DQuery9 *q,*second;
    IDirect3DDevice9 *owner;
    if (IDirect3DDevice9_CreateQuery(dev,D3DQUERYTYPE_EVENT,NULL) ||
        IDirect3DDevice9_CreateQuery(dev,D3DQUERYTYPE_OCCLUSION,NULL)!=D3DERR_NOTAVAILABLE ||
        IDirect3DDevice9_CreateQuery(dev,D3DQUERYTYPE_EVENT,&q) ||
        IDirect3DDevice9_CreateQuery(dev,D3DQUERYTYPE_EVENT,&second) ||
        IDirect3DQuery9_GetType(q)!=D3DQUERYTYPE_EVENT || IDirect3DQuery9_GetDataSize(q)!=sizeof(BOOL) ||
        IDirect3DQuery9_GetDevice(q,&owner) || owner!=dev || !IDirect3DDevice9_Release(owner) ||
        IDirect3DQuery9_GetData(q,NULL,0,0)!=D3DERR_INVALIDCALL) ExitProcess(1220);
    if (IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0xff2345aa,1.f,0) ||
        IDirect3DQuery9_Issue(q,D3DISSUE_END) ||
        IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0xff114422,1.f,0) ||
        IDirect3DQuery9_Issue(second,D3DISSUE_END)) ExitProcess(1221);
    BOOL done=FALSE;
    HRESULT hr;
    UINT tries=0;
    do {
        hr=IDirect3DQuery9_GetData(second,&done,sizeof(done),D3DGETDATA_FLUSH);
        if (++tries>10000) ExitProcess(1222);
    } while (hr==S_FALSE);
    if (hr || done!=TRUE || IDirect3DQuery9_GetData(second,NULL,0,0) ||
        IDirect3DQuery9_GetData(q,NULL,0,0) || IDirect3DQuery9_Issue(q,D3DISSUE_END) ||
        IDirect3DQuery9_GetData(q,NULL,0,0) ||
        IDirect3DQuery9_Release(q) || IDirect3DQuery9_Release(second)) ExitProcess(1223);
}

static void check_d3d9_readback(IDirect3DDevice9 *dev)
{
    IDirect3DSurface9 *back,*old_depth,*rt,*ds,*copy,*check,*other;
    D3DLOCKED_RECT lock;
    D3DVIEWPORT9 top={0,0,9,3,0,1};
    RECT pixel={8,4,9,5};
    if (FAILED(IDirect3DDevice9_GetRenderTarget(dev,0,&back)) ||
        FAILED(IDirect3DDevice9_GetDepthStencilSurface(dev,&old_depth)) ||
        FAILED(IDirect3DDevice9_CreateRenderTarget(dev,9,5,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&rt,NULL)) ||
        FAILED(IDirect3DDevice9_CreateDepthStencilSurface(dev,9,5,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,TRUE,&ds,NULL)) ||
        FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(dev,9,5,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&copy,NULL)) ||
        FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(dev,9,5,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&other,NULL)))
        ExitProcess(1191);
    if (FAILED(IDirect3DDevice9_SetRenderTarget(dev,0,rt)) ||
        FAILED(IDirect3DDevice9_SetDepthStencilSurface(dev,ds)) ||
        FAILED(IDirect3DDevice9_GetDepthStencilSurface(dev,&check)) || check!=ds ||
        IDirect3DSurface9_Release(check)!=1 || IDirect3DSurface9_Release(ds) ||
        FAILED(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0x7f123456,1,0)) ||
        FAILED(IDirect3DDevice9_SetViewport(dev,&top)) ||
        FAILED(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x80fedcba,1,0)) ||
        FAILED(IDirect3DDevice9_SetRenderTarget(dev,0,back)) ||
        FAILED(IDirect3DDevice9_GetDepthStencilSurface(dev,&check)) || check!=ds ||
        IDirect3DSurface9_Release(check) ||
        FAILED(IDirect3DDevice9_SetDepthStencilSurface(dev,old_depth))) ExitProcess(1192);
    /* Read an unbound target. Verify ARGB, top-down rows, partial locks,
     * format/size checks, and rejection while the destination is mapped. */
    if (IDirect3DDevice9_GetRenderTargetData(dev,rt,other)!=D3DERR_INVALIDCALL ||
        IDirect3DDevice9_GetRenderTargetData(dev,back,other)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_GetRenderTargetData(dev,rt,copy)) ||
        FAILED(IDirect3DSurface9_LockRect(copy,&lock,NULL,D3DLOCK_READONLY)) ||
        lock.Pitch<36 || *(DWORD *)lock.pBits!=0x80fedcba ||
        *(DWORD *)((BYTE *)lock.pBits+2*lock.Pitch+32)!=0x80fedcba ||
        *(DWORD *)((BYTE *)lock.pBits+3*lock.Pitch)!=0x7f123456 ||
        IDirect3DDevice9_GetRenderTargetData(dev,rt,copy)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DSurface9_UnlockRect(copy)) ||
        FAILED(IDirect3DSurface9_LockRect(copy,&lock,&pixel,D3DLOCK_READONLY)) ||
        *(DWORD *)lock.pBits!=0x7f123456 || FAILED(IDirect3DSurface9_UnlockRect(copy))) ExitProcess(1193);
    if (IDirect3DSurface9_Release(rt) || IDirect3DSurface9_Release(copy) ||
        IDirect3DSurface9_Release(other) || IDirect3DSurface9_Release(back) ||
        IDirect3DSurface9_Release(old_depth)) ExitProcess(1194);
}

static void check_render_texture(IDirect3DDevice9 *dev)
{
    IDirect3DTexture9 *texture;
    IDirect3DSurface9 *back,*surface,*check;
    D3DVIEWPORT9 viewport={0,0,32,8,0,1};
    D3DLOCKED_RECT lock;
    if (FAILED(IDirect3DDevice9_GetRenderTarget(dev,0,&back)) ||
        FAILED(IDirect3DDevice9_CreateTexture(dev,32,8,1,D3DUSAGE_RENDERTARGET,
                                              D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&texture,NULL)) ||
        FAILED(IDirect3DTexture9_GetSurfaceLevel(texture,0,&surface)) ||
        IDirect3DSurface9_LockRect(surface,&lock,NULL,0)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_SetRenderTarget(dev,0,surface)) ||
        FAILED(IDirect3DDevice9_GetRenderTarget(dev,0,&check)) || check!=surface ||
        FAILED(IDirect3DDevice9_SetViewport(dev,&viewport)) ||
        FAILED(IDirect3DDevice9_Clear(dev,0,NULL,D3DCLEAR_TARGET,0x80ff0000,1,0)) ||
        IDirect3DSurface9_Release(check)!=1 || IDirect3DSurface9_Release(surface) ||
        IDirect3DTexture9_Release(texture)) ExitProcess(980);
    if (FAILED(IDirect3DDevice9_GetRenderTarget(dev,0,&check)) || check!=surface ||
        FAILED(IDirect3DDevice9_SetRenderTarget(dev,0,back)) ||
        IDirect3DSurface9_Release(check) || IDirect3DSurface9_Release(back) ||
        FAILED(IDirect3DDevice9_GetViewport(dev,&viewport)) || viewport.Width!=16 || viewport.Height!=16)
        ExitProcess(981);
}
